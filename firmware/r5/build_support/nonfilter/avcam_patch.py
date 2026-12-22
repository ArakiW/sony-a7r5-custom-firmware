"""适配锁定 AVCAM 的 JPEG 窗口与 HEIF 原生编码 ROI。"""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

from elftools.elf.elffile import ELFFile
import sys
ROOT=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(ROOT/'lib'))
from strict_ap_link import link,branch

HERE=Path(__file__).resolve().parent


def compile_objects(sources, output):
    objects=[];commands=[]
    for source in sources:
        obj=output/(source.stem+source.suffix+'.o')
        command=[shutil.which('clang'),'--target=aarch64-none-elf','-Oz','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-vectorize','-fno-slp-vectorize','-I',str(HERE/'source'),'-c',str(source),'-o',str(obj)]
        r=subprocess.run(command,capture_output=True,text=True)
        (output/(source.name+'.log')).write_text(r.stdout+r.stderr)
        if r.returncode: raise ValueError(r.stdout+r.stderr)
        commands.append(command);objects.append(obj)
    return objects,commands

def assemble(source,address,output,bindings=''):
    objects,commands=compile_objects([source],output)
    ext={}
    for row in bindings.split(';'):
        if row.strip():
            k,v=row.split('=');ext[k.strip()]=int(v.strip(),0)
    code,rw,memory,symbols,relocations,layout=link(objects,address,0x1100000,b'',ext)
    if rw or memory: raise ValueError('AVCAM helper has writable state')
    return code,symbols,commands

def assemble_heif(output, og_rw_base):
    objects,commands=compile_objects([HERE/'source'/n for n in ('avcam_heif.c','crop_core.c','avcam_heif.S','avcam_og.S')],output)
    ext=dict(aspect_native_prepare=0x206378,aspect_native_headers=0x1f52d4,
        aspect_native_header_size=0x1f30c8,aspect_native_makernote_full_size=0x1f377c,
        aspect_native_raw_headers=0x1f5388,aspect_native_raw_develop=0x1f2d7c,
        aspect_native_encode_body=0x200738,aspect_native_request_body=0x1f9978,
        avcam_og_rw_base=og_rw_base)
    code,rw,memory,symbols,relocations,layout=link(objects,0xc5b380,0x1100000,b'',ext)
    if rw or memory or 0xc5b380+len(code)>0xc5d000:raise ValueError('AVCAM helper exceeds reserved tail')
    return code,symbols,commands

def patch_avcam(raw,output):
    lock=json.loads((HERE/'native-inspection/identities.json').read_text())['AVCAM']
    if len(raw)!=lock['bytes'] or hashlib.sha256(raw).hexdigest()!=lock['sha256']:
        raise ValueError('AVCAM 原厂身份不匹配')
    if output.exists():raise ValueError('输出目录已存在')
    output.mkdir(parents=True);(output/'INCOMPLETE.json').write_text('{"state":"PATCHING"}\n')
    ram_bytes=0xc5b378-0xba7fc0
    backup_start=0xc5d000
    backup_end=backup_start+ram_bytes
    og_rw_base=(backup_end+127)&~127
    tail_end=(og_rw_base+1024+127)&~127
    thm,symbols,commands=assemble(HERE/'source/avcam_thm.S',0x20684c,output)
    heif,heif_symbols,more=assemble_heif(output,og_rw_base);commands+=more;symbols.update(heif_symbols)
    if len(thm)!=104:
        raise ValueError(f'AVCAM THM 窗口容量不匹配：THM={len(thm)}')
    image=bytearray(raw);patches=[]
    def edit(at,code):
        if image[at:at+len(code)] != raw[at:at+len(code)]:raise ValueError('AVCAM overlapping patch')
        patches.append(dict(offset=at,before=image[at:at+len(code)].hex(),after=code.hex()))
        image[at:at+len(code)]=code
    # 原生 0x1f4088 已复制双槽 WH，0x1f4dbc/0x1f4dfc 保持原厂单次 GEN 资源与槽位2偏移绑定。
    # SCN mode 1 的目标尺寸沿用实际 source valid WH。
    scn_source=output/'scn.S';scn_source.write_text('.text\nldr w0,[x27,#4]\nstr w0,[sp,#0xd8]\nb aspect_scn_continue\n')
    scn,_,more=assemble(scn_source,0x2066b4,output,'aspect_scn_continue = 0x206490;');commands+=more
    if len(scn)!=12:raise ValueError('SCN 窗口长度错误')
    edit(0x2066b4,scn);edit(0x20684c,thm)
    # 保持原生 L plan；只裁编码的局部 view，主图/M/S 原有 resize 先裁输入，无损 M/S 显影同步 SonyCrop。
    for at in (0x206294,0x20746c):
        edit(at,branch(at,symbols['aspect_avcam_heif_prepare'],True))
    for at in (0x207048,0x2071e8,0x207264):
        edit(at,branch(at,symbols['aspect_avcam_raw_preview_prepare'],True))
    edit(0x2047d0,branch(0x2047d0,symbols['aspect_avcam_raw_develop'],True))
    edit(0x200734,branch(0x200734,symbols['aspect_avcam_heif_entry']))
    edit(0x1f9970,branch(0x1f9970,symbols['aspect_avcam_heif_request'])+bytes.fromhex('1f2003d5'))
    # Ver. 4.19 Dynamic 3:2 Open Gate (3840x2560) & Native 2.35:1 (3840x1632) hooks — stock 16:9 4K & 8K untouched!
    # Clip format hook at 0x197280 maps 3840x2560 & 3840x1632 -> 2160 (stock row 5 code 23), keeping clip table 100% stock.
    assert image[0x197280:0x197284]==bytes.fromhex('6c464179')
    edit(0x197280,branch(0x197280,symbols['avcam_og_clip_hook'],True))
    assert image[0x21b510:0x21b514]==bytes.fromhex('1f0308eb')
    edit(0x21b510,branch(0x21b510,symbols['avcam_og_unit_hook'],True))
    # Ver. 4.24: Hook ImolaCreateCh.Vsize store (strh w8, [x20, #0xa]) so 3840x2560 / 3840x1632
    # channel creation receives the real height instead of unpatched stock descriptor [x26+0x80]=2160.
    assert image[0x21c174:0x21c178]==bytes.fromhex('88160079')
    edit(0x21c174,branch(0x21c174,symbols['avcam_og_vsize_hook'],True))
    assert image[0x22323c:0x223240]==bytes.fromhex('71164079')
    edit(0x22323c,branch(0x22323c,symbols['avcam_og_desc_hook'],True))
    assert image[0x223484:0x223488]==bytes.fromhex('2e0100f9')
    edit(0x223484,branch(0x223484,symbols['avcam_og_prof_hevc'],True))
    assert image[0x2234e0:0x2234e4]==bytes.fromhex('4e0100f9')
    edit(0x2234e0,branch(0x2234e0,symbols['avcam_og_prof_avc'],True))
    # 原RAM/BSS范围保持。程序自身的RAM快照搬到新增代码之后，OG RW 紧随快照之后。
    code_end=0xc5b380+len(heif)
    if code_end>0xc5c000:raise ValueError(f'AVCAM 超出 nflasha3 FAT 簇上限 0xc5c000: code_end={code_end:#x}')
    if code_end>backup_start or tail_end+4>0x1000000:raise ValueError('AVCAM 布局超出原厂16MiB可执行保留区')
    for at,register in ((0x2db28,9),(0x2db58,20),(0x2dc30,0),(0x2dc50,0),(0x2e22c,1)):
        delta=((backup_start&~4095)-(at&~4095))//4096
        immediate=delta&0x1fffff
        adrp=0x90000000|((immediate&3)<<29)|((immediate>>2)<<5)|register
        add=0x91000000|((backup_start&4095)<<10)|(register<<5)|register
        edit(at,adrp.to_bytes(4,'little')+add.to_bytes(4,'little'))
    base=0xffffffc001000000
    edit(0x32d9b0,(base+backup_start).to_bytes(8,'little'))
    edit(0x32d9b8,(base+backup_end).to_bytes(8,'little'))
    edit(0x1cc,(base+tail_end).to_bytes(8,'little'))
    image.extend(bytes(0xc5b380-len(image))+heif)
    reverse=bytearray(image)
    del reverse[len(raw):]
    for p in reversed(patches):
        b=bytes.fromhex(p['before']);reverse[p['offset']:p['offset']+len(b)]=b
    if reverse!=raw:raise AssertionError('AVCAM 定长反向审计失败')
    (output/'av-cam.bin').write_bytes(image)
    report=dict(passed=True,camera_io=False,device_tested=False,bytes=len(image),
        sha256=hashlib.sha256(image).hexdigest(),input_sha256=lock['sha256'],patches=patches,
        symbols=symbols,heif_code_bytes=len(heif),appended_bytes=len(image)-len(raw),
        original_bytes=len(raw),commands=commands,reverse_exact=True,
        snapshot_layout=dict(code_start=0xc5b380,code_end=code_end,ram_start=0xba7fc0,
            ram_end=0xc5b378,ram_bytes=ram_bytes,backup_start=backup_start,backup_end=backup_end,
            tail_end=tail_end,executable_reserved_bytes=0x1000000,header_ram_size_unchanged=True),
        sources={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
            (HERE/'source'/n for n in ('avcam_thm.S','avcam_heif.c','avcam_heif.S','avcam_og.S','crop_core.c'))})
    (output/'patch.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n');(output/'INCOMPLETE.json').unlink()
    return report

if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('--input',type=Path,required=True);p.add_argument('--output',type=Path,required=True);a=p.parse_args()
    r=patch_avcam(a.input.read_bytes(),a.output)
    print(json.dumps({k:r[k] for k in ('passed','sha256','bytes','heif_code_bytes','reverse_exact')}))
