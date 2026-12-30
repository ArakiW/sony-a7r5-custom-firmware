#!/usr/bin/env python3
"""Stock AP -> final 4.76 AP in one explicit compile/link/patch recipe.

The custom filter loader has no legacy bank/probe/transfer objects. Retained
menu, sound, aspect, UI/cancel and playback consumers link together once; every
stock hook and relocation has exactly one final destination.
"""
from pathlib import Path
import argparse,hashlib,io,json,struct,subprocess,sys
HERE=Path(__file__).resolve().parent
SUPPORT=HERE.parent/'build_support'
sys.path[:0]=[str(SUPPORT),str(SUPPORT/'lib'),str(HERE),str(HERE.parent)]
from stock_inputs import apply_recipe,sha,save
from strict_ap_link import link,align,branch
from elftools.elf.elffile import ELFFile
from menu_parent423 import patch_menu_parent
from patch_fn434 import apply_fn_patch
from features import load_features_file,generate_c_header
RX,RW=0x8e90000,0x8f00000
CAPACITY=0x70000
EXTRA_RX,EXTRA_BYTES=0x16d3d38,21984
CREATE=(0x1db602c,0x1d0ae64,0x1da5d24,0x1d0bc64,0x1df4e50,0x1d0bb84,0x1d9ba18,0x1d1574c,0x1e179e0,0x1d15664)
DRAW=(0x1db648c,0x1da61f8,0x1df5600)
STARTUP_HOOKS=[('startup',0x18012e4,'60a26e39'),('initial',0x34dae68,'60c21091'),('completed',0x34e5140,'60c21091'),('media',0x33c3cd4,'a003168b'),('inbound',0x3554d4c,'20008052'),('power',0x35b2a78,'fd7bbba9')]
PLAYBACK=[(0x2dbf3b0,'aspect_native_still_size',False,'fd7bbfa9'),(0x23de638,'aspect_playback_badge',False,'00008012'),(0x23de6b8,'r5_uhdr_playback_badge',False,'00008012'),(0x23dfa30,'aspect_playback_pixels',False,'031c8252'),(0x30c6f1c,'aspect_playback_zoom_map',True,branch(0x30c6f1c,0x2dbf7f0,True).hex()),(0x249069c,'aspect_playback_zoom_policy',False,'020c80b9'),(0x2492230,'aspect_playback_zoom_domain',False,'f30b40f9')]
FN_STILL_SITES=(0x216ec24,0x216ec50,0x2170900,0x21e2bcc,0x1f3b438,0x1fb27b8,0x1fcebdc,0x1fe2598)
FN_MOVIE_SITES=(0x216ec04,0x216ec70,0x2170918,0x21e2be4,0x1f3b46c,0x1fb277c,0x1fcec10,0x1fe255c)
FL23_LOAD_SITES=(0x2f3c110,0x2f3c140,0x2f3c170,0x2f7e0b8,0x2f7e0e8,0x2f7e118)
FN_TOUCH_HOOKS=[(0x17ff6ec,'r5_fn_touch_move_down',0x16db9b0),(0x17ff714,'r5_fn_touch_press',0x16dccc0),(0x17ff93c,'r5_fn_touch_move_drag',0x16db9b0),(0x17ffa18,'r5_fn_touch_move_up',0x16db9b0),(0x17ffa40,'r5_fn_touch_release',0x16db6b0)]
FN_VTABLE_REMAPS=[
    (0x58d6eb8,0x21701b4,'r5_fn_screen_dtor'),
    (0x58d6ec0,0x21701ec,'r5_fn_screen_del_dtor'),
    (0x58d6ec8,0x1a5de30,'r5_fn_screen_handle_event'),
    (0x58d6ed8,0x216ff44,'r5_fn_screen_on_enter'),
    (0x58d6ee0,0x216e948,'r5_fn_screen_on_exit'),
    (0x58da1e8,0x21e6694,'r5_fn_setting_dtor'),
    (0x58da1f0,0x21e66cc,'r5_fn_setting_del_dtor'),
    (0x58da1f8,0x19a5b88,'r5_fn_setting_handle_event'),
    (0x58da208,0x21e6564,'r5_fn_setting_on_enter'),
    (0x58da210,0x21e3714,'r5_fn_setting_on_exit'),
]
LOCALSEND_PBFN_REMAPS=[
    (0x5802638,0x1b9e2cc,'r5_localsend_pb_send_fn_hook'),
    (0x5811578,0x1b87c7c,'r5_localsend_pb_send1_still_hook'),
    (0x5811458,0x1b88150,'r5_localsend_pb_send1_movie_hook'),
    (0x5811698,0x1b9fe5c,'r5_localsend_pb_send1_autorev_hook'),
    (0x58117b8,0x1b802dc,'r5_localsend_pb_send1_pseudo_hook'),
    (0x580fec8,0x1b87ae0,'r5_localsend_pb_play_fn_menu_hook'),
]
def digest(raw):return hashlib.sha256(raw).hexdigest()
def layout_header(raw,elf,out):
    report=json.loads((HERE/'contracts/ui-layout.json').read_text());assert report['passed']
    def offset(va):
        for s in elf.iter_segments():
            if s['p_type']=='PT_LOAD'and s['p_vaddr']<=va<s['p_vaddr']+s['p_filesz']:return s['p_offset']+va-s['p_vaddr']
        raise ValueError(hex(va))
    count=max(map(int,report['allocation_bytes']))+1
    lines=['#ifndef R5_UI_LAYOUT_H','#define R5_UI_LAYOUT_H','#include <stdint.h>',f'#define R5_UI_ALLOCATOR_COUNT {count}']
    for name,key in [('allocation','allocation_bytes'),('disabled','disabled_allocation_bytes')]:lines.append('static const uint32_t r5_ui_'+name+'_bytes[] = {'+','.join(str(report[key].get(str(i),0))for i in range(count))+'};')
    for key in ['count','row','kind']:lines.append('static const unsigned r5_ui_page_'+key+'[5] = {'+','.join(str(p[key])for p in report['pages'])+'};')
    lines+=['static inline const void *r5_ui_page_table(unsigned page,unsigned direction){','switch(page*2+direction){']
    bindings={}
    for i,page in enumerate(report['pages']):
        for j,table in enumerate(page['tables']):
            at=offset(table['VA']);assert digest(raw[at:at+page['count']*52])==table['sha256']
            name=f'r5_ui_table_{i}_{j}';bindings[name]=table['VA'];lines.append(f'case {i*2+j}: {{extern const unsigned char {name}[];return {name};}}')
    lines+=['default:return 0;}}','#endif'];(out/'ui_layout.h').write_text('\n'.join(lines)+'\n');return bindings

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--stock-ap',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--features',type=Path,default=None);a=p.parse_args()
    feat=load_features_file(a.features);is_full=feat['is_full_profile'];en=feat['enabled'];drv=feat['derived']
    out=a.output.resolve();assert not out.exists();out.mkdir(parents=True);objects_dir=out/'objects';objects_dir.mkdir()
    baseline=out/'ap_baseline.so';baseline_report=apply_recipe(a.stock_ap,baseline,'ap_baseline')
    raw=baseline.read_bytes();elf=ELFFile(io.BytesIO(raw));assert elf['e_phnum']==6
    native=json.loads((HERE/'contracts/native.json').read_text());native.update(layout_header(raw,elf,objects_dir))
    manifest=json.loads((HERE/'shared_sources.json').read_text())
    if is_full:
        main_sources=[HERE/name for name in ['r5_filter_file.c','r5_filter_store.c','r5_filter_runtime.c','r5_filter_boot.c','r5_runtime_session.c','r5_filter_dispatch.c','r5_lenswb.c','r5_dcal.c','r5_fn_pages.c','r5_pro_tools.c','r5_stack_runtime.c','r5_video_burst.c','r5_localsend.c','job.c']]
        main_sources += [HERE/'shared'/name for name in manifest['main']if name!='r5_sound_menu437.c']
        main_sources += [HERE/'shared/r5_uhdr_engine.c', HERE/'shared/r5_uhdr_badge.S']
        uhdr_runtime=HERE/'r5_uhdr_runtime.c'
        sound_menu=HERE/'shared/r5_sound_menu437.c'
        sound_sources=[HERE/'shared'/name for name in manifest['sound']]
        amalgam=objects_dir/'sound_all.c';amalgam.write_text(''.join('#include "'+s.resolve().as_posix()+'"\n'for s in sound_sources))
        sources=main_sources+[uhdr_runtime,sound_menu,amalgam]
        extra_names=('r5_uhdr_runtime.o','r5_sound_menu437.o','r5_lut_directory.o','r5_filter_dispatch.o','job.o')
    else:
        (objects_dir/'r5_feature_config.h').write_text(generate_c_header(feat))
        main_names=['r5_filter_file.c','r5_filter_store.c','r5_filter_runtime.c','r5_filter_boot.c','r5_runtime_session.c','r5_filter_dispatch.c','job.c','r5_modular_stubs.c']
        if en['lens_wb_cal']: main_names.append('r5_lenswb.c')
        if en['dcal_lcd']: main_names.append('r5_dcal.c')
        if en['fn_3pages']: main_names.append('r5_fn_pages.c')
        if drv['pro_tools_core']: main_names.append('r5_pro_tools.c')
        if drv['stack_runtime_core']: main_names.append('r5_stack_runtime.c')
        if drv['vidbst_core']: main_names.append('r5_video_burst.c')
        if en['localsend_wifi']: main_names.append('r5_localsend.c')
        main_sources=[HERE/name for name in main_names]
        main_sources += [HERE/'shared'/name for name in manifest['main']if name!='r5_sound_menu437.c']
        if drv['comp_jpeg_engine'] or drv['comp_worker_core']:
            main_sources.append(HERE/'shared/r5_uhdr_engine.c')
        if en['ultra_hdr'] or en['custom_audio_4ch']:
            main_sources.append(HERE/'shared/r5_uhdr_badge.S')
        sources=list(main_sources)
        uhdr_runtime=HERE/'r5_uhdr_runtime.c' if drv['comp_worker_core'] else None
        if uhdr_runtime: sources.append(uhdr_runtime)
        sound_menu=HERE/'shared/r5_sound_menu437.c' if en['custom_audio_4ch'] else None
        sound_sources=[HERE/'shared'/name for name in manifest['sound']] if en['custom_audio_4ch'] else []
        amalgam=None
        if en['custom_audio_4ch']:
            amalgam=objects_dir/'sound_all.c';amalgam.write_text(''.join('#include "'+s.resolve().as_posix()+'"\n'for s in sound_sources))
            sources += [sound_menu,amalgam]
        extra_names=tuple(n for n in ('r5_uhdr_runtime.o','r5_sound_menu437.o','r5_lut_directory.o','r5_filter_dispatch.o','job.o')
                          if (n!='r5_uhdr_runtime.o' or uhdr_runtime) and (n!='r5_sound_menu437.o' or sound_menu))
    objects=[];commands=[]
    fast_engines = {'r5_uhdr_engine.c'}
    for source in sources:
        obj=objects_dir/(source.stem+('_asm'if source.suffix=='.S'else'')+'.o')
        if source.name in fast_engines:
            cmd=['clang','--target=aarch64-none-elf','-O2','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-ffunction-sections','-fdata-sections','-mno-outline-atomics','-fno-jump-tables','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-I',str(HERE),'-I',str(HERE.parent/'common'),'-I',str(HERE/'shared'),'-I',str(objects_dir)]
        else:
            cmd=['clang','--target=aarch64-none-elf','-Oz','-ffreestanding','-fno-builtin','-fno-stack-protector','-fno-unwind-tables','-fno-asynchronous-unwind-tables','-ffunction-sections','-fdata-sections','-mno-outline-atomics','-mllvm','-enable-machine-outliner=always','-mllvm','-machine-outliner-reruns=2','-mllvm','-enable-merge-functions','-fno-jump-tables','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-I',str(HERE),'-I',str(HERE.parent/'common'),'-I',str(HERE/'shared'),'-I',str(objects_dir)]
        if source.suffix!='.S':cmd+=['-std=c11']
        if not is_full and source.suffix=='.c':cmd+=['-DR5_MODULAR_BUILD=1','-include',str(objects_dir/'r5_feature_config.h')]
        if source.suffix=='.c' and source.name not in ['r5_stage411_hooks.c','ui_draw.c','r5_uhdr_engine.c']:cmd+=['-mgeneral-regs-only']
        if source in [sound_menu,amalgam] and source is not None:cmd+=['-DR5SS_SHARED_MEMSET','-I',str(HERE/'shared/include')]
        if source==amalgam and amalgam is not None:cmd+=['-DR5SS_NATIVE_SHA256']
        cmd+=['-fstack-usage','-c',str(source),'-o',str(obj)]
        r=subprocess.run(cmd,capture_output=True,text=True);(objects_dir/(source.name+'.log')).write_text(r.stdout+r.stderr)
        if r.returncode:raise RuntimeError(source.name+'\n'+r.stderr)
        objects.append(obj);commands.append(cmd)
    extra={};gc={};extra_objects=[o for o in objects if o.name in extra_names]
    gc_objs=[objects[-1]] if (amalgam is not None) else []
    code,data,memory,symbols,relocations,sections=link(objects,RX,RW,bytes(align(8*56,16)),native,gc_objects=gc_objs,gc_report=gc,extra_rx_objects=extra_objects,extra_rx_base=EXTRA_RX,extra_rx_size=EXTRA_BYTES,extra_rx_output=extra,merge_strings=True)
    assert not data and 0<memory<0x40000 and align(len(code),8)+22464+64<=CAPACITY,(len(code),len(data),memory)
    assert all(r['kind']!=257 for r in relocations)
    assert 'r5_filter_pt_native_get' not in symbols and 'r5_filter_pt_native_set' not in symbols
    assert not any(n.startswith(('r5_transfer_','r5_stage413_','r5_boot_','r5_stage411_probe','r5_filter_bank_'))for n in symbols)
    code=bytearray(code)
    for name,site,before in STARTUP_HOOKS:
        symbol='r5_stage411_'+name+'_hook';section=next(s for s in sections if s['name']=='.text.'+symbol);at=symbols[symbol]-RX
        nops=[i for i in range(at,at+section['size'],4)if code[i:i+4]==bytes.fromhex('1f2003d5')]
        assert len(nops)==(2 if name=='inbound'else 1)
        for off,dest in zip(nops,[0x3554ec8,0x3554d50]if name=='inbound'else[site+4]):code[off:off+4]=branch(RX+off,dest)
    rxfile=align(len(raw),65536);rwfile=rxfile+CAPACITY
    types={'PT_LOAD':1,'PT_DYNAMIC':2,'PT_GNU_EH_FRAME':0x6474e550,'PT_GNU_STACK':0x6474e551,'PT_GNU_RELRO':0x6474e552}
    def ph(h):return struct.pack('<II6Q',types[h['p_type']],h['p_flags'],*[h[k]for k in ['p_offset','p_vaddr','p_paddr','p_filesz','p_memsz','p_align']])
    headers=b''.join(ph(s.header)for s in elf.iter_segments())+struct.pack('<II6Q',1,5,rxfile,RX,RX,len(code),len(code),65536)+struct.pack('<II6Q',1,6,rwfile,RW,RW,0,memory,65536)
    assert len(headers)==448;code[:448]=headers
    image=bytearray(raw);image.extend(bytes(rxfile-len(image)));image.extend(code);image.extend(bytes(rwfile-len(image)))
    changes=[]
    def edit(at,after,before=None,reason=''):
        old=bytes(image[at:at+len(after)]);assert len(old)==len(after)
        if before is not None:assert old==before,(hex(at),old.hex(),before.hex(),reason)
        if old!=after:image[at:at+len(after)]=after;changes.append(dict(offset=at,before=old.hex(),after=after.hex(),reason=reason))
    def off(va):
        for s in elf.iter_segments():
            if s['p_type']=='PT_LOAD'and s['p_vaddr']<=va<s['p_vaddr']+s['p_filesz']:return s['p_offset']+va-s['p_vaddr']
        raise ValueError(hex(va))
    plan=json.loads((HERE/'contracts/patches.json').read_text());patches={r['va']:r for r in plan['patches']}
    for name,site,before in STARTUP_HOOKS:patches[site]=dict(va=site,kind='B',symbol='r5_stage411_'+name+'_hook',before=before)
    for va in CREATE:patches[va]=dict(va=va,kind='BL',symbol='r5_ui_create_hook',before='00013fd6')
    for i,va in enumerate(DRAW):patches[va]=dict(va=va,kind='BL',symbol='r5_ui_page_hook_'+str(i),before='40003fd6')
    for va,symbol,before in [(0x2146224,'r5_ui_guide_model_0','003c4191'),(0x2156e70,'r5_ui_guide_model_1','001c4191'),(0x214604c,'r5_ui_guide_shootmode_0','00fc4091'),(0x2156cac,'r5_ui_guide_shootmode_1','00dc4091'),(0x2148e98,'r5_ui_guide_big6_0','fd7bbea9'),(0x2158510,'r5_ui_guide_big6_1','fd7bbea9'),(0x182e138,'r5_ui_guide_update','fd7bbea9'),(0x182e1ac,'r5_ui_guide_destroy','fd7bbea9'),(0x240de2c,'r5_ui_guide_show',struct.pack('<I',0x35000000|(((0x240db10-0x240de2c)//4)&0x7ffff)<<5).hex())]:patches[va]=dict(va=va,kind='B',symbol=symbol,before=before)
    for va in [0x1d9bb74,0x1e17b1c]:patches[va]=dict(va=va,kind='BL',symbol='r5_ui_guide_produce',before=branch(va,0x240dae0,True).hex())
    patches[0x18021b4]=dict(va=0x18021b4,kind='BL',symbol='r5_ui_gui_tick',before=branch(0x18021b4,0x3694678,True).hex())
    for va,symbol,bl,before in PLAYBACK:
        if symbol=='r5_uhdr_playback_badge' and not en['ultra_hdr']:continue
        assert va not in patches;patches[va]=dict(va=va,kind='BL'if bl else'B',symbol=symbol,before=before)
    if en['fn_3pages']:
        for va in FN_STILL_SITES:assert va not in patches;patches[va]=dict(va=va,kind='BL',symbol='r5_fn_still_slots',before=branch(va,0x28b1134,True).hex())
        for va in FN_MOVIE_SITES:assert va not in patches;patches[va]=dict(va=va,kind='BL',symbol='r5_fn_movie_slots',before=branch(va,0x28b115c,True).hex())
    for va in FL23_LOAD_SITES:assert va not in patches;patches[va]=dict(va=va,kind='BL',symbol='r5_fl23_load_hook',before=branch(va,0x2f30ee4,True).hex())
    if en['fn_3pages']:
        assert 0x21e4b24 not in patches;patches[0x21e4b24]=dict(va=0x21e4b24,kind='BL',symbol='r5_fn_setting_commit',before=branch(0x21e4b24,0x21e40f0,True).hex())
        assert 0x1da5e90 not in patches;patches[0x1da5e90]=dict(va=0x1da5e90,kind='BL',symbol='r5_fn_page_badge_produce',before=branch(0x1da5e90,0x23dd818,True).hex())
    if en['custom_audio_4ch']:
        assert 0x34c3424 not in patches;patches[0x34c3424]=dict(va=0x34c3424,kind='BL',symbol='r5_dispatch_rec_start_gate',before=branch(0x34c3424,0x2dc363c,True).hex())
        assert 0x34ec590 not in patches;patches[0x34ec590]=dict(va=0x34ec590,kind='BL',symbol='r5_dispatch_rec_stop_gate',before=branch(0x34ec590,0x2dc363c,True).hex())
    if en['fn_3pages']:
        for va,symbol,orig in FN_TOUCH_HOOKS:assert va not in patches;patches[va]=dict(va=va,kind='BL',symbol=symbol,before=branch(va,orig,True).hex())
    if en['localsend_wifi']:
        assert 0x20cd838 not in patches;patches[0x20cd838]=dict(va=0x20cd838,kind='B',symbol='r5_localsend_rep_send1_tramp',before='e00313aa')
    for row in patches.values():
        va=row['va'];after=branch(va,symbols[row['symbol']],row['kind']=='BL')if row['kind']in ['B','BL']else bytes.fromhex(row['after']);edit(off(va),after,bytes.fromhex(row['before']),row.get('reason',row.get('symbol','')))
    edit(off(0x434eabc),struct.pack('<I',0x507a),struct.pack('<I',0x5049),'Custom ratio playback badge count')
    for at,after in [(32,struct.pack('<Q',rxfile)),(56,struct.pack('<H',8))]:edit(at,after)
    rel=elf.get_section_by_name('.rela.dyn');relindex={address:(i,info,addend)for i,(address,info,addend)in enumerate(struct.iter_unpack('<QQq',rel.data()))}
    for row in plan['rela_remaps']:
        i,info,addend=relindex[row['va']];assert info==1027 and addend==row['before_addend'],row
        edit(rel['sh_offset']+i*24+16,struct.pack('<q',symbols[row['symbol']]),struct.pack('<q',addend),row['symbol'])
    if en['fn_3pages']:
        for rva,before_add,symbol in FN_VTABLE_REMAPS:
            i,info,addend=relindex[rva];assert info==1027 and addend==before_add,(hex(rva),hex(addend),hex(before_add))
            edit(rel['sh_offset']+i*24+16,struct.pack('<q',symbols[symbol]),struct.pack('<q',addend),symbol)
    if en['localsend_wifi']:
        for rva,before_add,symbol in LOCALSEND_PBFN_REMAPS:
            i,info,addend=relindex[rva];assert info==1027 and addend==before_add,(hex(rva),hex(addend),hex(before_add))
            edit(rel['sh_offset']+i*24+16,struct.pack('<q',symbols[symbol]),struct.pack('<q',addend),symbol)
    audit=dict(rx=RX,rw=RW,rx_bytes=len(code),bss_bytes=memory,symbols=symbols,relocations=relocations,sections=sections)
    image,rows,menu_report=patch_menu_parent(image,rxfile,code,audit,rx_capacity=CAPACITY,features=None if is_full else feat);changes+=rows
    plt=elf.get_section_by_name('.rela.plt');assert EXTRA_RX==plt['sh_addr']+480 and EXTRA_BYTES==plt['sh_size']-480
    edit(plt['sh_offset']+480,extra['data'])
    # Ver. 4.18 Cinema Line Big 6 Home Screen & Native 17^3 VFX MLUT AP Unlocks
    if en['cinema_mlut']:
        for b6va in (0x3efef62, 0x3efef63, 0x3efef67):
            edit(off(b6va), b'\x01', b'\x00', f'big6_{b6va:#x}')
        edit(off(0x04a20bfc), struct.pack('<I', 1), struct.pack('<I', 0), 'movie_fn_01e9_select_lut')
        edit(off(0x04a20d34), struct.pack('<I', 1), struct.pack('<I', 0), 'movie_fn_0429_display_lut')
        for dva in (0x0588d6ba, 0x0583fb24, 0x05834054, 0x05845a34, 0x0583c33c, 0x0585daaa, 0x05863ffc, 0x0585fe44, 0x0583995c):
            edit(off(dva), b'\x01\x00', b'\x00\x00', f'mlut_desc_p16_{dva:#x}')
        for rname, rbase, rcnt in (
            ('LogShooting', 0x03fb74e4, 2), ('ColorGamut', 0x03f9eb64, 3), ('EmbedLut', 0x03fbdee4, 3),
            ('SelectLUT', 0x03f421e4, 19), ('DisplayLUT', 0x03f3d9e4, 2), ('PPLUT1_4', 0x03f5b2e4, 4),
        ):
            for ri in range(rcnt):
                rva = rbase + ri * 0x80
                edit(off(rva), b'\x01\x00', b'\x00\x00', f'mlut_row_{rname}_{ri}')
        edit(off(0x03f0a6b0), bytes.fromhex('0000000000000101000000010101'), bytes(14), 'mlut_ck_059c_display_lut')
        edit(off(0x03eb0f84), bytes.fromhex('0000000000000101000000010000'), bytes(14), 'mlut_ck_01f5_select_lut')
        edit(off(0x04a23d34), b'\x01\x01\x01\x01', b'\x00\x00\x00\x00', 'mlut_pp_table_pplut1_4')
    # Ver. 4.26 QOL Trio (3rd-party battery %, NTSC/PAL popup, XAVC HS 10-bit popup)
    if en['qol_unlocks']:
        for bva, bold, bnew, btag in (
            (0x023daf2c, '75804639', '15008052', 'bat_using_pct_0'),
            (0x023dafbc, '95224139', '15008052', 'bat_using_pct_1'),
            (0x023db17c, '75804639', '15008052', 'bat_sub_pct_0'),
            (0x023db1e8, '75204139', '15008052', 'bat_sub_pct_1'),
            (0x023db44c, '80224139', '00008052', 'bat_total_pct_0'),
            (0x023db454, '80c24239', '00008052', 'bat_total_pct_1'),
            (0x023db470, '80224139', '00008052', 'bat_total_pct_2'),
            (0x023db478, '81c24239', '01008052', 'bat_total_pct_3'),
            (0x023db4d4, '80224139', '00008052', 'bat_total_pct_4'),
            (0x023db538, '80224139', '00008052', 'bat_total_pct_5'),
            (0x023db634, '80224139', '00008052', 'bat_total_pct_6'),
            (0x023db644, '80c24239', '00008052', 'bat_total_pct_7'),
            (0x01b6f2f8, '00004039', '20008052', 'bat_caution_using'),
            (0x01b6f36c, '00004039', '20008052', 'bat_caution_sub'),
            (0x020c96b8, '1c004039', '3c008052', 'bat_caution_boot_a'),
            (0x020c9b74, '1b004039', '3b008052', 'bat_caution_boot_b'),
        ):
            edit(off(bva), bytes.fromhex(bnew), bytes.fromhex(bold), btag)
        for nva, nold, nnew, ntag in (
            (0x020c9974, '15020034', '10000014', 'popup_ntsc_pal_boot_1'),
            (0x020c9e80, 'f5010034', '0f000014', 'popup_ntsc_pal_boot_2'),
        ):
            edit(off(nva), bytes.fromhex(nnew), bytes.fromhex(nold), ntag)
        for hva, hold, hnew, htag in (
            (0x01b0a0b8, 'e1020037', '17000014', 'popup_hs10bit_branch_1'),
            (0x01b0d044, '41040054', '22000014', 'popup_hs10bit_branch_2'),
            (0x01c9e780, '818b8052', 'e1998052', 'popup_hs10bit_get_0'),
            (0x01c9e8c0, '948b8052', 'f4998052', 'popup_hs10bit_get_1'),
            (0x01c9e9bc, '948b8052', 'f4998052', 'popup_hs10bit_get_2'),
            (0x01c9e9f8, '808b8052', 'e0998052', 'popup_hs10bit_get_3'),
            (0x01c9ea44, '808b8052', 'e0998052', 'popup_hs10bit_get_4'),
            (0x01c9eaa4, '808b8052', 'e0998052', 'popup_hs10bit_get_5'),
            (0x01c9eaf4, '808b8052', 'e0998052', 'popup_hs10bit_get_6'),
            (0x01c9eb30, '818b8052', 'e1998052', 'popup_hs10bit_get_7'),
            (0x01c9eba0, '808b8052', 'e0998052', 'popup_hs10bit_get_8'),
            (0x01c9ebf0, '808b8052', 'e0998052', 'popup_hs10bit_get_9'),
            (0x01c9ec2c, '818b8052', 'e1998052', 'popup_hs10bit_get_10'),
        ):
            edit(off(hva), bytes.fromhex(hnew), bytes.fromhex(hold), htag)
        for rva in (
            0x03fd2598, 0x03fd2698, 0x03fd2898, 0x03fd2998, 0x03fd6d18, 0x03fd6e18,
            0x03fda798, 0x03fda898, 0x03fdaa98, 0x03fdab98, 0x03fdd798, 0x03fdda18,
            0x03fddb18, 0x03fe0e98, 0x03fe3498, 0x03fe3598, 0x03fe5e18, 0x03fe5f18,
        ):
            edit(off(rva), bytes.fromhex('cf040000'), bytes.fromhex('5c040000'), f'popup_hs10bit_row_{rva:#x}')
    # Preserve native secondary identity for all 21 registered private menu IDs (0x635, 0x637..0x64a),
    # explicitly skipping Sony's hardcoded MENU_ID_INVALID sentinel 0x636.
    at=align(menu_report['final_rx_bytes'],16);wrapper=RX+at;entry=0x1bd2020
    delta=(0x5959000//4096)-((wrapper+28)//4096);assert -(1<<20)<=delta<(1<<20)
    adrp=0x90000000|((delta&3)<<29)|(((delta>>2)&0x7ffff)<<5)
    secondary=struct.pack('<7I',
        0x7100003f|(0x636<<10),  # +0x00: cmp w1, #0x636 (Sony MENU_ID_INVALID sentinel -> stock)
        0x540000c0,              # +0x04: b.eq +24 (wrapper+28)
        0x51000029|(0x635<<10),  # +0x08: sub w9, w1, #0x635
        0x7100013f|(21<<10),     # +0x0c: cmp w9, #21 (0x635..0x64a)
        0x54000068,              # +0x10: b.hi +12 (wrapper+28)
        0x2a0103e0,              # +0x14: mov w0, w1
        0xd65f03c0               # +0x18: ret
    )+struct.pack('<I',adrp)+branch(wrapper+32,entry+4)
    # Whitelist active custom Fn slot values (0x430 -> Waveform 0x443, and 0x635, 0x637..0x64a; NEVER 0x636)
    # in Still/Movie Fn BK4 validator (apid 0x07ad..0x07c4).
    fn_val_at=align(at+len(secondary),16);fn_val_va=RX+fn_val_at;fn_val_orig=0x2905360
    fn_slot_val=struct.pack('<7I',
        0x7100001f|(0x430<<10),  # +0x00: cmp w0, #0x430 (Waveform Fn slot -> MID 0x443)
        0x540000e0,              # +0x04: b.eq +28 (+0x20)
        0x7100001f|(0x636<<10),  # +0x08: cmp w0, #0x636 (Sony MENU_ID_INVALID sentinel -> reject)
        0x54000080,              # +0x0c: b.eq +16 (+0x1c -> fn_val_orig)
        0x51000009|(0x635<<10),  # +0x10: sub w9, w0, #0x635
        0x7100013f|(21<<10),     # +0x14: cmp w9, #21 (0x635..0x64a)
        0x54000049,              # +0x18: b.ls +8  (+0x20)
    )+branch(fn_val_va+28,fn_val_orig,False)+struct.pack('<2I',0x52800020,0xd65f03c0)
    # Ver. 4.18 VFX MLUT HAITA validator stubs (cmp w0, #lim; cset w0, lo; ret) for 11 LUT APIDs
    mlut_val_at=align(fn_val_at+len(fn_slot_val),16)
    mlut_stubs=b''.join(struct.pack('<3I', 0x7100001f|(lim<<10), 0x1a9f27e0, 0xd65f03c0) for lim in (2, 3, 19))
    mlut_lim_va={2: RX+mlut_val_at, 3: RX+mlut_val_at+12, 19: RX+mlut_val_at+24}
    final_rx_size=mlut_val_at+len(mlut_stubs);assert final_rx_size<=CAPACITY
    edit(rxfile+at,secondary,bytes(len(secondary)),'secondary_mid_identity');edit(off(entry),branch(entry,wrapper),bytes.fromhex('20ec01f0'),'secondary_mid_hook')
    edit(rxfile+fn_val_at,fn_slot_val,bytes(len(fn_slot_val)),'fn_slot_val_0635')
    if en['cinema_mlut']:
        edit(rxfile+mlut_val_at,mlut_stubs,bytes(len(mlut_stubs)),'mlut_haita_stubs')
    for fn_apid in range(0x07ad,0x07c5):
        fva=0x05557088+fn_apid*0x18;exp_set=0x083f29e0 if fn_apid<0x07b9 else 0x083f29a8
        assert struct.unpack_from('<Q',image,off(fva+8))[0]==exp_set,hex(fn_apid)
        ri,rinfo,radd=relindex[fva];assert rinfo==1027 and radd==fn_val_orig,hex(fn_apid)
        edit(off(fva),struct.pack('<Q',fn_val_va),struct.pack('<Q',fn_val_orig),f'fn_val_ptr_{fn_apid:#x}')
        edit(rel['sh_offset']+ri*24+16,struct.pack('<q',fn_val_va),struct.pack('<q',fn_val_orig),f'fn_val_rela_{fn_apid:#x}')
    if en['cinema_mlut']:
        mlut_haita_orig=0x02905250
        for ml_apid, ml_lim in (
            (1438, 2), (1439, 3), (1440, 3), (1683, 19), (2068, 2),
            (7820, 19), (8075, 3), (8076, 19), (8077, 19), (8078, 19), (8079, 19),
        ):
            hva=0x05557088+ml_apid*0x18;stub_va=mlut_lim_va[ml_lim]
            ri,rinfo,radd=relindex[hva];assert rinfo==1027 and radd==mlut_haita_orig,ml_apid
            edit(off(hva),struct.pack('<Q',stub_va),struct.pack('<Q',mlut_haita_orig),f'mlut_haita_ptr_{ml_apid}')
            edit(rel['sh_offset']+ri*24+16,struct.pack('<q',stub_va),struct.pack('<q',mlut_haita_orig),f'mlut_haita_rela_{ml_apid}')
    finalelf=ELFFile(io.BytesIO(image));index=next(i for i,s in enumerate(finalelf.iter_segments())if s['p_type']=='PT_LOAD'and s['p_vaddr']==RX)
    edit(finalelf['e_phoff']+index*56+32,struct.pack('<QQ',final_rx_size,final_rx_size),None,'rx_phdr_size')
    image,fn_report=apply_fn_patch(image,features=None if is_full else feat);changes += [dict(offset=r['file_offset'],before=r['before'],after=r['after'])for r in fn_report['patches']]
    reverse=bytearray(image[:len(raw)])
    for row in reversed(changes):
        at=row['offset'];before=bytes.fromhex(row['before'])
        if at<len(raw):reverse[at:at+min(len(before),len(raw)-at)]=before[:min(len(before),len(raw)-at)]
    assert reverse==raw,'All final patches must reverse to stock-derived baseline'
    finalelf=ELFFile(io.BytesIO(image));assert finalelf['e_phnum']==8
    assert [dict(s.header)for s in list(finalelf.iter_segments())[:6]]==[dict(s.header)for s in elf.iter_segments()]
    loads=[s for s in finalelf.iter_segments()if s['p_type']=='PT_LOAD']
    for s in loads:assert s['p_filesz']<=s['p_memsz']and s['p_offset']%65536==s['p_vaddr']%65536 and s['p_flags']&3!=3
    for x,y in zip(loads,loads[1:]):assert align(x['p_vaddr']+x['p_memsz'],65536)<=y['p_vaddr']
    for name in ['.dynsym','.dynstr','.init_array','.fini_array']:assert elf.get_section_by_name(name).data()==finalelf.get_section_by_name(name).data()
    (out/'appFw.so').write_bytes(image);(out/'runtime_rx.bin').write_bytes(code);(out/'runtime_extra_rx.bin').write_bytes(extra['data'])
    save(out/'module_audit.json',dict(**audit,commands=commands,section_gc=gc,extra_rx_bytes=len(extra['data']),sources={str(p.relative_to(HERE)):sha(p)for p in sorted(set(main_sources+([uhdr_runtime] if uhdr_runtime else [])+([sound_menu] if sound_menu else [])+sound_sources))}))
    save(out/'ap_build.json',dict(passed=True,version='4.79',sha256=digest(image),bytes=len(image),stock_recipe=baseline_report,reverse_to_baseline_exact=True,patches=changes,menu_parent=menu_report,fn=fn_report,rx_bytes=final_rx_size,bss_bytes=memory,all_features_linked_once=True,legacy_bank_flow_present=False,device_tested=False))
    print(json.dumps(dict(passed=True,version='4.79',AP_sha256=digest(image),bytes=len(image),rx_bytes=final_rx_size,bss_bytes=memory)))
if __name__=='__main__':main()
