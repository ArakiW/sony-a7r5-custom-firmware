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
LOCALSEND_GROUP = 0x505b4d8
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
LOCALSEND_MENU_ID = 0x649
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
LOCALSEND_DESCRIPTOR = 'r5_localsend_menu_descriptor'


def patch_menu_parent(image, rx_file, runtime_code, module_audit, rx_capacity=65536, features=None):
    image = bytearray(image)
    elf = ELFFile(io.BytesIO(image))
    rx = module_audit['rx']
    syms = module_audit['symbols']
    en = (features['enabled'] if features else None)
    def has(fid):
        return True if en is None else bool(en.get(fid, False))
    descriptor = syms[DESCRIPTOR]
    uhdr_descriptor = syms[UHDR_DESCRIPTOR] if has('ultra_hdr') else 0
    lenswb_descriptor = syms[LENSWB_DESCRIPTOR] if has('lens_wb_cal') else 0
    rf_descriptor = syms[RF_DESCRIPTOR] if has('rangefinder_crop') else 0
    spot_descriptor = syms[SPOT_DESCRIPTOR] if has('spot_meter') else 0
    mexp_descriptor = syms[MEXP_DESCRIPTOR] if has('multi_exposure') else 0
    fstack_descriptor = syms[FSTACK_DESCRIPTOR] if has('focus_stack') else 0
    pxshift_descriptor = syms[PXSHIFT_DESCRIPTOR] if has('pixel_shift_240m') else 0
    dcal_descriptor = syms[DCAL_DESCRIPTOR] if has('dcal_lcd') else 0
    s1hires_descriptor = syms[S1HIRES_DESCRIPTOR] if has('s1_hires_hd60') else 0
    rawbit_descriptor = syms[RAWBIT_DESCRIPTOR] if has('eshutter_burst_raw') else 0
    burst_descriptor = syms[BURST_DESCRIPTOR] if has('eshutter_burst_raw') else 0
    localsend_descriptor = syms[LOCALSEND_DESCRIPTOR] if has('localsend_wifi') else 0
    if has('custom_audio_4ch'):
        sound_descriptor = syms['r5sound_menu_descriptor']
        volume_descriptor = syms['r5sound_volume_descriptor']
        focus_descriptor = syms['r5focus_menu_descriptor']
        focus_volume_descriptor = syms['r5focus_volume_descriptor']
        recstart_descriptor = syms['r5recstart_menu_descriptor']
        recstart_volume_descriptor = syms['r5recstart_volume_descriptor']
        recstop_descriptor = syms['r5recstop_menu_descriptor']
        recstop_volume_descriptor = syms['r5recstop_volume_descriptor']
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
    added_relas = []
    # 1. Color/Tone (gid=21, 0x5053628): insert 0x635 (always), plus optional 0x63b (UHDR), 0x63e (MEXP)
    group_file = file_at(GROUP)
    assert struct.unpack_from('<I', image, group_file+8)[0] == 7
    parent = bytes(image[group_file:group_file+0x2e0])
    old_records = [parent[16+i*24:16+(i+1)*24] for i in range(7)]
    assert [struct.unpack_from('<Q', r)[0] for r in old_records] == [0x1f1,0x1f2,0x1f3,0x1f4,0x1f5,0x1f6,0x1f9]
    color_inserts = [(MENU_ID, descriptor)]
    if has('ultra_hdr'): color_inserts.append((UHDR_MENU_ID, uhdr_descriptor))
    if has('multi_exposure'): color_inserts.append((MEXP_MENU_ID, mexp_descriptor))
    ins_bytes = len(color_inserts) * 24
    assert parent[16+7*24:16+7*24+ins_bytes] == bytes(ins_bytes)
    new_records = old_records[:2] + [struct.pack('<3Q', mid, desc, 0) for mid, desc in color_inserts] + old_records[2:]
    patch(group_file+8, struct.pack('<I', 7 + len(color_inserts)))
    patch(group_file+16, b''.join(new_records))
    moved = []
    move_lo, move_hi = GROUP+16+2*24, GROUP+16+7*24
    for i, (address, info, addend) in enumerate(old_relas):
        if move_lo <= address < move_hi:
            assert info == 1027
            patch(rela['sh_offset']+i*24, struct.pack('<QQq', address+ins_bytes, info, addend))
            moved.append(dict(before=hex(address), after=hex(address+ins_bytes), addend=hex(addend)))
    assert len(moved) == 5
    new_target = GROUP+16+2*24+8
    uhdr_target = 0
    mexp_target = 0
    for idx, (mid, desc) in enumerate(color_inserts):
        t = GROUP + 16 + (2 + idx) * 24 + 8
        added_relas.append((t, 1027, desc))
        if mid == UHDR_MENU_ID: uhdr_target = t
        elif mid == MEXP_MENU_ID: mexp_target = t
    # 2. Image Quality/Rec (gid=0, 0x504f9b8): replace hidden R5 slot[24] (0x0b0) with 0x63c (旁轴亮线模式)
    rf_target = 0
    if has('rangefinder_crop'):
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
    # 3. Zebra Display (gid=0x16, 0x5053908): append 0x63d (像素测光/色温表)
    spot_target = 0
    if has('spot_meter'):
        zebra_file = file_at(ZEBRA_GROUP)
        assert struct.unpack_from('<I', image, zebra_file+8)[0] == 2
        assert struct.unpack_from('<Q', image, zebra_file+16+0*24)[0] == 0x1fa
        assert struct.unpack_from('<Q', image, zebra_file+16+1*24)[0] == 0x1fb
        assert bytes(image[zebra_file+16+2*24:zebra_file+16+3*24]) == bytes(24)
        patch(zebra_file+8, struct.pack('<I', 3))
        patch(zebra_file+16+2*24, struct.pack('<3Q', SPOT_MENU_ID, spot_descriptor, 0))
        spot_target = ZEBRA_GROUP + 16 + 2*24 + 8
        assert spot_target == 0x5053950
        added_relas.append((spot_target, 1027, spot_descriptor))
    # 3b. Shooting -> Drive Mode (gid=0x05, 0x5050818): append enabled items among 0x63f, 0x640, 0x643, 0x644
    fstack_target = pxshift_target = rawbit_target = burst_target = 0
    drive_inserts = []
    if has('focus_stack'): drive_inserts.append((FSTACK_MENU_ID, fstack_descriptor))
    if has('pixel_shift_240m'): drive_inserts.append((PXSHIFT_MENU_ID, pxshift_descriptor))
    if has('eshutter_burst_raw'):
        drive_inserts.append((RAWBIT_MENU_ID, rawbit_descriptor))
        drive_inserts.append((BURST_MENU_ID, burst_descriptor))
    if drive_inserts:
        drive_file = file_at(DRIVE_GROUP)
        assert struct.unpack_from('<I', image, drive_file+8)[0] == 10
        assert struct.unpack_from('<Q', image, drive_file+16+9*24)[0] == 0x13c
        assert bytes(image[drive_file+16+10*24:drive_file+16+(10+len(drive_inserts))*24]) == bytes(24*len(drive_inserts))
        patch(drive_file+8, struct.pack('<I', 10 + len(drive_inserts)))
        patch(drive_file+16+10*24, b''.join(struct.pack('<3Q', mid, desc, 0) for mid, desc in drive_inserts))
        for idx, (mid, desc) in enumerate(drive_inserts):
            t = DRIVE_GROUP + 16 + (10 + idx) * 24 + 8
            added_relas.append((t, 1027, desc))
            if mid == FSTACK_MENU_ID: fstack_target = t
            elif mid == PXSHIFT_MENU_ID: pxshift_target = t
            elif mid == RAWBIT_MENU_ID: rawbit_target = t
            elif mid == BURST_MENU_ID: burst_target = t
    # 4. Lens Compensation (0x0585ad88): insert 0x638 (副厂矫正) right below 失真补偿 (0xba)
    lenswb_target = 0
    if has('lens_wb_cal'):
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
        lenswb_target = lens_comp+0x70+3*16+8
        assert lenswb_target == 0x0585ae30
        added_relas.append((lenswb_target, 1027, lenswb_descriptor))
    # 4b. Settings -> Finder/Monitor (gid=0x38, 0x505f148): append enabled items among 0x641 (屏幕校色), 0x642 (半按高清取景)
    dcal_target = s1hires_target = 0
    finder_inserts = []
    if has('dcal_lcd'): finder_inserts.append((DCAL_MENU_ID, dcal_descriptor))
    if has('s1_hires_hd60'): finder_inserts.append((S1HIRES_MENU_ID, s1hires_descriptor))
    if finder_inserts:
        dcal_file = file_at(DCAL_GROUP)
        assert struct.unpack_from('<I', image, dcal_file+8)[0] == 13
        assert struct.unpack_from('<Q', image, dcal_file+16+12*24)[0] == 0x433
        assert bytes(image[dcal_file+16+13*24:dcal_file+16+(13+len(finder_inserts))*24]) == bytes(24*len(finder_inserts))
        patch(dcal_file+8, struct.pack('<I', 13 + len(finder_inserts)))
        patch(dcal_file+16+13*24, b''.join(struct.pack('<3Q', mid, desc, 0) for mid, desc in finder_inserts))
        for idx, (mid, desc) in enumerate(finder_inserts):
            t = DCAL_GROUP + 16 + (13 + idx) * 24 + 8
            added_relas.append((t, 1027, desc))
            if mid == DCAL_MENU_ID: dcal_target = t
            elif mid == S1HIRES_MENU_ID: s1hires_target = t
    # 4c. Network -> Transfer/Remote (gid=36, 0x505b4d8): append 0x649 (LocalSend 无线快传)
    localsend_target = 0
    if has('localsend_wifi'):
        ls_file = file_at(LOCALSEND_GROUP)
        assert struct.unpack_from('<I', image, ls_file+8)[0] == 7
        assert struct.unpack_from('<Q', image, ls_file+16+6*24)[0] == 0x2b9
        assert bytes(image[ls_file+16+7*24:ls_file+16+8*24]) == bytes(24)
        patch(ls_file+8, struct.pack('<I', 8))
        patch(ls_file+16+7*24, struct.pack('<3Q', LOCALSEND_MENU_ID, localsend_descriptor, 0))
        localsend_target = LOCALSEND_GROUP + 16 + 7*24 + 8
        assert localsend_target == 0x505b598
        added_relas.append((localsend_target, 1027, localsend_descriptor))
    sound_relas = []
    if has('custom_audio_4ch'):
        image, sound_changes, sound_relas = patch_sound_group(
            image, sound_descriptor, volume_descriptor, focus_descriptor, focus_volume_descriptor,
            recstart_descriptor, recstart_volume_descriptor, recstop_descriptor, recstop_volume_descriptor)
        changes.extend(sound_changes)
        added_relas.extend(sound_relas)
    assert 1 <= len(added_relas) <= 20
    added_bytes = len(added_relas) * 24
    assert added_bytes <= 480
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
    assert len(new_relas)==len(old_relas)+len(added_relas)
    assert final.get_section_by_name('.rela.plt').data()==old_plt
    assert len({a for a,_,_ in new_relas})==len(new_relas)
    report = dict(passed=True, menu_id=hex(MENU_ID), uhdr_menu_id=hex(UHDR_MENU_ID), lenswb_menu_id=hex(LENSWB_MENU_ID),
        rf_menu_id=hex(RF_MENU_ID), spot_menu_id=hex(SPOT_MENU_ID), mexp_menu_id=hex(MEXP_MENU_ID),
        fstack_menu_id=hex(FSTACK_MENU_ID), pxshift_menu_id=hex(PXSHIFT_MENU_ID), dcal_menu_id=hex(DCAL_MENU_ID),
        s1hires_menu_id=hex(S1HIRES_MENU_ID), rawbit_menu_id=hex(RAWBIT_MENU_ID), burst_menu_id=hex(BURST_MENU_ID),
        localsend_menu_id=hex(LOCALSEND_MENU_ID), group=hex(GROUP),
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
        localsend_descriptor=hex(localsend_descriptor), localsend_relative_target=hex(localsend_target),
        count_before=7,count_after=7+len(color_inserts),new_index=2,moved_relocations=moved,
        new_relative_target=hex(new_target),new_relative_addend=hex(descriptor),
        added_relative_entries=len(added_relas),
        sound_menu=(dict(menu_id='0x64a',group='0x505fcc8',count_before=8,count_after=16,
            descriptor=hex(sound_descriptor),relative_target=hex(sound_relas[0][0]),original_eight_records_exact=True,
            volume_menu_id='0x637',volume_descriptor=hex(volume_descriptor),volume_relative_target=hex(sound_relas[1][0]),
            focus_menu_id='0x639',focus_descriptor=hex(focus_descriptor),focus_relative_target=hex(sound_relas[2][0]),
            focus_volume_menu_id='0x63a',focus_volume_descriptor=hex(focus_volume_descriptor),focus_volume_relative_target=hex(sound_relas[3][0]),
            recstart_menu_id='0x645',recstart_descriptor=hex(recstart_descriptor),recstart_relative_target=hex(sound_relas[4][0]),
            recstart_volume_menu_id='0x646',recstart_volume_descriptor=hex(recstart_volume_descriptor),recstart_volume_relative_target=hex(sound_relas[5][0]),
            recstop_menu_id='0x647',recstop_descriptor=hex(recstop_descriptor),recstop_relative_target=hex(sound_relas[6][0]),
            recstop_volume_menu_id='0x648',recstop_volume_descriptor=hex(recstop_volume_descriptor),recstop_volume_relative_target=hex(sound_relas[7][0]),
            native_volume_GL_fields_changed=0,native_825_On_Off_unchanged=True,native_827_record_and_RELA_unchanged=True,
            independent_volume_steps=10,independent_volume_default=5) if has('custom_audio_4ch') else None),
        plt_bytes=len(old_plt),plt_sha256=hashlib.sha256(old_plt).hexdigest(),
        plt_old_va=hex(plt['sh_addr']),plt_va=hex(plt_va),plt_file=plt_file,
        original_relative_fast_count_unchanged=True,dynamic_changes=dynamic_changed,
        runtime_source_bytes=len(runtime_code),final_rx_bytes=new_rx_size,
        all_old_parent_entries_in_order=True,all_PLT_relocations_exact=True,
        original_prefix_reverse_via_changes=True)
    return image, changes, report
