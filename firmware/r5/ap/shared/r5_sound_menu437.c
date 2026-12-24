/* Minimal native option lists for mode-aware custom sounds sharing the cold-boot R5S catalog:
 *   - Still-only (exact Sony 0x0456 mode mask):   Shutter (0x636/0x637) & Focus (0x639/0x63a)
 *   - Movie/S&Q-only (exact Sony 0x0457 mask):    REC Start (0x645/0x646) & REC Stop (0x647/0x648)
 * No SD enumeration, durable writes, conversion or native sound RPC runs on UI. */
#include "r5_sound_menu437.h"
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void r5_native_menu_insert(void *,const void *,const void *);
extern void r5_native_row_insert(void *,const void *,const void *);
struct pair {uint64_t key;const void *pointer;};
unsigned char r5sound_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5sound_menu_rows[R5SOUND_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5sound_volume_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char volume_rows[R5SOUND_VOLUME_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5focus_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5focus_menu_rows[R5FOCUS_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5focus_volume_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char focus_volume_rows[R5FOCUS_VOLUME_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5recstart_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5recstart_menu_rows[R5RECSTART_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5recstart_volume_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char recstart_volume_rows[R5RECSTART_VOLUME_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5recstop_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5recstop_menu_rows[R5RECSTOP_ROW_COUNT][0x80] __attribute__((aligned(8)));
unsigned char r5recstop_volume_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char recstop_volume_rows[R5RECSTOP_VOLUME_ROW_COUNT][0x80] __attribute__((aligned(8)));
static struct pair menu_pairs[8],row_pairs[R5SOUND_ROW_COUNT],volume_pairs[R5SOUND_VOLUME_ROW_COUNT];
static struct pair focus_row_pairs[R5FOCUS_ROW_COUNT],focus_volume_pairs[R5FOCUS_VOLUME_ROW_COUNT];
static struct pair recstart_row_pairs[R5RECSTART_ROW_COUNT],recstart_volume_pairs[R5RECSTART_VOLUME_ROW_COUNT];
static struct pair recstop_row_pairs[R5RECSTOP_ROW_COUNT],recstop_volume_pairs[R5RECSTOP_VOLUME_ROW_COUNT];
static unsigned initialized,volume_staged,focus_volume_staged,recstart_volume_staged,recstop_volume_staged,gui_revision;
static void copy(unsigned char *d,const unsigned char *s,unsigned n){while(n--)*d++=*s++;}
static void put32(unsigned char *d,unsigned off,uint32_t v){for(unsigned i=0;i<4;i++)d[off+i]=(unsigned char)(v>>(8*i));}
static void putptr(unsigned char *d,unsigned off,const void *v){uintptr_t x=(uintptr_t)v;for(unsigned i=0;i<sizeof x;i++)d[off+i]=(unsigned char)(x>>(8*i));}
static unsigned count(void){unsigned n=r5sound_count();return n>R5SOUND_MAX_FILES?R5SOUND_MAX_FILES:n;}
static void refresh(void){
 if(__atomic_load_n(&initialized,__ATOMIC_ACQUIRE)){
  uint32_t rows=count()+1u;
  __atomic_store_n((uint32_t *)(void *)(r5sound_menu_descriptor+0x54),rows,__ATOMIC_RELEASE);
  __atomic_store_n((uint32_t *)(void *)(r5focus_menu_descriptor+0x54),rows,__ATOMIC_RELEASE);
  __atomic_store_n((uint32_t *)(void *)(r5recstart_menu_descriptor+0x54),rows,__ATOMIC_RELEASE);
  __atomic_store_n((uint32_t *)(void *)(r5recstop_menu_descriptor+0x54),rows,__ATOMIC_RELEASE);
 }
}
static unsigned yes(void){refresh();return 1;}
static unsigned no(void){return 0;}
unsigned r5sound_menu_selected(void){unsigned n=r5sound_selected();refresh();return n<=count()?n:0;}
void r5sound_menu_stage(unsigned raw){(void)raw;}
int r5sound_menu_commit(unsigned alias){unsigned n=alias-R5SOUND_ROW_FIRST;if(n>=R5SOUND_ROW_COUNT||n>count())return -1;return r5sound_request(n);}
unsigned r5sound_volume_menu_get(void){unsigned v=volume_staged;if(!v)v=r5sound_volume_get();return (v>=1&&v<=10?v:5)-1;}
void r5sound_volume_menu_stage(unsigned raw){if(raw<10)volume_staged=raw+1;}
int r5sound_volume_menu_commit(unsigned alias){unsigned n=alias-R5SOUND_VOLUME_ROW_FIRST;int rc=n<10?r5sound_volume_enqueue(n+1):-1;volume_staged=0;return rc;}
unsigned r5focus_menu_selected(void){unsigned n=r5focus_selected();refresh();return n<=count()?n:0;}
void r5focus_menu_stage(unsigned raw){(void)raw;}
int r5focus_menu_commit(unsigned alias){unsigned n=alias-R5FOCUS_ROW_FIRST;if(n>=R5FOCUS_ROW_COUNT||n>count())return -1;return r5focus_request(n);}
unsigned r5focus_volume_menu_get(void){unsigned v=focus_volume_staged;if(!v)v=r5focus_volume_get();return (v>=1&&v<=10?v:5)-1;}
void r5focus_volume_menu_stage(unsigned raw){if(raw<10)focus_volume_staged=raw+1;}
int r5focus_volume_menu_commit(unsigned alias){unsigned n=alias-R5FOCUS_VOLUME_ROW_FIRST;int rc=n<10?r5focus_volume_enqueue(n+1):-1;focus_volume_staged=0;return rc;}
unsigned r5recstart_menu_selected(void){unsigned n=r5recstart_selected();refresh();return n<=count()?n:0;}
void r5recstart_menu_stage(unsigned raw){(void)raw;}
int r5recstart_menu_commit(unsigned alias){unsigned n=alias-R5RECSTART_ROW_FIRST;if(n>=R5RECSTART_ROW_COUNT||n>count())return -1;return r5recstart_request(n);}
unsigned r5recstart_volume_menu_get(void){unsigned v=recstart_volume_staged;if(!v)v=r5recstart_volume_get();return (v>=1&&v<=10?v:5)-1;}
void r5recstart_volume_menu_stage(unsigned raw){if(raw<10)recstart_volume_staged=raw+1;}
int r5recstart_volume_menu_commit(unsigned alias){unsigned n=alias-R5RECSTART_VOLUME_ROW_FIRST;int rc=n<10?r5recstart_volume_enqueue(n+1):-1;recstart_volume_staged=0;return rc;}
unsigned r5recstop_menu_selected(void){unsigned n=r5recstop_selected();refresh();return n<=count()?n:0;}
void r5recstop_menu_stage(unsigned raw){(void)raw;}
int r5recstop_menu_commit(unsigned alias){unsigned n=alias-R5RECSTOP_ROW_FIRST;if(n>=R5RECSTOP_ROW_COUNT||n>count())return -1;return r5recstop_request(n);}
unsigned r5recstop_volume_menu_get(void){unsigned v=recstop_volume_staged;if(!v)v=r5recstop_volume_get();return (v>=1&&v<=10?v:5)-1;}
void r5recstop_volume_menu_stage(unsigned raw){if(raw<10)recstop_volume_staged=raw+1;}
int r5recstop_volume_menu_commit(unsigned alias){unsigned n=alias-R5RECSTOP_VOLUME_ROW_FIRST;int rc=n<10?r5recstop_volume_enqueue(n+1):-1;recstop_volume_staged=0;return rc;}
unsigned r5sound_menu_gui_changed(void){
 unsigned revision=r5sound_revision();
 unsigned changed=volume_staged||focus_volume_staged||recstart_volume_staged||recstop_volume_staged||revision!=gui_revision;
 volume_staged=0;focus_volume_staged=0;recstart_volume_staged=0;recstop_volume_staged=0;gui_revision=revision;return changed;
}
unsigned r5sound_menu_row_available(unsigned id){
 unsigned n=id-R5SOUND_VOLUME_ROW_FIRST;if(n<R5SOUND_VOLUME_ROW_COUNT)return !r5sound_volume_blocked();
 n=id-R5SOUND_ROW_FIRST;if(n<R5SOUND_ROW_COUNT)return n<=count();
 n=id-R5FOCUS_VOLUME_ROW_FIRST;if(n<R5FOCUS_VOLUME_ROW_COUNT)return !r5focus_volume_blocked();
 n=id-R5FOCUS_ROW_FIRST;if(n<R5FOCUS_ROW_COUNT)return n<=count();
 n=id-R5RECSTART_VOLUME_ROW_FIRST;if(n<R5RECSTART_VOLUME_ROW_COUNT)return !r5recstart_volume_blocked();
 n=id-R5RECSTART_ROW_FIRST;if(n<R5RECSTART_ROW_COUNT)return n<=count();
 n=id-R5RECSTOP_VOLUME_ROW_FIRST;if(n<R5RECSTOP_VOLUME_ROW_COUNT)return !r5recstop_volume_blocked();
 n=id-R5RECSTOP_ROW_FIRST;return n<R5RECSTOP_ROW_COUNT&&n<=count();
}
/* Exact Sony A7R V 4.00 mode-visibility bitmasks (+0x28..+0x53) copied verbatim
 * from 0x0456 (Audio Signals, Still-only) & 0x0457 (Audio Signals Start/End, Movie/S&Q-only). */
static void set_mode_visibility(unsigned char *d,unsigned movie_only){
 static const uint32_t still_mask[11]={
  0x00000101u,0x00000000u,0x00000000u,0x00000000u,0x00010001u,0x00000000u,
  0x00000000u,0x00010000u,0x00000001u,0x00010001u,0x00010001u
 };
 static const uint32_t movie_mask[11]={
  0x00000101u,0x00010001u,0x00010001u,0x00010001u,0x00000000u,0x00010000u,
  0x00010001u,0x00000000u,0x00010000u,0x00000000u,0x00000000u
 };
 const uint32_t *m=movie_only?movie_mask:still_mask;
 for(unsigned i=0;i<11u;i++)put32(d,0x28u+i*4u,m[i]);
}
static void table(unsigned char *d,unsigned char rows[][0x80],struct pair *pairs,unsigned first,unsigned names,unsigned title,unsigned help,unsigned icon,unsigned total,unsigned movie_only,const void *get,const void *stage,const void *commit,const void *blocked){
 copy(d,r5_native_menu_template,0xc0);
 put32(d,0,title);put32(d,4,~0u);put32(d,8,~0u);
 put32(d,0x0c,help);put32(d,0x10,~0u);
 put32(d,0x18,0x20000001u);put32(d,0x1c,0x20000001u);
 put32(d,0x20,0x2edu);put32(d,0x24,0x0d4u);
 set_mode_visibility(d,movie_only);
 put32(d,0x54,total);putptr(d,0x58,rows);
 put32(d,0x60,icon);put32(d,0x64,0x39fcu);
 putptr(d,0x70,(const void *)yes);putptr(d,0x78,get);
 putptr(d,0x80,stage);putptr(d,0x88,commit);
 putptr(d,0x90,0);putptr(d,0x98,0);putptr(d,0xa0,0);putptr(d,0xa8,blocked);putptr(d,0xb0,0);
 for(unsigned n=0;n<total;n++){
  unsigned char *r=rows[n];copy(r,r5_native_row_template,0x80);
  put32(r,0,first+n);put32(r,4,first+n);put32(r,8,names+n);
  put32(r,0xc,~0u);put32(r,0x10,help);put32(r,0x14,~0u);put32(r,0x18,0x4cfu);
  put32(r,0x20,~0u);put32(r,0x24,~0u);put32(r,0x28,~0u);put32(r,0x2c,~0u);
  put32(r,0x34,n);put32(r,0x38,0x39fcu);
  r[0x6c]=0x36;r[0x6d]=0;r[0x6e]=0x36;r[0x6f]=0;
  r[0x74]=0x86;r[0x75]=0x10;r[0x76]=0x12;r[0x77]=0;r[0x78]=0x4f;r[0x79]=0;put32(r,0x7c,0);
  pairs[n].key=first+n;pairs[n].pointer=r;
 }
}
static void initialize(void){
 if(__atomic_load_n(&initialized,__ATOMIC_ACQUIRE))return;
 table(r5sound_menu_descriptor,r5sound_menu_rows,row_pairs,R5SOUND_ROW_FIRST,R5SOUND_NAME_RESOURCE,R5SOUND_TITLE_RESOURCE,R5SOUND_HELP_RESOURCE,0x02001e7au,R5SOUND_ROW_COUNT,0u,(const void*)r5sound_menu_selected,(const void*)r5sound_menu_stage,(const void*)r5sound_menu_commit,(const void*)no);
 table(r5sound_volume_descriptor,volume_rows,volume_pairs,R5SOUND_VOLUME_ROW_FIRST,R5SOUND_VOLUME_NAME_RESOURCE,R5SOUND_VOLUME_TITLE_RESOURCE,R5SOUND_VOLUME_HELP_RESOURCE,0x02001e7au,R5SOUND_VOLUME_ROW_COUNT,0u,(const void*)r5sound_volume_menu_get,(const void*)r5sound_volume_menu_stage,(const void*)r5sound_volume_menu_commit,(const void*)r5sound_volume_blocked);
 table(r5focus_menu_descriptor,r5focus_menu_rows,focus_row_pairs,R5FOCUS_ROW_FIRST,R5FOCUS_NAME_RESOURCE,R5FOCUS_TITLE_RESOURCE,R5FOCUS_HELP_RESOURCE,0x02001e7bu,R5FOCUS_ROW_COUNT,0u,(const void*)r5focus_menu_selected,(const void*)r5focus_menu_stage,(const void*)r5focus_menu_commit,(const void*)no);
 table(r5focus_volume_descriptor,focus_volume_rows,focus_volume_pairs,R5FOCUS_VOLUME_ROW_FIRST,R5FOCUS_VOLUME_NAME_RESOURCE,R5FOCUS_VOLUME_TITLE_RESOURCE,R5FOCUS_VOLUME_HELP_RESOURCE,0x02001e7bu,R5FOCUS_VOLUME_ROW_COUNT,0u,(const void*)r5focus_volume_menu_get,(const void*)r5focus_volume_menu_stage,(const void*)r5focus_volume_menu_commit,(const void*)r5focus_volume_blocked);
 table(r5recstart_menu_descriptor,r5recstart_menu_rows,recstart_row_pairs,R5RECSTART_ROW_FIRST,R5RECSTART_NAME_RESOURCE,R5RECSTART_TITLE_RESOURCE,R5RECSTART_HELP_RESOURCE,0x02001e84u,R5RECSTART_ROW_COUNT,1u,(const void*)r5recstart_menu_selected,(const void*)r5recstart_menu_stage,(const void*)r5recstart_menu_commit,(const void*)no);
 table(r5recstart_volume_descriptor,recstart_volume_rows,recstart_volume_pairs,R5RECSTART_VOLUME_ROW_FIRST,R5RECSTART_VOLUME_NAME_RESOURCE,R5RECSTART_VOLUME_TITLE_RESOURCE,R5RECSTART_VOLUME_HELP_RESOURCE,0x02001e84u,R5RECSTART_VOLUME_ROW_COUNT,1u,(const void*)r5recstart_volume_menu_get,(const void*)r5recstart_volume_menu_stage,(const void*)r5recstart_volume_menu_commit,(const void*)r5recstart_volume_blocked);
 table(r5recstop_menu_descriptor,r5recstop_menu_rows,recstop_row_pairs,R5RECSTOP_ROW_FIRST,R5RECSTOP_NAME_RESOURCE,R5RECSTOP_TITLE_RESOURCE,R5RECSTOP_HELP_RESOURCE,0x02001e85u,R5RECSTOP_ROW_COUNT,1u,(const void*)r5recstop_menu_selected,(const void*)r5recstop_menu_stage,(const void*)r5recstop_menu_commit,(const void*)no);
 table(r5recstop_volume_descriptor,recstop_volume_rows,recstop_volume_pairs,R5RECSTOP_VOLUME_ROW_FIRST,R5RECSTOP_VOLUME_NAME_RESOURCE,R5RECSTOP_VOLUME_TITLE_RESOURCE,R5RECSTOP_VOLUME_HELP_RESOURCE,0x02001e85u,R5RECSTOP_VOLUME_ROW_COUNT,1u,(const void*)r5recstop_volume_menu_get,(const void*)r5recstop_volume_menu_stage,(const void*)r5recstop_volume_menu_commit,(const void*)r5recstop_volume_blocked);
 menu_pairs[0]=(struct pair){R5SOUND_MENU_ID,r5sound_menu_descriptor};
 menu_pairs[1]=(struct pair){R5SOUND_VOLUME_MENU_ID,r5sound_volume_descriptor};
 menu_pairs[2]=(struct pair){R5FOCUS_MENU_ID,r5focus_menu_descriptor};
 menu_pairs[3]=(struct pair){R5FOCUS_VOLUME_MENU_ID,r5focus_volume_descriptor};
 menu_pairs[4]=(struct pair){R5RECSTART_MENU_ID,r5recstart_menu_descriptor};
 menu_pairs[5]=(struct pair){R5RECSTART_VOLUME_MENU_ID,r5recstart_volume_descriptor};
 menu_pairs[6]=(struct pair){R5RECSTOP_MENU_ID,r5recstop_menu_descriptor};
 menu_pairs[7]=(struct pair){R5RECSTOP_VOLUME_MENU_ID,r5recstop_volume_descriptor};
 __atomic_store_n(&initialized,1,__ATOMIC_RELEASE);refresh();
}
void r5sound_menu_catalog_changed(void){refresh();}
void r5sound_menu_register_extra(void *m){initialize();r5_native_menu_insert(m,menu_pairs,menu_pairs+8);}
void r5sound_rows_register_extra(void *m){
 initialize();
 r5_native_row_insert(m,row_pairs,row_pairs+R5SOUND_ROW_COUNT);
 r5_native_row_insert(m,volume_pairs,volume_pairs+R5SOUND_VOLUME_ROW_COUNT);
 r5_native_row_insert(m,focus_row_pairs,focus_row_pairs+R5FOCUS_ROW_COUNT);
 r5_native_row_insert(m,focus_volume_pairs,focus_volume_pairs+R5FOCUS_VOLUME_ROW_COUNT);
 r5_native_row_insert(m,recstart_row_pairs,recstart_row_pairs+R5RECSTART_ROW_COUNT);
 r5_native_row_insert(m,recstart_volume_pairs,recstart_volume_pairs+R5RECSTART_VOLUME_ROW_COUNT);
 r5_native_row_insert(m,recstop_row_pairs,recstop_row_pairs+R5RECSTOP_ROW_COUNT);
 r5_native_row_insert(m,recstop_volume_pairs,recstop_volume_pairs+R5RECSTOP_VOLUME_ROW_COUNT);
}
const char *r5sound_menu_text(unsigned id){
 static const char levels[10][5]={"10%","20%","30%","40%","50%","60%","70%","80%","90%","100%"};
 if(id==R5SOUND_VOLUME_TITLE_RESOURCE)return "自定义快门声音量";
 if(id==R5FOCUS_VOLUME_TITLE_RESOURCE)return "自定义对焦音量";
 if(id==R5RECSTART_VOLUME_TITLE_RESOURCE)return "自定义开始录像音量";
 if(id==R5RECSTOP_VOLUME_TITLE_RESOURCE)return "自定义停止录像音量";
 if(id==R5SOUND_VOLUME_HELP_RESOURCE||id==R5FOCUS_VOLUME_HELP_RESOURCE||
    id==R5RECSTART_VOLUME_HELP_RESOURCE||id==R5RECSTOP_VOLUME_HELP_RESOURCE)return "独立音量10%–100%；默认50%";
 unsigned v=id-R5SOUND_VOLUME_NAME_RESOURCE;if(v<10)return levels[v];
 v=id-R5FOCUS_VOLUME_NAME_RESOURCE;if(v<10)return levels[v];
 v=id-R5RECSTART_VOLUME_NAME_RESOURCE;if(v<10)return levels[v];
 v=id-R5RECSTOP_VOLUME_NAME_RESOURCE;if(v<10)return levels[v];
 if(id==R5SOUND_TITLE_RESOURCE)return "自定义快门声";
 if(id==R5SOUND_HELP_RESOURCE){const char *s=r5sound_status();return s&&*s?s:"冷启动导入SD根目录R5S；Hi/Hi+自动切回原生";}
 if(id==R5FOCUS_TITLE_RESOURCE)return "自定义对焦音";
 if(id==R5FOCUS_HELP_RESOURCE){const char *s=r5focus_status();return s&&*s?s:"冷启动导入SD根目录R5S；Hi/Hi+自动切回原生";}
 if(id==R5RECSTART_TITLE_RESOURCE)return "自定义开始录像音";
 if(id==R5RECSTART_HELP_RESOURCE){const char *s=r5recstart_status();return s&&*s?s:"冷启动导入SD根目录R5S；开始录像时播放";}
 if(id==R5RECSTOP_TITLE_RESOURCE)return "自定义停止录像音";
 if(id==R5RECSTOP_HELP_RESOURCE){const char *s=r5recstop_status();return s&&*s?s:"冷启动导入SD根目录R5S；停止录像时播放";}
 unsigned n=id-R5SOUND_NAME_RESOURCE;
 if(n<R5SOUND_ROW_COUNT){if(!n)return "关闭";if(n>count())return "";const char *s=r5sound_name(n);return s?s:"";}
 n=id-R5FOCUS_NAME_RESOURCE;
 if(n<R5FOCUS_ROW_COUNT){if(!n)return "关闭";if(n>count())return "";const char *s=r5sound_name(n);return s?s:"";}
 n=id-R5RECSTART_NAME_RESOURCE;
 if(n<R5RECSTART_ROW_COUNT){if(!n)return "关闭";if(n>count())return "";const char *s=r5sound_name(n);return s?s:"";}
 n=id-R5RECSTOP_NAME_RESOURCE;
 if(n<R5RECSTOP_ROW_COUNT){if(!n)return "关闭";if(n>count())return "";const char *s=r5sound_name(n);return s?s:"";}
 return 0;
}
