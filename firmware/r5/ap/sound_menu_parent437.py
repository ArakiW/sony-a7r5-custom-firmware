"""Add Sound Option selection and independent private-volume peers for shutter and focus."""
import io,struct
from elftools.elf.elffile import ELFFile
GROUP=0x505fcc8
RECORD=0x505fd98
EXPECTED_IDS=list(range(0x451,0x459))
def patch_sound_group(image,descriptor,volume_descriptor,focus_descriptor,focus_volume_descriptor):
 result=bytearray(image);elf=ELFFile(io.BytesIO(image))
 def offset(va,n):
  for s in elf.iter_segments():
   if s['p_type']=='PT_LOAD' and s['p_vaddr']<=va and va+n<=s['p_vaddr']+s['p_filesz']:return s['p_offset']+va-s['p_vaddr']
  raise ValueError('Unmapped native menu data')
 g=offset(GROUP,0xe8);a=offset(RECORD,96)
 if struct.unpack_from('<III',result,g)!=(0x3c,0x02006032,8):raise ValueError('Unexpected Sound Option header')
 if [struct.unpack_from('<Q',result,g+16+i*24)[0] for i in range(8)]!=EXPECTED_IDS:raise ValueError('Unexpected original peer IDs')
 if bytes(result[a:a+96])!=bytes(96):raise ValueError('New record reserve is not empty')
 for pointer in (descriptor,volume_descriptor,focus_descriptor,focus_volume_descriptor):
  if pointer%8 or not any(s['p_type']=='PT_LOAD' and s['p_flags']==6 and
      s['p_filesz']==0 and s['p_vaddr']<=pointer and
      pointer+0xc0<=s['p_vaddr']+s['p_memsz'] for s in elf.iter_segments()):
   raise ValueError('Descriptor outside current mapped private BSS')
 changes=[]
 def edit(at,after):
  before=bytes(result[at:at+len(after)]);result[at:at+len(after)]=after
  changes.append(dict(offset=at,before=before.hex(),after=after.hex()))
 edit(g+8,struct.pack('<I',12))
 edit(a,struct.pack('<12Q',
  0x636,descriptor,0,
  0x637,volume_descriptor,0,
  0x639,focus_descriptor,0,
  0x63a,focus_volume_descriptor,0))
 old_relas=elf.get_section_by_name('.rela.dyn')
 targets=(RECORD+8,RECORD+24+8,RECORD+48+8,RECORD+72+8)
 if any(r['r_offset'] in targets for r in old_relas.iter_relocations()):raise ValueError('New relative target already used')
 return result,changes,[
  (targets[0],1027,descriptor),
  (targets[1],1027,volume_descriptor),
  (targets[2],1027,focus_descriptor),
  (targets[3],1027,focus_volume_descriptor),
 ]
