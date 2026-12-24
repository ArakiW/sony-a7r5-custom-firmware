"""Insert one native menu peer and relocate the PLT RELA table without growth.

No original evidence is edited. The caller passes its new AP image, after
adding the module PT_LOAD. Every original parent record and PLT relocation is
preserved; the strict reverse patch list restores the original prefix.
"""
import hashlib
import io
import struct
from elftools.elf.elffile import ELFFile
from sound_menu_parent437 import patch_sound_group

GROUP = 0x5053628
IMGQ_GROUP = 0x504f9b8
DRIVE_GROUP = 0x5050818
ZEBRA_GROUP = 0x5053908
DCAL_GROUP = 0x505f148
MENU_ID = 0x635
UHDR_MENU_ID = 0x63b
LENSWB_MENU_ID = 0x638
RF_MENU_ID = 0x63c
SPOT_MENU_ID = 0x63d
MEXP_MENU_ID = 0x63e
FSTACK_MENU_ID = 0x63f
PXSHIFT_MENU_ID = 0x640
DCAL_MENU_ID = 0x641
S1HIRES_MENU_ID = 0x642
RAWBIT_MENU_ID = 0x643
BURST_MENU_ID = 0x644
DESCRIPTOR = 'r5_filter_menu_descriptor'
UHDR_DESCRIPTOR = 'r5_uhdr_menu_descriptor'
LENSWB_DESCRIPTOR = 'r5_lenswb_menu_descriptor'
RF_DESCRIPTOR = 'r5_rf_menu_descriptor'
SPOT_DESCRIPTOR = 'r5_spot_menu_descriptor'
MEXP_DESCRIPTOR = 'r5_mexp_menu_descriptor'
FSTACK_DESCRIPTOR = 'r5_fstack_menu_descriptor'
PXSHIFT_DESCRIPTOR = 'r5_pxshift_menu_descriptor'
DCAL_DESCRIPTOR = 'r5_dcal_menu_descriptor'
S1HIRES_DESCRIPTOR = 'r5_s1hires_menu_descriptor'
RAWBIT_DESCRIPTOR = 'r5_rawbit_menu_descriptor'
BURST_DESCRIPTOR = 'r5_burst_menu_descriptor'


def patch_menu_parent(image, rx_file, runtime_code, module_audit, rx_capacity=65536):
    image = bytearray(image)
    elf = ELFFile(io.BytesIO(image))
    rx = module_audit['rx']
    descriptor = module_audit['symbols'][DESCRIPTOR]
    uhdr_descriptor = module_audit['symbols'][UHDR_DESCRIPTOR]
    lenswb_descriptor = module_audit['symbols'][LENSWB_DESCRIPTOR]
    rf_descriptor = module_audit['symbols'][RF_DESCRIPTOR]
    spot_descriptor = module_audit['symbols'][SPOT_DESCRIPTOR]
    mexp_descriptor = module_audit['symbols'][MEXP_DESCRIPTOR]
    fstack_descriptor = module_audit['symbols'][FSTACK_DESCRIPTOR]
    pxshift_descriptor = module_audit['symbols'][PXSHIFT_DESCRIPTOR]
    dcal_descriptor = module_audit['symbols'][DCAL_DESCRIPTOR]
    s1hires_descriptor = module_audit['symbols'][S1HIRES_DESCRIPTOR]
    rawbit_descriptor = module_audit['symbols'][RAWBIT_DESCRIPTOR]
    burst_descriptor = module_audit['symbols'][BURST_DESCRIPTOR]
    sound_descriptor = module_audit['symbols']['r5sound_menu_descriptor']
    volume_descriptor = module_audit['symbols']['r5sound_volume_descriptor']
    focus_descriptor = module_audit['symbols']['r5focus_menu_descriptor']
    focus_volume_descriptor = module_audit['symbols']['r5focus_volume_descriptor']
    recstart_descriptor = module_audit['symbols']['r5recstart_menu_descriptor']
    recstart_volume_descriptor = module_audit['symbols']['r5recstart_volume_descriptor']
    recstop_descriptor = module_audit['symbols']['r5recstop_menu_descriptor']
    recstop_volume_descriptor = module_audit['symbols']['r5recstop_volume_descriptor']
    rela = elf.get_section_by_name('.rela.dyn')
    plt = elf.get_section_by_name('.rela.plt')
    assert rela['sh_entsize'] == plt['sh_entsize'] == 24
    assert rela['sh_offset']+rela['sh_size'] == plt['sh_offset']
    old_plt = plt.data()
    old_relas = list(struct.iter_unpack('<QQq', rela.data()))
    assert len({a for a, _, _ in old_relas}) == len(old_relas)
    assert not any(a in (GROUP+0x40, GROUP+0x48) for a, _, _ in old_relas if a != GROUP+0x48)
    code_at = (len(runtime_code)+7) & ~7
    appended = bytes(code_at-len(runtime_code))+old_plt
    new_rx_size = len(runtime_code)+len(appended)
    assert new_rx_size <= rx_capacity, 'Menu/RELA copy exceeds reserved RX span'
    plt_va, plt_file = rx+code_at, rx_file+code_at
    assert plt_file+len(old_plt) <= len(image), 'Caller must reserve RX alignment file space'
    changes = []
    def patch(at, after):
        before = bytes(image[at:at+len(after)])
        if before == after: return
        assert len(before) == len(after)
        image[at:at+len(after)] = after
        changes.append(dict(offset=at, before=before.hex(), after=after.hex()))
    def file_at(va):
        for segment in elf.iter_segments():
            if segment['p_type'] == 'PT_LOAD' and segment['p_vaddr'] <= va < segment['p_vaddr']+segment['p_filesz']:
                return segment['p_offset']+va-segment['p_vaddr']
        raise ValueError(hex(va))
    # 1. Color/Tone (gid=21, 0x5053628): insert 0x635 (自定义滤镜), 0x63b (机内 Ultra HDR), 0x63e (多重曝光(叠图))
    group_file = file_at(GROUP)
    assert struct.unpack_from('<I', image, group_file+8)[0] == 7
    parent = bytes(image[group_file:group_file+0x2e0])
    old_records = [parent[16+i*24:16+(i+1)*24] for i in range(7)]
    assert [struct.unpack_from('<Q', r)[0] for r in old_records] == [0x1f1,0x1f2,0x1f3,0x1f4,0x1f5,0x1f6,0x1f9]
    assert parent[16+7*24:16+10*24] == bytes(72)
    new_records = old_records[:2]+[
        struct.pack('<3Q', MENU_ID, descriptor, 0),
        struct.pack('<3Q', UHDR_MENU_ID, uhdr_descriptor, 0),
        struct.pack('<3Q', MEXP_MENU_ID, mexp_descriptor, 0),
    ]+old_records[2:]
    patch(group_file+8, struct.pack('<I',10))
    patch(group_file+16, b''.join(new_records))
    moved = []
    move_lo, move_hi = GROUP+16+2*24, GROUP+16+7*24
    for i, (address, info, addend) in enumerate(old_relas):
        if move_lo <= address < move_hi:
            assert info == 1027
            patch(rela['sh_offset']+i*24, struct.pack('<QQq', address+72, info, addend))
            moved.append(dict(before=hex(address), after=hex(address+72), addend=hex(addend)))
    assert len(moved) == 5
    # 2. Image Quality/Rec (gid=0, 0x504f9b8): replace hidden R5 slot[24] (0x0b0, directly below 0x0af APS-C) with 0x63c (旁轴亮线模式),
    #    reusing slot[24]'s existing .rela.dyn entry (0x504fc18 -> 0x504fc10) so count stays 30 and 0 net new RELAs!
    imgq_file = file_at(IMGQ_GROUP)
    assert struct.unpack_from('<I', image, imgq_file+8)[0] == 30
    assert struct.unpack_from('<3Q', image, imgq_file+16+23*24)[0] == 0x0af
    assert struct.unpack_from('<3Q', image, imgq_file+16+24*24) == (0x0b0, 0, 0x588f1b0)
    patch(imgq_file+16+24*24, struct.pack('<3Q', RF_MENU_ID, rf_descriptor, 0))
    rf_target = IMGQ_GROUP + 16 + 24*24 + 8
    assert rf_target == 0x504fc10
    rf_remapped = 0
    for i, (address, info, addend) in enumerate(old_relas):
        if address == IMGQ_GROUP + 16 + 24*24 + 16:
            assert info == 1027 and addend == 0x588f1b0
            patch(rela['sh_offset']+i*24, struct.pack('<QQq', rf_target, info, rf_descriptor))
            rf_remapped += 1
    assert rf_remapped == 1
    # 3. Zebra Display (gid=0x16, 0x5053908): append 0x63d (像素测光/色温表) at slot[2] (0x5053948)
    zebra_file = file_at(ZEBRA_GROUP)
    assert struct.unpack_from('<I', image, zebra_file+8)[0] == 2
    assert struct.unpack_from('<Q', image, zebra_file+16+0*24)[0] == 0x1fa
    assert struct.unpack_from('<Q', image, zebra_file+16+1*24)[0] == 0x1fb
    assert bytes(image[zebra_file+16+2*24:zebra_file+16+3*24]) == bytes(24)
    patch(zebra_file+8, struct.pack('<I', 3))
    patch(zebra_file+16+2*24, struct.pack('<3Q', SPOT_MENU_ID, spot_descriptor, 0))
    spot_target = ZEBRA_GROUP + 16 + 2*24 + 8
    assert spot_target == 0x5053950
    # 3b. Shooting -> Drive Mode (gid=0x05, 0x5050818): append 0x63f (智能景深合成), 0x640 (多帧高像素合成),
    #     0x643 (RAW色深模式) & 0x644 (电子连拍加速) at slots 10..13
    drive_file = file_at(DRIVE_GROUP)
    assert struct.unpack_from('<I', image, drive_file+8)[0] == 10
    assert struct.unpack_from('<Q', image, drive_file+16+9*24)[0] == 0x13c
    assert bytes(image[drive_file+16+10*24:drive_file+16+14*24]) == bytes(96)
    patch(drive_file+8, struct.pack('<I', 14))
    patch(drive_file+16+10*24, struct.pack('<12Q',
        FSTACK_MENU_ID, fstack_descriptor, 0,
        PXSHIFT_MENU_ID, pxshift_descriptor, 0,
        RAWBIT_MENU_ID, rawbit_descriptor, 0,
        BURST_MENU_ID, burst_descriptor, 0))
    fstack_target = DRIVE_GROUP + 16 + 10*24 + 8
    pxshift_target = DRIVE_GROUP + 16 + 11*24 + 8
    rawbit_target = DRIVE_GROUP + 16 + 12*24 + 8
    burst_target = DRIVE_GROUP + 16 + 13*24 + 8
    assert (fstack_target, pxshift_target, rawbit_target, burst_target) == (0x5050920, 0x5050938, 0x5050950, 0x5050968)
    # 4. Lens Compensation (0x0585ad88): insert 0x638 (副厂矫正) right below 失真补偿 (0xba)
    lens_comp = 0x0585ad88
    lens_comp_file = file_at(lens_comp)
    assert struct.unpack_from('<I', image, lens_comp_file+0x64)[0] == 4
    lc_children = [bytes(image[lens_comp_file+0x70+i*16:lens_comp_file+0x70+(i+1)*16]) for i in range(4)]
    assert [struct.unpack_from('<Q', r)[0] for r in lc_children] == [0xb8, 0xb9, 0xba, 0xbb]
    assert bytes(image[lens_comp_file+0x70+4*16:lens_comp_file+0x70+5*16]) == bytes(16)
    patch(lens_comp_file+0x64, struct.pack('<I', 5))
    patch(lens_comp_file+0x70+3*16, struct.pack('<2Q', LENSWB_MENU_ID, lenswb_descriptor) + lc_children[3])
    lc_moved = 0
    for i, (address, info, addend) in enumerate(old_relas):
        if address == lens_comp + 0x70 + 3*16 + 8:
            assert info == 1027 and addend == 0x05882c48
            patch(rela['sh_offset']+i*24, struct.pack('<QQq', address+16, info, addend))
            lc_moved += 1
    assert lc_moved == 1
    # 4b. Settings -> Finder/Monitor (gid=0x38, 0x505f148): append 0x641 (屏幕校色) at slot 13 & 0x642 (半按高清取景) at slot 14
    dcal_file = file_at(DCAL_GROUP)
    assert struct.unpack_from('<I', image, dcal_file+8)[0] == 13
    assert struct.unpack_from('<Q', image, dcal_file+16+12*24)[0] == 0x433
    assert bytes(image[dcal_file+16+13*24:dcal_file+16+15*24]) == bytes(48)
    patch(dcal_file+8, struct.pack('<I', 15))
    patch(dcal_file+16+13*24, struct.pack('<6Q',
        DCAL_MENU_ID, dcal_descriptor, 0,
        S1HIRES_MENU_ID, s1hires_descriptor, 0))
    dcal_target = DCAL_GROUP + 16 + 13*24 + 8
    s1hires_target = DCAL_GROUP + 16 + 14*24 + 8
    assert (dcal_target, s1hires_target) == (0x505f298, 0x505f2b0)
    image, sound_changes, sound_relas = patch_sound_group(
        image, sound_descriptor, volume_descriptor, focus_descriptor, focus_volume_descriptor,
        recstart_descriptor, recstart_volume_descriptor, recstop_descriptor, recstop_volume_descriptor)
    changes.extend(sound_changes)
    new_target = GROUP+16+2*24+8
    uhdr_target = GROUP+16+3*24+8
    mexp_target = GROUP+16+4*24+8
    lenswb_target = lens_comp+0x70+3*16+8
    assert new_target == 0x5053670 and uhdr_target == 0x5053688 and mexp_target == 0x50536a0 and lenswb_target == 0x0585ae30
    # Nineteen dyn records now consume 456 bytes (0x63c reused existing slot[24] RELA).
    added_relas = [
        (new_target, 1027, descriptor),
        (uhdr_target, 1027, uhdr_descriptor),
        (mexp_target, 1027, mexp_descriptor),
        (spot_target, 1027, spot_descriptor),
        (fstack_target, 1027, fstack_descriptor),
        (pxshift_target, 1027, pxshift_descriptor),
        (rawbit_target, 1027, rawbit_descriptor),
        (burst_target, 1027, burst_descriptor),
        (lenswb_target, 1027, lenswb_descriptor),
        (dcal_target, 1027, dcal_descriptor),
        (s1hires_target, 1027, s1hires_descriptor),
    ] + list(sound_relas)
    assert len(added_relas) == 19
    added_bytes = len(added_relas) * 24
    assert added_bytes == 456
    patch(plt_file, old_plt)
    patch(plt['sh_offset'], b''.join(struct.pack('<QQq', *r) for r in added_relas))
    dynamic = elf.get_section_by_name('.dynamic')
    dynamic_changed = []
    for i, (tag, value) in enumerate(struct.iter_unpack('<qQ', dynamic.data())):
        after = rela['sh_size']+added_bytes if tag == 8 else plt_va if tag == 23 else None
        if after is not None:
            patch(dynamic['sh_offset']+i*16+8, struct.pack('<Q',after))
            dynamic_changed.append(dict(tag=tag,before=hex(value),after=hex(after)))
    assert {r['tag'] for r in dynamic_changed} == {8,23}
    shoff, shentsize = elf['e_shoff'], elf['e_shentsize']
    for i, section in enumerate(elf.iter_sections()):
        if section.name == '.rela.dyn': patch(shoff+i*shentsize+32,struct.pack('<Q',rela['sh_size']+added_bytes))
        if section.name == '.rela.plt':
            patch(shoff+i*shentsize+16,struct.pack('<2Q',plt_va,plt_file))
    # Update the actual new executable PT_LOAD range; module audit stays source-only.
    phoff, phentsize = elf['e_phoff'], elf['e_phentsize']
    for i, segment in enumerate(elf.iter_segments()):
        if segment['p_type']=='PT_LOAD' and segment['p_vaddr']==rx:
            assert segment['p_offset']==rx_file and segment['p_flags']==5
            patch(phoff+i*phentsize+32, struct.pack('<2Q',new_rx_size,new_rx_size))
            break
    else: raise AssertionError('No new RX segment')
    final = ELFFile(io.BytesIO(image))
    new_relas = list(struct.iter_unpack('<QQq', final.get_section_by_name('.rela.dyn').data()))
    assert len(new_relas)==len(old_relas)+19
    assert final.get_section_by_name('.rela.plt').data()==old_plt
    assert len({a for a,_,_ in new_relas})==len(new_relas)
    report = dict(passed=True, menu_id=hex(MENU_ID), uhdr_menu_id=hex(UHDR_MENU_ID), lenswb_menu_id=hex(LENSWB_MENU_ID),
        rf_menu_id=hex(RF_MENU_ID), spot_menu_id=hex(SPOT_MENU_ID), mexp_menu_id=hex(MEXP_MENU_ID),
        fstack_menu_id=hex(FSTACK_MENU_ID), pxshift_menu_id=hex(PXSHIFT_MENU_ID), dcal_menu_id=hex(DCAL_MENU_ID),
        s1hires_menu_id=hex(S1HIRES_MENU_ID), rawbit_menu_id=hex(RAWBIT_MENU_ID), burst_menu_id=hex(BURST_MENU_ID), group=hex(GROUP),
        descriptor_symbol=DESCRIPTOR, descriptor=hex(descriptor),
        uhdr_descriptor=hex(uhdr_descriptor), uhdr_relative_target=hex(uhdr_target),
        mexp_descriptor=hex(mexp_descriptor), mexp_relative_target=hex(mexp_target),
        rf_descriptor=hex(rf_descriptor), rf_relative_target=hex(rf_target),
        spot_descriptor=hex(spot_descriptor), spot_relative_target=hex(spot_target),
        fstack_descriptor=hex(fstack_descriptor), fstack_relative_target=hex(fstack_target),
        pxshift_descriptor=hex(pxshift_descriptor), pxshift_relative_target=hex(pxshift_target),
        lenswb_descriptor=hex(lenswb_descriptor), lenswb_relative_target=hex(lenswb_target),
        dcal_descriptor=hex(dcal_descriptor), dcal_relative_target=hex(dcal_target),
        s1hires_descriptor=hex(s1hires_descriptor), s1hires_relative_target=hex(s1hires_target),
        rawbit_descriptor=hex(rawbit_descriptor), rawbit_relative_target=hex(rawbit_target),
        burst_descriptor=hex(burst_descriptor), burst_relative_target=hex(burst_target),
        count_before=7,count_after=10,new_index=2,moved_relocations=moved,
        new_relative_target=hex(new_target),new_relative_addend=hex(descriptor),
        added_relative_entries=19,sound_menu=dict(menu_id='0x636',group='0x505fcc8',count_before=8,count_after=16,
            descriptor=hex(sound_descriptor),relative_target=hex(sound_relas[0][0]),original_eight_records_exact=True,
            volume_menu_id='0x637',volume_descriptor=hex(volume_descriptor),volume_relative_target=hex(sound_relas[1][0]),
            focus_menu_id='0x639',focus_descriptor=hex(focus_descriptor),focus_relative_target=hex(sound_relas[2][0]),
            focus_volume_menu_id='0x63a',focus_volume_descriptor=hex(focus_volume_descriptor),focus_volume_relative_target=hex(sound_relas[3][0]),
            recstart_menu_id='0x645',recstart_descriptor=hex(recstart_descriptor),recstart_relative_target=hex(sound_relas[4][0]),
            recstart_volume_menu_id='0x646',recstart_volume_descriptor=hex(recstart_volume_descriptor),recstart_volume_relative_target=hex(sound_relas[5][0]),
            recstop_menu_id='0x647',recstop_descriptor=hex(recstop_descriptor),recstop_relative_target=hex(sound_relas[6][0]),
            recstop_volume_menu_id='0x648',recstop_volume_descriptor=hex(recstop_volume_descriptor),recstop_volume_relative_target=hex(sound_relas[7][0]),
            native_volume_GL_fields_changed=0,native_825_On_Off_unchanged=True,native_827_record_and_RELA_unchanged=True,
            independent_volume_steps=10,independent_volume_default=5),
        plt_bytes=len(old_plt),plt_sha256=hashlib.sha256(old_plt).hexdigest(),
        plt_old_va=hex(plt['sh_addr']),plt_va=hex(plt_va),plt_file=plt_file,
        original_relative_fast_count_unchanged=True,dynamic_changes=dynamic_changed,
        runtime_source_bytes=len(runtime_code),final_rx_bytes=new_rx_size,
        all_old_parent_entries_in_order=True,all_PLT_relocations_exact=True,
        original_prefix_reverse_via_changes=True)
    return image, changes, report
