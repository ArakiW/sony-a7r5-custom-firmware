/* One filesystem worker, shared with the 4.36 filter service. Event callbacks
 * only publish atomic metadata. Import never calls any audio/CP interface.
 * Shares two CP sound slots (kind17 priority 6, kind18 priority 3) across modes
 * with zero extra CP DMM leases:
 *   - Still mode:     kind17 = Custom Shutter, kind18 = Custom Focus (PIN kind4->18)
 *                     In High-Speed Continuous (Hi / Hi+ ONLY: drv==1 && cspd<=1):
 *                     auto-falls back to fast native electronic shutter (0..7)
 *                     and fast native AF beep (kind18 unbound, DMM kept hot).
 *   - Movie/S&Q mode: kind17 = Custom REC Start (gate hook 0x34c3424 -> kind17),
 *                     kind18 = Custom REC Stop  (gate hook 0x34ec590 -> kind18, OP7 gain-only). */
#include "r5sound_runtime.h"
#include "r5sound_catalog.h"
#include "r5sound_store.h"
#include "r5sound_scan.h"
#include "r5_shutter_backend.h"
#include "r5_shutter_bridge_native.h"
#include "r5_shutter_ap.h"
#include "r5_runtime_session.h"
#include "r5sound_package.h"
#include <string.h>
extern void *r5_stage411_dlsym(void *,const char *);
extern int r5_native_fsys_open(const char *,uint32_t,uint64_t *);
extern int r5_native_fsys_read(uint64_t,void *,uint64_t,uint64_t *);
extern int r5_native_fsys_close(uint64_t);
extern int r5_native_fsys_find_first(const char *,void *);
extern int r5_native_fsys_find_next(void *);
extern uint32_t r5_osal_msg_size(const void *);
extern void r5sound_menu_catalog_changed(void);
extern uint32_t r5_native_drive_mode_get(void);
extern uint32_t r5ss_native_silent_get(void);
extern uint32_t r5ss_native_signals_get(void);
extern const uint8_t *r5ss_native_beep_table_get(void);
extern const uint32_t *r5ss_native_still_movie_ptr(void);
extern const uint32_t *r5ss_native_cont_speed_ptr(void);
extern void r5ss_native_sysnd_start_wrap(const void *,uint32_t *);
extern void r5_ui_native_model_lock(void *);
extern void r5_ui_native_model_unlock(void *);
#define LOAD(p) __atomic_load_n((p),__ATOMIC_ACQUIRE)
#define STORE(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
static struct {
 r5sound_catalog catalog;
 uint32_t published,initial[2],completed[2],media[2];
 uint32_t epoch,token,revision,resuming,bridge_bound,shutter_resumed,focus_resumed;
 /* Still Shutter (slot 0) + HW kind17 state */
 uint32_t selected,request,queued_request,status,step;
 uint32_t desired,changing,changing_is_movie,changing_from_swap,attempts,retry,generation,fault,volume;
 uint32_t last_start,last_stop,logged_play,logged_stop,target_step,volume_request,logged_done,seen_exposures,logged_gate,persisted,restoring,shutter_busy_ticks;
 uint32_t hw17_sel,hw17_step,hw17_is_movie;
 /* Still Focus (slot 1) + HW kind18 state */
 uint32_t focus_selected,focus_request,focus_queued_request,focus_status,focus_step;
 uint32_t focus_token,focus_desired,focus_changing,focus_changing_is_movie,focus_changing_from_swap,focus_attempts,focus_retry,focus_generation,focus_fault,focus_volume;
 uint32_t focus_target_step,focus_volume_request,focus_persisted,focus_restoring,focus_busy_ticks;
 uint32_t hw18_sel,hw18_step,hw18_is_movie;
 /* Movie/S&Q REC Start (slot 2 -> HW kind17) & REC Stop (slot 3 -> HW kind18) */
 uint32_t rec_start_selected,rec_start_request,rec_start_queued_request,rec_start_status,rec_start_step;
 uint32_t rec_stop_selected,rec_stop_request,rec_stop_queued_request,rec_stop_status,rec_stop_step;
 /* Atomic fast-path flags shared with inbound / REC hooks */
 uint32_t hs_burst_suppress,native_shutter_forced_mask;
 uint32_t rec_start_ready,rec_stop_ready,rec_inflight17,rec_inflight18;
 uint32_t rec_diag_seq,rec_diag_logged,rec_diag_kind,rec_diag_st,rec_diag_pst;
 void *(*alloc)(size_t);void (*free)(void *);
 uint8_t *audio;uint32_t encoded_bytes;
 uint8_t *focus_audio;uint32_t focus_encoded_bytes;
 r5ss_scheduler scheduler;r5ss_native_backend backend;
 r5ss_native_backend focus_backend;
} run;
enum {S_READY,S_SCAN,S_SCAN_ERROR,S_REQUEST,S_LOADING,S_ACTIVE,S_OFF,S_QUERY,S_REGISTER,S_SAVE_ERROR,S_BOOT_ERROR,S_POLICY,S_PLAY_ERROR};
enum {CFG_SHUTTER=0,CFG_FOCUS=1,CFG_RECSTART=2,CFG_RECSTOP=3};
static const char*status_text(uint32_t req,uint32_t st){
 if(req||LOAD(&run.resuming))return "正在启用";
 switch(st){
 case S_SCAN:return "正在导入声音包";
 case S_REQUEST:case S_LOADING:return "正在启用";
 case S_ACTIVE:return "已启用";
 case S_OFF:return "已关闭";
 case S_SCAN_ERROR:case S_QUERY:case S_REGISTER:case S_SAVE_ERROR:case S_BOOT_ERROR:case S_POLICY:case S_PLAY_ERROR:return "失败：详见R5SOUND.LOG";
 default:return "冷启动导入声音包";
 }
}
static uint32_t rd32_le(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t rd64_le(const uint8_t *p){return (uint64_t)rd32_le(p)|((uint64_t)rd32_le(p+4)<<32);}
static uint32_t current_is_movie(void){
 uint64_t lock[4]={0,0,0,0};
 r5_ui_native_model_lock(lock);
 const uint32_t *p=r5ss_native_still_movie_ptr();
 uint32_t m=p?*p:0u;
 r5_ui_native_model_unlock(lock);
 return m!=0u?1u:0u;
}
static uint32_t current_cont_speed(void){
 uint64_t lock[4]={0,0,0,0};
 r5_ui_native_model_lock(lock);
 const uint32_t *p=r5ss_native_cont_speed_ptr();
 uint32_t s=p?*p:3u;
 r5_ui_native_model_unlock(lock);
 return s;
}
int r5sound_burst_watch_active(void){
 return LOAD(&run.published)&&(LOAD(&run.selected)||LOAD(&run.focus_selected)||
        LOAD(&run.rec_start_selected)||LOAD(&run.rec_stop_selected));
}
unsigned r5sound_volume_get(void){unsigned s=LOAD(&run.step);return s?s:5;}
unsigned r5sound_revision(void){return LOAD(&run.revision);}
int r5sound_volume_blocked(void){return !LOAD(&run.published)||!LOAD(&run.selected)||LOAD(&run.request)||LOAD(&run.resuming)||LOAD(&run.fault);}
int r5sound_volume_enqueue(unsigned step){
 if(step<1||step>10||r5sound_volume_blocked())return -1;
 uint32_t z=0;if(!__atomic_compare_exchange_n(&run.request,&z,0x100u|step,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 r5_session_wake();
 return 0;
}
unsigned r5sound_count(void){return LOAD(&run.published)?run.catalog.count:0;}
const char*r5sound_name(unsigned i){return i&&i<=r5sound_count()?run.catalog.entries[i-1].name:0;}
unsigned r5sound_selected(void){return LOAD(&run.selected);}
const char*r5sound_status(void){return status_text(LOAD(&run.request),LOAD(&run.status));}
static int enqueue_slot(uint32_t *req,uint32_t *queued,uint32_t val){
 uint32_t z=0;
 if(__atomic_compare_exchange_n(req,&z,val,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){r5_session_wake();return 0;}
 STORE(queued,val);
 z=0;
 if(__atomic_compare_exchange_n(req,&z,val,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
  uint32_t expect=val;
  (void)__atomic_compare_exchange_n(queued,&expect,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
 }
 r5_session_wake();
 return 0;
}
int r5sound_request(unsigned i){
 if(LOAD(&run.resuming))return 1;
 if(!LOAD(&run.published)||i>run.catalog.count||LOAD(&run.fault))return -1;
 return enqueue_slot(&run.request,&run.queued_request,i+1);
}
unsigned r5focus_volume_get(void){unsigned s=LOAD(&run.focus_step);return s?s:5;}
int r5focus_volume_blocked(void){return !LOAD(&run.published)||!LOAD(&run.focus_selected)||LOAD(&run.focus_request)||LOAD(&run.resuming)||LOAD(&run.focus_fault);}
int r5focus_volume_enqueue(unsigned step){
 if(step<1||step>10||r5focus_volume_blocked())return -1;
 uint32_t z=0;if(!__atomic_compare_exchange_n(&run.focus_request,&z,0x100u|step,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 r5_session_wake();
 return 0;
}
unsigned r5focus_selected(void){return LOAD(&run.focus_selected);}
const char*r5focus_status(void){return status_text(LOAD(&run.focus_request),LOAD(&run.focus_status));}
int r5focus_request(unsigned i){
 if(LOAD(&run.resuming))return 1;
 if(!LOAD(&run.published)||i>run.catalog.count||LOAD(&run.focus_fault))return -1;
 return enqueue_slot(&run.focus_request,&run.focus_queued_request,i+1);
}
unsigned r5recstart_volume_get(void){unsigned s=LOAD(&run.rec_start_step);return s?s:5;}
int r5recstart_volume_blocked(void){return !LOAD(&run.published)||!LOAD(&run.rec_start_selected)||LOAD(&run.rec_start_request)||LOAD(&run.resuming)||LOAD(&run.fault);}
int r5recstart_volume_enqueue(unsigned step){
 if(step<1||step>10||r5recstart_volume_blocked())return -1;
 uint32_t z=0;if(!__atomic_compare_exchange_n(&run.rec_start_request,&z,0x100u|step,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 r5_session_wake();
 return 0;
}
unsigned r5recstart_selected(void){return LOAD(&run.rec_start_selected);}
const char*r5recstart_status(void){return status_text(LOAD(&run.rec_start_request),LOAD(&run.rec_start_status));}
int r5recstart_request(unsigned i){
 if(LOAD(&run.resuming))return 1;
 if(!LOAD(&run.published)||i>run.catalog.count||LOAD(&run.fault))return -1;
 return enqueue_slot(&run.rec_start_request,&run.rec_start_queued_request,i+1);
}
unsigned r5recstop_volume_get(void){unsigned s=LOAD(&run.rec_stop_step);return s?s:5;}
int r5recstop_volume_blocked(void){return !LOAD(&run.published)||!LOAD(&run.rec_stop_selected)||LOAD(&run.rec_stop_request)||LOAD(&run.resuming)||LOAD(&run.focus_fault);}
int r5recstop_volume_enqueue(unsigned step){
 if(step<1||step>10||r5recstop_volume_blocked())return -1;
 uint32_t z=0;if(!__atomic_compare_exchange_n(&run.rec_stop_request,&z,0x100u|step,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 r5_session_wake();
 return 0;
}
unsigned r5recstop_selected(void){return LOAD(&run.rec_stop_selected);}
const char*r5recstop_status(void){return status_text(LOAD(&run.rec_stop_request),LOAD(&run.rec_stop_status));}
int r5recstop_request(unsigned i){
 if(LOAD(&run.resuming))return 1;
 if(!LOAD(&run.published)||i>run.catalog.count||LOAD(&run.focus_fault))return -1;
 return enqueue_slot(&run.rec_stop_request,&run.rec_stop_queued_request,i+1);
}
int r5sound_rec_start_gate(void){
 if(!LOAD(&run.rec_start_selected))return 1;
 if(!__atomic_load_n(&run.rec_start_ready,__ATOMIC_ACQUIRE))return 0;
 __atomic_fetch_add(&run.rec_inflight17,1u,__ATOMIC_SEQ_CST);
 if(!__atomic_load_n(&run.rec_start_ready,__ATOMIC_SEQ_CST)){
  __atomic_fetch_sub(&run.rec_inflight17,1u,__ATOMIC_SEQ_CST);
  return 0;
 }
 uint32_t silent=r5ss_native_silent_get();
 uint32_t signals=r5ss_native_signals_get();
 uint32_t st=0xeee1u;
 if(silent==1u){
  uint32_t local[4]={R5SS_NATIVE_KIND,0u,0x0100u,0u};
  st=~0u;
  r5ss_native_sysnd_start_wrap(local,&st);
  if(st){
   (void)r5ss_native_focus_stop18();
   (void)r5ss_native_stop17_best_effort();
   st=~0u;
   r5ss_native_sysnd_start_wrap(local,&st);
  }
 }
 STORE(&run.rec_diag_kind,R5SS_NATIVE_KIND);
 STORE(&run.rec_diag_st,st);
 STORE(&run.rec_diag_pst,((silent&0xffu)<<16)|((signals&0xffu)<<24));
 __atomic_fetch_add(&run.rec_diag_seq,1u,__ATOMIC_RELEASE);
 r5_session_wake();
 __atomic_fetch_sub(&run.rec_inflight17,1u,__ATOMIC_SEQ_CST);
 return 0;
}
int r5sound_rec_stop_gate(void){
 if(!LOAD(&run.rec_stop_selected))return 1;
 if(!__atomic_load_n(&run.rec_stop_ready,__ATOMIC_ACQUIRE))return 0;
 __atomic_fetch_add(&run.rec_inflight18,1u,__ATOMIC_SEQ_CST);
 if(!__atomic_load_n(&run.rec_stop_ready,__ATOMIC_SEQ_CST)){
  __atomic_fetch_sub(&run.rec_inflight18,1u,__ATOMIC_SEQ_CST);
  return 0;
 }
 uint32_t silent=r5ss_native_silent_get();
 uint32_t signals=r5ss_native_signals_get();
 uint32_t st=0xeee1u;
 if(silent==1u){
  uint32_t local[4]={R5SS_FOCUS_KIND,0u,0x0100u,0u};
  st=~0u;
  r5ss_native_sysnd_start_wrap(local,&st);
  if(st){
   (void)r5ss_native_stop17_best_effort();
   st=~0u;
   r5ss_native_sysnd_start_wrap(local,&st);
  }
 }
 STORE(&run.rec_diag_kind,R5SS_FOCUS_KIND);
 STORE(&run.rec_diag_st,st);
 STORE(&run.rec_diag_pst,((silent&0xffu)<<16)|((signals&0xffu)<<24));
 __atomic_fetch_add(&run.rec_diag_seq,1u,__ATOMIC_RELEASE);
 r5_session_wake();
 __atomic_fetch_sub(&run.rec_inflight18,1u,__ATOMIC_SEQ_CST);
 return 0;
}
void r5sound_initial(uint32_t a,uint32_t b){STORE(&run.initial[0],a);STORE(&run.initial[1],b);}
void r5sound_completed(uint32_t slot){if(slot<2)STORE(&run.completed[slot],1);}
void r5sound_media(uint32_t slot,uint32_t status,uint32_t drive){if(slot<2&&!(status==0x31u&&(LOAD(&run.media[slot])&0x100u)))STORE(&run.media[slot],!status&&drive>='A'&&drive<='Z'?0x100u|drive:0);}
void r5sound_power(const uint32_t*m){if(m&&(m[0]==0x920143u||m[0]==0x92015au))r5ss_bridge_power();}
void r5sound_inbound(const uint8_t*p,uint32_t source){
 if(LOAD(&run.hs_burst_suppress)||!LOAD(&run.token)||LOAD(&run.fault)||!r5_session_current())return;
 r5ss_exposure e;if(r5ss_parse_exposure(p,r5_osal_msg_size(p),source,&e)){__atomic_add_fetch(&run.seen_exposures,1,__ATOMIC_RELEASE);(void)r5ss_expose(&run.scheduler,e);r5_session_wake();}
}
static unsigned drive(void){for(unsigned i=0;i<2;i++){uint32_t v=LOAD(&run.media[i]);if(v&0x100u)return v&255u;}return 0;}
static void logit(const char*stage,const char*name,int rc,const uint32_t*v,unsigned n){r5sound_log(drive(),stage,name,rc,v,n);}
static void storage_log(void*c,const char*stage,const char*name,int rc,uint32_t a,uint32_t b){(void)c;uint32_t v[2]={a,b};logit(stage,name,rc,v,2);}
static int directory(struct r5_lut_directory*d,r5sound_storage*s){
 struct r5_lut_directory_api a;memset(d,0,sizeof(*d));
 uint8_t*scratch=run.alloc(65537);if(!scratch)return -1;
 int rc=r5_native_lut_directory_api_init(&a);
 if(!rc)rc=r5_lut_directory_acquire(d,&a,scratch,65537);
 run.free(scratch);if(rc){if(d->phase==2)(void)r5_lut_directory_release(d);return -1;}
 r5sound_storage_bind(s,d);uintptr_t log=(uintptr_t)storage_log;__asm__ volatile("" : "+r"(log));s->log=(void*)log;return 0;
}
struct scan_context {r5sound_storage*s;r5sound_catalog**c;unsigned card;uint32_t media;};
static int scan_current(void*p){struct scan_context*c=p;return r5_session_current()&&LOAD(&run.media[c->card])==c->media;}
static int visit(void*p,const char*name,size_t nb,uint64_t expected,uint8_t attr){
 struct scan_context*c=p;(void)attr;uint32_t info[2]={(uint32_t)expected,c->card};logit("PACKAGE_FOUND",name,0,info,2);
 int rc=0;uint8_t*package=0;
 if(!scan_current(c)||!ss_valid_name(name,nb))return R5SOUND_IO;
 if(expected<R5SOUND_PACKAGE_HEADER_BYTES+320u||expected>R5SOUND_PACKAGE_MAX_BYTES){logit("PACKAGE_SIZE_REJECT",name,-1,info,2);goto done;}
 package=run.alloc((size_t)expected);if(!package){logit("PACKAGE_ALLOC_FAILED",name,-1,info,2);rc=R5SOUND_IO;goto done;}
 char path[260];path[0]=(char)(c->media&255u);path[1]=':';path[2]='/';memcpy(path+3,name,nb);path[nb+3]=0;
 uint64_t h=0;rc=r5_native_fsys_open(path,1,&h);size_t used=0;
 if(rc){logit("PACKAGE_OPEN_FAILED",name,rc,info,2);rc=R5SOUND_IO;goto done;}
 while(used<(size_t)expected){uint64_t got=0;size_t n=(size_t)expected-used;if(n>65536)n=65536;
  rc=r5_native_fsys_read(h,package+used,n,&got);if(rc||got>n||!scan_current(c)){rc=-1;break;}used+=(size_t)got;if(!got)break;}
 if(!rc&&used==(size_t)expected){uint8_t tail;uint64_t got=0;rc=r5_native_fsys_read(h,&tail,1,&got);if(got||!scan_current(c))rc=-1;}
 if(r5_native_fsys_close(h))rc=-1;
 if(rc||used!=(size_t)expected){logit("PACKAGE_READ_FAILED",name,rc?rc:-1,info,2);rc=R5SOUND_IO;goto done;}
 if(!*c->c){*c->c=run.alloc(sizeof(**c->c));if(!*c->c){rc=R5SOUND_IO;goto done;}memset(*c->c,0,sizeof(**c->c));}
 rc=r5sound_catalog_add(c->s,*c->c,c->card,name,nb,package,used);
 if(rc==R5SOUND_BAD){logit("PACKAGE_FORMAT_REJECT",name,rc,info,2);rc=0;}
done:
 if(package)run.free(package);
 if(!r5sound_worker_yield()||!scan_current(c))return R5SOUND_IO;
 return rc;
}
void r5sound_boot(void){
 if(!r5_session_current())return;
 if(!run.alloc){run.alloc=(void*)r5_stage411_dlsym(0,"malloc");run.free=(void*)r5_stage411_dlsym(0,"free");}
 if(!run.alloc||!run.free){STORE(&run.status,S_BOOT_ERROR);STORE(&run.focus_status,S_BOOT_ERROR);STORE(&run.rec_start_status,S_BOOT_ERROR);STORE(&run.rec_stop_status,S_BOOT_ERROR);return;}
 if(LOAD(&run.published))return;
 uint8_t scratch[R5SOUND_INDEX_BYTES];r5sound_catalog*c=0;
 struct r5_lut_directory d;r5sound_storage s;int rc=-1;
 unsigned selected=0,fselected=0,rs_sel=0,rp_sel=0;
 if(directory(&d,&s))goto done;
 logit("BUILD_R5S442_ZEROCONFLICT",0,0,0,0);
 rc=r5sound_catalog_load(&s,&run.catalog,scratch,sizeof scratch);
 if(rc<0){logit("CATALOG_LOAD_FAILED",0,rc,0,0);memset(&run.catalog,0,sizeof run.catalog);}
 if(r5_session_cold_start()){
  STORE(&run.status,S_SCAN);STORE(&run.focus_status,S_SCAN);STORE(&run.rec_start_status,S_SCAN);STORE(&run.rec_stop_status,S_SCAN);
  int failed=0,scanned=0;
  for(unsigned card=0;card<2;card++){
   uint32_t media=LOAD(&run.media[card]);if(!(media&0x100u)){if(LOAD(&run.initial[card])-1u<2u){failed=1;logit("CARD_NOT_READY",0,-1,&card,1);}continue;}
   if(!LOAD(&run.completed[card])){failed=1;logit("CARD_SCAN_NOT_READY",0,-1,&card,1);continue;}
   struct scan_context ctx={&s,&c,card,media};uint64_t fileinfo[512];struct r5sound_scan_result result;
   uintptr_t a=(uintptr_t)r5_native_fsys_find_first,b=(uintptr_t)r5_native_fsys_find_next,x=(uintptr_t)scan_current;
   __asm__ volatile("" : "+r"(a),"+r"(b),"+r"(x));struct r5sound_scan_api api={(void*)a,(void*)b,(void*)x,&ctx};
   logit("SCAN_BEGIN",0,0,&card,1);int scan=r5sound_scan_root(&api,(char)(media&255u),fileinfo,sizeof fileinfo,visit,&ctx,&result);
   uint32_t values[7]={card,result.entries,result.packages,result.unsafe,(uint32_t)result.native_status,(uint32_t)result.visitor_status,c?c->count:0};logit("SCAN_END",0,scan,values,7);scanned++;
   if(scan)failed=1;
  }
  if(!failed&&scanned&&c&&c->count&&r5_session_current()){rc=r5sound_catalog_publish(&s,c,&run.catalog,scratch,sizeof scratch);if(!rc)run.catalog=*c;else failed=1;}
  unsigned st=failed?S_SCAN_ERROR:S_READY;
  STORE(&run.status,st);STORE(&run.focus_status,st);STORE(&run.rec_start_status,st);STORE(&run.rec_stop_status,st);
  logit(failed?"IMPORT_KEEP_PREVIOUS":"IMPORT_COMPLETE",0,failed,&run.catalog.count,1);
 }
 if(!r5_session_current()){(void)r5_lut_directory_release(&d);rc=-1;goto done;}
 unsigned step=5,fstep=5,rs_step=5,rp_step=5;
 int vol=r5sound_volume_load(&s,&step);STORE(&run.step,step);logit("VOLUME_LOAD",0,vol,&step,1);
 int sel=r5sound_selection_load(&s,&run.catalog,&selected);if(sel)logit("SELECTION_LOAD_FAILED",0,sel,0,0);
 int fvol=r5focus_volume_load(&s,&fstep);STORE(&run.focus_step,fstep);logit("FOCUS_VOLUME_LOAD",0,fvol,&fstep,1);
 int fsel=r5focus_selection_load(&s,&run.catalog,&fselected);if(fsel)logit("FOCUS_SEL_LOAD_FAILED",0,fsel,0,0);
 int rsvol=r5recstart_volume_load(&s,&rs_step);STORE(&run.rec_start_step,rs_step);logit("RECST_VOL_LOAD",0,rsvol,&rs_step,1);
 int rssel=r5recstart_selection_load(&s,&run.catalog,&rs_sel);if(rssel)logit("RECST_SEL_LOAD_FAILED",0,rssel,0,0);
 int rpvol=r5recstop_volume_load(&s,&rp_step);STORE(&run.rec_stop_step,rp_step);logit("RECSP_VOL_LOAD",0,rpvol,&rp_step,1);
 int rpsel=r5recstop_selection_load(&s,&run.catalog,&rp_sel);if(rpsel)logit("RECSP_SEL_LOAD_FAILED",0,rpsel,0,0);
 if(r5_lut_directory_release(&d)){rc=-1;goto done;}
 run.epoch=r5_session_epoch();
 STORE(&run.selected,selected);STORE(&run.status,selected?S_ACTIVE:S_OFF);
 STORE(&run.focus_selected,fselected);STORE(&run.focus_status,fselected?S_ACTIVE:S_OFF);
 STORE(&run.rec_start_selected,rs_sel);STORE(&run.rec_start_status,rs_sel?S_ACTIVE:S_OFF);
 STORE(&run.rec_stop_selected,rp_sel);STORE(&run.rec_stop_status,rp_sel?S_ACTIVE:S_OFF);
 STORE(&run.published,1);r5sound_menu_catalog_changed();rc=0;
 r5_session_wake();
done:
 if(c)run.free(c);
 if(rc<0){STORE(&run.status,S_BOOT_ERROR);STORE(&run.focus_status,S_BOOT_ERROR);STORE(&run.rec_start_status,S_BOOT_ERROR);STORE(&run.rec_stop_status,S_BOOT_ERROR);}
}
static void diagnostic_for(const char*stage,int rc,unsigned desired,const r5ss_native_backend*b,const char*tag){
 uint32_t v[R5SS_BRIDGE_DIAG_WORDS];r5ss_bridge_diagnostics(v);
 logit(stage,desired?r5sound_name(desired):0,rc,v,R5SS_BRIDGE_DIAG_WORDS);
 const uint32_t backend[]={1,b->fault,b->last_native,b->cleanup_fault,b->cleanup_native,
  b->registered,b->cp_owned,b->ap_owned,b->mapped,(uint32_t)b->cp.handle,(uint32_t)b->ap.handle,
  run.epoch,r5_session_epoch()};
 logit(tag,0,rc,backend,sizeof backend/sizeof backend[0]);
}
static void diagnostic(const char*stage,int rc){diagnostic_for(stage,rc,run.desired,&run.backend,"BACKEND_STATE");}
static void focus_diagnostic(const char*stage,int rc){diagnostic_for(stage,rc,run.focus_desired,&run.focus_backend,"FOCUS_BACKEND_STATE");}
static void end_request(unsigned status,int fault){
 uint32_t is_mv=run.changing_is_movie;
 uint32_t *st_p=is_mv?&run.rec_start_status:&run.status;
 uint32_t *sel_p=is_mv?&run.rec_start_selected:&run.selected;
 uint32_t *req_p=is_mv?&run.rec_start_request:&run.request;
 uint32_t *q_p=is_mv?&run.rec_start_queued_request:&run.queued_request;
 STORE(st_p,status);
 if(fault||status==S_POLICY||status==S_PLAY_ERROR||(run.changing_from_swap&&status!=S_ACTIVE&&status!=S_OFF)){
  STORE(sel_p,0);run.hw17_sel=0;run.hw17_step=0;
  __atomic_store_n(&run.rec_start_ready,0u,__ATOMIC_SEQ_CST);
  (void)r5ss_configure(&run.scheduler,0,0);
 }
 if(fault)STORE(&run.fault,1);
 if(!fault&&!is_mv&&LOAD(&run.selected)&&run.backend.registered){
  r5ss_native_policy policy;
  if(run.backend.volume_step==r5sound_volume_get()&&!r5ss_native_gate(&policy))
   (void)r5ss_configure(&run.scheduler,run.backend.installed_generation,policy.audible);
  else {STORE(&run.selected,0);run.hw17_sel=0;(void)r5ss_configure(&run.scheduler,0,0);}
 }
 if(run.audio&&!run.backend.mapped&&!run.backend.ap_owned){run.free(run.audio);run.audio=0;run.backend.encoded=0;}
 if(!run.changing_from_swap){
  uint32_t next=0;
  if(!fault&&status!=S_SAVE_ERROR&&status!=S_POLICY&&status!=S_PLAY_ERROR&&!LOAD(&run.resuming)){
   next=__atomic_exchange_n(q_p,0,__ATOMIC_ACQ_REL);
   if(next&&(next&0x100u)&&!LOAD(sel_p))next=0;
  }else STORE(q_p,0);
  STORE(req_p,next);
 }
 run.changing=run.restoring=run.shutter_busy_ticks=run.changing_from_swap=0;
 __atomic_add_fetch(&run.revision,1,__ATOMIC_RELEASE);
}
static void end_focus_request(unsigned status,int fault){
 uint32_t is_mv=run.focus_changing_is_movie;
 uint32_t *st_p=is_mv?&run.rec_stop_status:&run.focus_status;
 uint32_t *sel_p=is_mv?&run.rec_stop_selected:&run.focus_selected;
 uint32_t *req_p=is_mv?&run.rec_stop_request:&run.focus_request;
 uint32_t *q_p=is_mv?&run.rec_stop_queued_request:&run.focus_queued_request;
 STORE(st_p,status);
 if(fault||(run.focus_changing_from_swap&&status!=S_ACTIVE&&status!=S_OFF)){
  STORE(sel_p,0);if(fault)STORE(&run.focus_fault,1);
  run.hw18_sel=0;run.hw18_step=0;
  __atomic_store_n(&run.rec_stop_ready,0u,__ATOMIC_SEQ_CST);
 }
 if(run.focus_audio&&!run.focus_backend.mapped&&!run.focus_backend.ap_owned){
  run.free(run.focus_audio);run.focus_audio=0;run.focus_backend.encoded=0;
 }
 if(!run.focus_changing_from_swap){
  uint32_t next=0;
  if(!fault&&status!=S_SAVE_ERROR&&!LOAD(&run.resuming)){
   next=__atomic_exchange_n(q_p,0,__ATOMIC_ACQ_REL);
   if(next&&(next&0x100u)&&!LOAD(sel_p))next=0;
  }else STORE(q_p,0);
  STORE(req_p,next);
 }
 run.focus_changing=run.focus_restoring=run.focus_busy_ticks=run.focus_changing_from_swap=0;
 __atomic_add_fetch(&run.revision,1,__ATOMIC_RELEASE);
}
static int load_audio_slot(unsigned desired,uint32_t volume,uint8_t**buf,uint32_t*bytes_out,const char*stage){
 const r5sound_entry*e=&run.catalog.entries[desired-1];
 if(e->bytes<R5SOUND_PACKAGE_HEADER_BYTES+320u||e->bytes>R5SOUND_PACKAGE_MAX_BYTES)return -1;
 struct r5_lut_directory d;r5sound_storage s;size_t n=0;int rc=directory(&d,&s);
 if(rc)return -1;
 *buf=run.alloc(R5SOUND_STAGING_BYTES);
 if(!*buf)rc=-1;else rc=r5sound_catalog_audio(&s,e,volume,*buf,R5SOUND_STAGING_BYTES,&n);
 if(r5_lut_directory_release(&d))rc=-1;
 if(!r5_session_current())rc=-1;
 if(!rc)*bytes_out=(uint32_t)n;
 if(!r5_session_current())rc=-1;logit(stage,r5sound_name(desired),rc,&volume,1);return rc;
}
static int save_config(unsigned index,unsigned step,unsigned slot){
 struct r5_lut_directory d;r5sound_storage s;int rc=directory(&d,&s);
 if(!rc){
  if(slot==CFG_FOCUS)rc=step?r5focus_volume_save(&s,step):r5focus_selection_save(&s,&run.catalog,index);
  else if(slot==CFG_RECSTART)rc=step?r5recstart_volume_save(&s,step):r5recstart_selection_save(&s,&run.catalog,index);
  else if(slot==CFG_RECSTOP)rc=step?r5recstop_volume_save(&s,step):r5recstop_selection_save(&s,&run.catalog,index);
  else rc=step?r5sound_volume_save(&s,step):r5sound_selection_save(&s,&run.catalog,index);
  if(r5_lut_directory_release(&d))rc=-1;
 }
 return rc;
}
static int resume_config(void){
 struct r5_lut_directory d;r5sound_storage s;
 unsigned step=5,selected=0,fstep=5,fselected=0,rs_step=5,rs_sel=0,rp_step=5,rp_sel=0;
 if(directory(&d,&s))return -1;
 int vol=r5sound_volume_load(&s,&step);
 int sel=r5sound_selection_load(&s,&run.catalog,&selected);
 int fvol=r5focus_volume_load(&s,&fstep);
 int fsel=r5focus_selection_load(&s,&run.catalog,&fselected);
 int rsvol=r5recstart_volume_load(&s,&rs_step);
 int rssel=r5recstart_selection_load(&s,&run.catalog,&rs_sel);
 int rpvol=r5recstop_volume_load(&s,&rp_step);
 int rpsel=r5recstop_selection_load(&s,&run.catalog,&rp_sel);
 int close=r5_lut_directory_release(&d);
 if(vol<0||sel<0||fvol<0||fsel<0||rsvol<0||rssel<0||rpvol<0||rpsel<0||close||!r5_session_current())return -1;
 STORE(&run.step,step);STORE(&run.focus_step,fstep);
 STORE(&run.rec_start_step,rs_step);STORE(&run.rec_stop_step,rp_step);
 STORE(&run.selected,selected);STORE(&run.status,selected?S_ACTIVE:S_OFF);
 STORE(&run.focus_selected,fselected);STORE(&run.focus_status,fselected?S_ACTIVE:S_OFF);
 STORE(&run.rec_start_selected,rs_sel);STORE(&run.rec_start_status,rs_sel?S_ACTIVE:S_OFF);
 STORE(&run.rec_stop_selected,rp_sel);STORE(&run.rec_stop_status,rp_sel?S_ACTIVE:S_OFF);
 run.hw17_sel=run.hw17_step=run.hw18_sel=run.hw18_step=0u;
 return 0;
}
/* Re-enable (enable=1) or restore-disable (enable=0) stock Sony shutter sound
 * entries 0..7 in CP sysnd without touching NVRAM Audio Signals setting.
 * Matches Sony 0x347b5a4 field layout 1:1 (including entry+0x0c -> req.pad44). */
static uint32_t apply_native_shutter_table(int enable,uint32_t mask){
 uint32_t applied=0u;
 for(uint32_t idx=0u;idx<8u;idx++){
  if(!enable&&!(mask&(1u<<idx)))continue;
  uint8_t entry[0xb0];
  uint64_t lock[4]={0,0,0,0};
  r5_ui_native_model_lock(lock);
  const uint8_t *tbl=r5ss_native_beep_table_get();
  if(tbl)memcpy(entry,tbl+idx*0xb0u,sizeof entry);
  r5_ui_native_model_unlock(lock);
  if(!tbl)break;
  uint8_t prio=entry[0x00];
  uint8_t kind=entry[0x01];
  uint32_t w28=rd32_le(entry+0x04);
  uint32_t w24=rd32_le(entry+0x08);
  uint32_t w2c=rd32_le(entry+0x0c);
  uint64_t bytes=rd64_le(entry+0x10);
  uint64_t phys=rd64_le(entry+0x20);
  if(!phys||!bytes||bytes>0x200000u||kind>=R5SS_NATIVE_KIND)continue;
  r5ss_table_request req={0};
  req.enabled=enable?1u:0u;
  req.kind=kind;
  req.physical=phys;
  req.bytes=bytes;
  req.priority=prio;
  req.continuous=w24?1u:0u;
  req.cont_length=w24;
  req.cont_first_length=w28;
  req.pad44=w2c;
  uint32_t st=~0u;
  r5ss_native_set_table(&req,&st);
  if(!st)applied|=1u<<idx;
 }
 return applied;
}
static void sync_native_burst_shutter(uint32_t cur_movie,uint32_t drv,uint32_t cspd,uint32_t in_hs_burst){
 r5ss_native_policy policy;
 if(r5ss_native_gate(&policy))return;
 uint32_t signals=r5ss_native_signals_get();
 if(signals!=2u){run.native_shutter_forced_mask=0u;return;}
 uint32_t want=(!cur_movie&&in_hs_burst&&LOAD(&run.selected)!=0u&&policy.audible)?1u:0u;
 if(want&&!run.native_shutter_forced_mask){
  uint32_t m=apply_native_shutter_table(1,0xffu);
  run.native_shutter_forced_mask=m;
  uint32_t lv[4]={m,drv,cspd,signals};
  logit("BURST_SHUTTER_NATIVE",0,0,lv,4);
 }else if(!want&&run.native_shutter_forced_mask){
  uint32_t m=run.native_shutter_forced_mask;
  (void)apply_native_shutter_table(0,m);
  run.native_shutter_forced_mask=0u;
  uint32_t lv[4]={m,drv,cspd,signals};
  logit("BURST_SHUTTER_RESTORE",0,0,lv,4);
 }
}
static void drain_inactive_request(uint32_t *req_p,uint32_t *q_p,uint32_t *sel_p,uint32_t *stp_p,uint32_t *st_p,unsigned slot){
 uint32_t req=LOAD(req_p);
 if(!req)return;
 uint32_t is_vol=!!(req&0x100u);
 uint32_t desired=is_vol?LOAD(sel_p):(req-1u);
 uint32_t step=is_vol?(req&255u):0u;
 int rc=save_config(desired,step,slot);
 if(!rc){
  if(is_vol)STORE(stp_p,step);
  else {STORE(sel_p,desired);STORE(st_p,desired?S_ACTIVE:S_OFF);}
 }else STORE(st_p,S_SAVE_ERROR);
 uint32_t next=0;
 if(!rc&&!LOAD(&run.resuming)){
  next=__atomic_exchange_n(q_p,0,__ATOMIC_ACQ_REL);
  if(next&&(next&0x100u)&&!LOAD(sel_p))next=0;
 }else STORE(q_p,0);
 STORE(req_p,next);
 __atomic_add_fetch(&run.revision,1,__ATOMIC_RELEASE);
}
static uint32_t rec_start_matches_hw17(void){
 uint32_t rs=LOAD(&run.rec_start_selected);
 uint32_t rst=LOAD(&run.rec_start_step)?LOAD(&run.rec_start_step):5u;
 return rs&&run.hw17_sel==rs&&run.hw17_step==rst&&
        run.backend.registered&&!run.backend.shutter_pending_bind&&
        run.backend.shutter_bind_mode!=0u?1u:0u;
}
static uint32_t rec_stop_matches_hw18(void){
 uint32_t rp=LOAD(&run.rec_stop_selected);
 uint32_t rpt=LOAD(&run.rec_stop_step)?LOAD(&run.rec_stop_step):5u;
 return rp&&run.hw18_sel==rp&&run.hw18_step==rpt&&
        run.focus_backend.registered&&!run.focus_backend.focus_pending_bind&&
        run.focus_backend.focus_bind_mode!=0u?1u:0u;
}
static int service_focus(uint32_t epoch,uint32_t cur_movie,uint32_t in_hs_burst){
 if(LOAD(&run.focus_fault))return 0;
 if(run.focus_retry){run.focus_retry--;return 1;}
 uint32_t eff_mv=run.focus_changing?run.focus_changing_is_movie:
  (cur_movie||(!LOAD(&run.focus_selected)&&!LOAD(&run.focus_request)&&LOAD(&run.rec_stop_selected)))?1u:0u;
 uint32_t *req_p=eff_mv?&run.rec_stop_request:&run.focus_request;
 uint32_t *sel_p=eff_mv?&run.rec_stop_selected:&run.focus_selected;
 uint32_t *stp_p=eff_mv?&run.rec_stop_step:&run.focus_step;
 uint32_t *st_p=eff_mv?&run.rec_stop_status:&run.focus_status;
 uint32_t request=LOAD(req_p);
 uint32_t want_sel=LOAD(sel_p);
 uint32_t want_step=LOAD(stp_p)?LOAD(stp_p):5u;
 uint32_t want_bind=eff_mv?2u:(in_hs_burst?0u:1u);
 /* Fast zero-DMM-copy rebind when same PCM is already installed in kind18
  * (e.g. entering/leaving Hi/Hi+ burst, or Still<->Movie sharing same R5S). */
 if(!run.focus_changing&&!request){
  if(want_sel&&run.hw18_sel==want_sel&&run.hw18_step==want_step&&
     run.focus_backend.registered&&!run.focus_backend.focus_pending_bind){
   if(run.focus_backend.focus_bind_mode!=want_bind){
    __atomic_store_n(&run.rec_stop_ready,0u,__ATOMIC_SEQ_CST);
    if(__atomic_load_n(&run.rec_inflight18,__ATOMIC_SEQ_CST))return 1;
    if(want_bind==0u){
     uint32_t p18=0,idle=0;
     if(!r5ss_native_focus_unbind18(&p18,&idle)){
      if(p18&1u)(void)r5ss_native_focus_stop18();
      run.focus_backend.focus_bind_mode=0u;run.focus_backend.focus_unbound=1u;
      run.hw18_is_movie=eff_mv;
      logit("BURST_FOCUS_NATIVE",0,0,0,0);
     }
     return 0;
    }
    int brc=r5ss_native_focus_bind18_mode(run.focus_backend.cp.physical,run.focus_backend.installed_bytes,want_bind==2u);
    if(brc>0)return 1;
    if(brc==0){
     run.focus_backend.focus_bind_mode=want_bind;run.focus_backend.focus_unbound=0u;
     run.hw18_is_movie=eff_mv;
     __atomic_store_n(&run.rec_stop_ready,rec_stop_matches_hw18(),__ATOMIC_SEQ_CST);
     logit(eff_mv?"RECSP_BIND_OK":"FOCUS_REBIND_OK",r5sound_name(want_sel),0,&want_bind,1);
    }
    return 0;
   }
   run.hw18_is_movie=eff_mv;
   __atomic_store_n(&run.rec_stop_ready,rec_stop_matches_hw18(),__ATOMIC_SEQ_CST);
   return 0;
  }
  if(!want_sel&&!run.hw18_sel&&!run.focus_backend.registered&&!run.focus_backend.cp_owned){
   run.hw18_is_movie=eff_mv;
   __atomic_store_n(&run.rec_stop_ready,0u,__ATOMIC_SEQ_CST);
   return 0;
  }
 }
 __atomic_store_n(&run.rec_stop_ready,0u,__ATOMIC_SEQ_CST);
 if(__atomic_load_n(&run.rec_inflight18,__ATOMIC_SEQ_CST))return 1;
 if(!run.focus_changing){
  if(request){
   run.focus_volume_request=!!(request&0x100u);
   run.focus_desired=run.focus_volume_request?want_sel:(request-1u);
   run.focus_target_step=run.focus_volume_request?(request&255u):want_step;
   run.focus_changing_is_movie=eff_mv;run.focus_changing_from_swap=0u;run.focus_restoring=0u;
  }else{
   run.focus_volume_request=0u;
   run.focus_desired=want_sel;
   run.focus_target_step=want_step;
   run.focus_changing_is_movie=eff_mv;run.focus_changing_from_swap=1u;run.focus_restoring=1u;
  }
  run.focus_changing=1;run.focus_attempts=run.focus_persisted=run.focus_busy_ticks=0;
  STORE(st_p,run.focus_desired?S_LOADING:S_OFF);
  logit(eff_mv?"RECSP_SELECT_BEGIN":"FOCUS_SELECT_BEGIN",run.focus_desired?r5sound_name(run.focus_desired):0,0,&run.focus_desired,1);
 }
 uint32_t active_mv=run.focus_changing_is_movie;
 uint32_t *asel_p=active_mv?&run.rec_stop_selected:&run.focus_selected;
 uint32_t *astp_p=active_mv?&run.rec_stop_step:&run.focus_step;
 unsigned cfg_slot=active_mv?CFG_RECSTOP:CFG_FOCUS;
 uint32_t install_bind=active_mv?2u:(in_hs_burst?0u:1u);
 if(run.focus_desired&&!LOAD(&run.focus_token)){
  if(!run.bridge_bound){if(r5ss_bridge_bind_epoch(epoch))return 1;run.bridge_bound=1;}
  uint32_t token=0;int rc=r5ss_native_first_owner18(&token);
  if(rc){focus_diagnostic("FOCUS_INITIAL_QUERY",rc);run.focus_attempts++;if(rc<0||run.focus_attempts>=30){end_focus_request(S_QUERY,0);return 0;}run.focus_retry=99;return 1;}
  if(r5ss_backend_first_authorize(&run.focus_backend,token)){focus_diagnostic("FOCUS_INITIAL_AUTH_FAILED",-1);end_focus_request(S_REGISTER,1);return 0;}
  STORE(&run.focus_token,token);
 }
 if(!run.focus_desired){
  int rc=0;
  if(!run.focus_persisted&&!run.focus_restoring){rc=save_config(0,0,cfg_slot);logit(active_mv?"RECSP_OFF_SAVE":"FOCUS_OFF_SAVE",0,rc,0,0);if(rc){end_focus_request(S_SAVE_ERROR,0);return 0;}run.focus_persisted=1;}
  if(!r5_session_current()){end_focus_request(S_OFF,0);return 0;}
  rc=LOAD(&run.focus_token)?r5ss_focus_unload(&run.focus_backend):0;
  if(rc>0){if(++run.focus_busy_ticks==50u)focus_diagnostic("FOCUS_UNLOAD_BUSY",rc);return 1;}
  if(rc<0){focus_diagnostic("FOCUS_UNLOAD_FAILED",rc);end_focus_request(S_REGISTER,1);return 0;}
  STORE(asel_p,0);run.hw18_sel=0;run.hw18_step=0;run.hw18_is_movie=active_mv;
  logit(active_mv?"RECSP_SELECT_OFF":"FOCUS_SELECT_OFF",0,0,0,0);end_focus_request(S_OFF,0);return 0;
 }
 if(!run.focus_audio){
  if(run.focus_generation==UINT32_MAX||load_audio_slot(run.focus_desired,run.focus_target_step,&run.focus_audio,&run.focus_encoded_bytes,active_mv?"RECSP_AUDIO_PREPARE":"FOCUS_AUDIO_PREPARE")){
   end_focus_request(S_REGISTER,0);return 0;
  }
  if(!run.focus_restoring){
   int saved=save_config(run.focus_desired,run.focus_volume_request?run.focus_target_step:0,cfg_slot);
   logit(run.focus_volume_request?(active_mv?"RECSP_VOL_SAVE":"FOCUS_VOLUME_SAVE"):(active_mv?"RECSP_SEL_SAVE":"FOCUS_SELECTION_SAVE"),0,saved,run.focus_volume_request?&run.focus_target_step:&run.focus_desired,1);
   if(saved){end_focus_request(S_SAVE_ERROR,0);return 0;}
  }
  if(!r5_session_current()){end_focus_request(S_READY,0);return 0;}
  run.focus_generation++;run.focus_volume=run.focus_target_step;
  int rc=r5ss_backend_stage(&run.focus_backend,run.focus_generation,run.focus_audio,run.focus_encoded_bytes,run.focus_encoded_bytes+R5SOUND_F0_GUARD,run.focus_volume);
  if(rc){focus_diagnostic("FOCUS_STAGE_FAILED",rc);end_focus_request(S_REGISTER,0);return 0;}
  if(!run.focus_restoring&&run.focus_volume_request)STORE(astp_p,run.focus_target_step);
 }
 int rc=r5ss_focus_install_mode(&run.focus_backend,run.focus_generation,install_bind);
 if(rc>0){if(++run.focus_busy_ticks==50u)focus_diagnostic("FOCUS_DRAIN_BUSY",rc);return 1;}
 if(rc<0){focus_diagnostic("FOCUS_REGISTER_FAILED",rc);end_focus_request(S_REGISTER,1);return 0;}
 logit(active_mv?"RECSP_REGISTER_OK":"FOCUS_REGISTER_OK",r5sound_name(run.focus_desired),0,&run.focus_backend.installed_bytes,1);
 run.free(run.focus_audio);run.focus_audio=0;run.focus_backend.encoded=0;
 STORE(asel_p,run.focus_desired);
 run.hw18_sel=run.focus_desired;run.hw18_step=run.focus_volume;run.hw18_is_movie=active_mv;
 __atomic_store_n(&run.rec_stop_ready,rec_stop_matches_hw18(),__ATOMIC_SEQ_CST);
 uint32_t applied[2]={run.focus_generation,run.focus_volume};logit(active_mv?"RECSP_BIND_OK":"FOCUS_BIND_OK",r5sound_name(run.focus_desired),0,applied,2);
 end_focus_request(S_ACTIVE,0);
 return 1;
}
int r5sound_service(void){
 if(!r5_session_current()||!LOAD(&run.published))return 0;
 uint32_t epoch=r5_session_epoch();
 if(run.epoch!=epoch){
  __atomic_store_n(&run.rec_start_ready,0u,__ATOMIC_SEQ_CST);
  __atomic_store_n(&run.rec_stop_ready,0u,__ATOMIC_SEQ_CST);
  if(r5ss_configure(&run.scheduler,0,0))return 1;
  run.epoch=epoch;run.bridge_bound=0;STORE(&run.resuming,1);run.shutter_resumed=0;run.focus_resumed=0;
  run.native_shutter_forced_mask=0u;
  STORE(&run.selected,0);STORE(&run.request,0);STORE(&run.queued_request,0);run.changing=run.restoring=run.retry=run.shutter_busy_ticks=run.changing_from_swap=0;
  STORE(&run.focus_selected,0);STORE(&run.focus_request,0);STORE(&run.focus_queued_request,0);run.focus_changing=run.focus_restoring=run.focus_retry=run.focus_busy_ticks=run.focus_changing_from_swap=0;
  STORE(&run.rec_start_selected,0);STORE(&run.rec_start_request,0);STORE(&run.rec_start_queued_request,0);
  STORE(&run.rec_stop_selected,0);STORE(&run.rec_stop_request,0);STORE(&run.rec_stop_queued_request,0);
  run.hw17_sel=run.hw17_step=run.hw18_sel=run.hw18_step=0u;
  __atomic_add_fetch(&run.revision,1,__ATOMIC_RELEASE);
  if(r5ss_bridge_bind_epoch(epoch)){STORE(&run.resuming,0);end_request(S_QUERY,1);end_focus_request(S_QUERY,1);return 0;}
  run.bridge_bound=1;
 }
 if(LOAD(&run.resuming)){
  if(!run.shutter_resumed){
   int rc=r5ss_backend_resume(&run.backend);
   if(rc>0)return 1;
   if(rc<0){diagnostic("RESUME_RESOURCE_FAILED",rc);end_request(S_REGISTER,1);}
   else{
    rc=r5ss_reset_retired(&run.scheduler);if(rc>0)return 1;
    if(rc<0)end_request(S_REGISTER,1);
    else STORE(&run.fault,0);
   }
   if(run.audio){run.free(run.audio);run.audio=0;run.backend.encoded=0;}
   run.shutter_resumed=1;
  }
  if(!run.focus_resumed){
   int rc=r5ss_focus_resume(&run.focus_backend);
   if(rc>0)return 1;
   if(rc<0){focus_diagnostic("FOCUS_RESUME_FAILED",rc);end_focus_request(S_REGISTER,1);}
   else STORE(&run.focus_fault,0);
   if(run.focus_audio){run.free(run.focus_audio);run.focus_audio=0;run.focus_backend.encoded=0;}
   run.focus_resumed=1;
  }
  if(resume_config()){STORE(&run.resuming,0);end_request(S_BOOT_ERROR,0);end_focus_request(S_BOOT_ERROR,0);return 0;}
  STORE(&run.resuming,0);logit("RESUME_RELOAD",0,0,&epoch,1);
 }
 uint32_t dseq=LOAD(&run.rec_diag_seq);
 if(dseq!=run.rec_diag_logged){
  run.rec_diag_logged=dseq;
  uint32_t dv[3]={LOAD(&run.rec_diag_kind),LOAD(&run.rec_diag_st),LOAD(&run.rec_diag_pst)};
  logit(dv[0]==R5SS_NATIVE_KIND?"RECST_PLAY":"RECSP_PLAY",0,(int)dv[1],dv,3);
 }
 uint32_t cur_movie=current_is_movie();
 uint32_t drv=cur_movie?0u:r5_native_drive_mode_get();
 uint32_t cspd=(!cur_movie&&drv==1u)?current_cont_speed():3u;
 /* On A7R V: drv==1 is Continuous Shooting; *0x28b30e8 is 0=Hi+, 1=Hi, 2=Mid, 3=Lo. */
 uint32_t in_hs_burst=(!cur_movie&&drv==1u&&cspd<=1u)?1u:0u;
 STORE(&run.hs_burst_suppress,(cur_movie||in_hs_burst)?1u:0u);
 sync_native_burst_shutter(cur_movie,drv,cspd,in_hs_burst);
 /* Drain any UI request targeting the inactive shooting mode (persist only). */
 if(cur_movie){
  drain_inactive_request(&run.request,&run.queued_request,&run.selected,&run.step,&run.status,CFG_SHUTTER);
  drain_inactive_request(&run.focus_request,&run.focus_queued_request,&run.focus_selected,&run.focus_step,&run.focus_status,CFG_FOCUS);
 }else{
  drain_inactive_request(&run.rec_start_request,&run.rec_start_queued_request,&run.rec_start_selected,&run.rec_start_step,&run.rec_start_status,CFG_RECSTART);
  drain_inactive_request(&run.rec_stop_request,&run.rec_stop_queued_request,&run.rec_stop_selected,&run.rec_stop_step,&run.rec_stop_status,CFG_RECSTOP);
 }
 int busy_cadence=0;
 if(!LOAD(&run.fault)){
  if(run.retry){run.retry--;busy_cadence=1;}
  else{
   uint32_t eff17_mv=run.changing?run.changing_is_movie:
    (cur_movie||(!LOAD(&run.selected)&&!LOAD(&run.request)&&LOAD(&run.rec_start_selected)))?1u:0u;
   uint32_t *req_p=eff17_mv?&run.rec_start_request:&run.request;
   uint32_t *sel_p=eff17_mv?&run.rec_start_selected:&run.selected;
   uint32_t *stp_p=eff17_mv?&run.rec_start_step:&run.step;
   uint32_t *st_p=eff17_mv?&run.rec_start_status:&run.status;
   uint32_t request=LOAD(req_p);
   uint32_t want_sel=LOAD(sel_p);
   uint32_t want_step=LOAD(stp_p)?LOAD(stp_p):5u;
   uint32_t want17_bind=eff17_mv?2u:(in_hs_burst?0u:1u);
   /* Fast zero-DMM-copy rebind when same PCM is already installed in kind17
    * (e.g. entering/leaving Hi/Hi+ burst, or Still<->Movie sharing same R5S). */
   if(!run.changing&&!request&&want_sel&&run.hw17_sel==want_sel&&run.hw17_step==want_step&&
      run.backend.registered&&!run.backend.shutter_pending_bind&&
      run.backend.shutter_bind_mode!=want17_bind){
    busy_cadence=1;
    __atomic_store_n(&run.rec_start_ready,0u,__ATOMIC_SEQ_CST);
    if(__atomic_load_n(&run.rec_inflight17,__ATOMIC_SEQ_CST))goto do_focus;
    if(r5ss_configure(&run.scheduler,0,0))goto do_focus;
    if(r5ss_bridge_active()){
     r5ss_ops ops=r5ss_backend_ops(&run.backend);
     int rc=r5ss_tick(&run.scheduler,&ops);
     if(rc<0){diagnostic("PLAY_FAILED",rc);run.changing_is_movie=0u;end_request(S_PLAY_ERROR,1);}
     goto do_focus;
    }
    if(want17_bind==0u){
     if(!r5ss_native_gain_unbind17()){
      run.backend.shutter_bind_mode=0u;run.hw17_is_movie=eff17_mv;
      logit("BURST_SHUTTER_UNBIND",0,0,0,0);
     }
     goto do_focus;
    }
    int brc=r5ss_native_gain_bind17_mode(run.backend.cp.physical,run.backend.installed_bytes,want17_bind==2u);
    if(brc==0){
     run.backend.shutter_bind_mode=want17_bind;run.hw17_is_movie=eff17_mv;
     run.backend.rec_mode_used=(want17_bind==2u)?1u:0u;
     __atomic_store_n(&run.rec_start_ready,rec_start_matches_hw17(),__ATOMIC_SEQ_CST);
     logit(eff17_mv?"RECST_REBIND_OK":"SHUTTER_REBIND_OK",r5sound_name(want_sel),0,&want17_bind,1);
    }
    goto do_focus;
   }
   int need_hw_sync=!run.changing&&!request&&(
    (want_sel&&(run.hw17_sel!=want_sel||run.hw17_step!=want_step||!run.backend.registered||run.backend.shutter_pending_bind))||
    (!want_sel&&(run.hw17_sel||run.backend.registered||run.backend.cp_owned)));
   r5ss_native_policy policy={0};
   if(!eff17_mv&&(request||want_sel)&&r5ss_native_gate(&policy)){
    logit("POLICY_FAILED",0,-1,0,0);run.changing_is_movie=0u;end_request(S_POLICY,LOAD(&run.token)!=0);
   }else if(run.changing||request||need_hw_sync){
    busy_cadence=1;
    __atomic_store_n(&run.rec_start_ready,0u,__ATOMIC_SEQ_CST);
    if(__atomic_load_n(&run.rec_inflight17,__ATOMIC_SEQ_CST))goto do_focus;
    if(!run.changing){
     if(r5ss_configure(&run.scheduler,0,0))return 1;
     if(request){
      run.volume_request=!!(request&0x100u);
      run.desired=run.volume_request?want_sel:(request-1u);
      run.target_step=run.volume_request?(request&255u):want_step;
      run.changing_is_movie=eff17_mv;run.changing_from_swap=0u;run.restoring=0u;
     }else{
      run.volume_request=0u;run.desired=want_sel;run.target_step=want_step;
      run.changing_is_movie=eff17_mv;run.changing_from_swap=1u;run.restoring=1u;
     }
     run.changing=1;run.attempts=run.persisted=run.shutter_busy_ticks=0;
     STORE(st_p,run.desired?S_LOADING:S_OFF);
     logit(eff17_mv?"RECST_SELECT_BEGIN":"SELECT_BEGIN",run.desired?r5sound_name(run.desired):0,0,&run.desired,1);
    }
    uint32_t active_mv=run.changing_is_movie;
    uint32_t *asel_p=active_mv?&run.rec_start_selected:&run.selected;
    uint32_t *astp_p=active_mv?&run.rec_start_step:&run.step;
    unsigned cfg_slot=active_mv?CFG_RECSTART:CFG_SHUTTER;
    uint32_t install_bind=active_mv?2u:(in_hs_burst?0u:1u);
    if(run.desired&&!LOAD(&run.token)){
     if(!run.bridge_bound){if(r5ss_bridge_bind_epoch(epoch))return 1;run.bridge_bound=1;}
     uint32_t token=0;int rc=r5ss_native_first_owner17(&token);
     if(rc){diagnostic("INITIAL_QUERY",rc);run.attempts++;if(rc<0||run.attempts>=30){end_request(S_QUERY,0);goto do_focus;}run.retry=99;goto do_focus;}
     if(r5ss_backend_first_authorize(&run.backend,token)){diagnostic("INITIAL_AUTHORIZE_FAILED",-1);end_request(S_REGISTER,1);goto do_focus;}
     STORE(&run.token,token);
    }
    if(!run.backend.shutter_pending_bind&&(run.backend.registered||r5ss_bridge_active())){
     r5ss_ops ops=r5ss_backend_ops(&run.backend);int rc=r5ss_tick(&run.scheduler,&ops);
     if(rc<0){diagnostic("RETIRE_FAILED",rc);end_request(S_REGISTER,1);goto do_focus;}
     if(rc||r5ss_bridge_active())goto do_focus;
    }
    if(!run.desired){
     int rc=0;
     if(!run.persisted&&!run.restoring){rc=save_config(0,0,cfg_slot);logit(active_mv?"RECST_OFF_SAVE":"SELECT_OFF_SAVE",0,rc,0,0);if(rc){end_request(S_SAVE_ERROR,0);goto do_focus;}run.persisted=1;}
     if(!r5_session_current()){end_request(S_OFF,0);goto do_focus;}
     rc=LOAD(&run.token)?r5ss_backend_unload(&run.backend):0;if(rc>0)goto do_focus;if(rc<0){diagnostic("UNLOAD_FAILED",rc);end_request(S_REGISTER,1);goto do_focus;}
     STORE(asel_p,0);run.hw17_sel=0;run.hw17_step=0;run.hw17_is_movie=active_mv;
     logit(active_mv?"RECST_SELECT_OFF":"SELECT_OFF",0,0,0,0);end_request(S_OFF,0);goto do_focus;
    }
    if(!run.audio){
     if(run.generation==UINT32_MAX||load_audio_slot(run.desired,run.target_step,&run.audio,&run.encoded_bytes,active_mv?"RECST_AUDIO_PREPARE":"AUDIO_PREPARE")){
      end_request(S_REGISTER,0);goto do_focus;
     }
     if(!run.restoring){
      int saved=save_config(run.desired,run.volume_request?run.target_step:0,cfg_slot);
      logit(run.volume_request?(active_mv?"RECST_VOL_SAVE":"VOLUME_SAVE"):(active_mv?"RECST_SEL_SAVE":"SELECTION_SAVE"),0,saved,run.volume_request?&run.target_step:&run.desired,1);
      if(saved){end_request(S_SAVE_ERROR,0);goto do_focus;}
     }
     if(!r5_session_current()){end_request(S_READY,0);goto do_focus;}
     run.generation++;run.volume=run.target_step;
     int rc=r5ss_backend_stage(&run.backend,run.generation,run.audio,run.encoded_bytes,run.encoded_bytes+R5SOUND_F0_GUARD,run.volume);
     if(rc){diagnostic("STAGE_FAILED",rc);end_request(S_REGISTER,0);goto do_focus;}
     if(!run.restoring&&run.volume_request)STORE(astp_p,run.target_step);
    }
    int rc=r5ss_backend_install_mode(&run.backend,run.generation,install_bind);
    if(rc>0){if(++run.shutter_busy_ticks==50u)diagnostic("SHUTTER_INSTALL_BUSY",rc);goto do_focus;}
    if(rc<0){diagnostic("REGISTER_FAILED",rc);end_request(S_REGISTER,1);goto do_focus;}
    logit(active_mv?"RECST_REGISTER_OK":"REGISTER_OK",r5sound_name(run.desired),0,&run.backend.installed_bytes,1);
    run.free(run.audio);run.audio=0;run.backend.encoded=0;
    run.last_start=run.scheduler.starts;run.last_stop=run.scheduler.stops;run.logged_play=run.logged_stop=run.logged_done=run.logged_gate=0;
    STORE(asel_p,run.desired);
    run.hw17_sel=run.desired;run.hw17_step=run.volume;run.hw17_is_movie=active_mv;
    run.backend.rec_mode_used=active_mv?1u:0u;
    __atomic_store_n(&run.rec_start_ready,rec_start_matches_hw17(),__ATOMIC_SEQ_CST);
    uint32_t applied[2]={run.generation,run.volume};logit(active_mv?"RECST_BIND_OK":"GAIN_BIND_OK",r5sound_name(run.desired),0,applied,2);
    end_request(S_ACTIVE,0);
   }else if(eff17_mv){
    run.hw17_is_movie=1u;
    (void)r5ss_configure(&run.scheduler,0,0);
    run.backend.rec_mode_used=(want_sel&&run.backend.registered)?1u:0u;
    __atomic_store_n(&run.rec_start_ready,rec_start_matches_hw17(),__ATOMIC_SEQ_CST);
   }else if(want_sel){
    run.hw17_is_movie=0u;
    __atomic_store_n(&run.rec_start_ready,rec_start_matches_hw17(),__ATOMIC_SEQ_CST);
    if(in_hs_burst){
     /* Drop any queued custom exposure immediately so native fast burst sound plays cleanly. */
     STORE(&run.scheduler.consumed,LOAD(&run.scheduler.serial));
     (void)r5ss_configure(&run.scheduler,0,0);
     if(r5ss_bridge_active()){
      busy_cadence=1;
      r5ss_ops ops=r5ss_backend_ops(&run.backend);
      int rc=r5ss_tick(&run.scheduler,&ops);
      if(rc<0){diagnostic("PLAY_FAILED",rc);run.changing_is_movie=0u;end_request(S_PLAY_ERROR,1);}
     }
    }else{
     if(!r5_session_has_futex())busy_cadence=1;
     if(!run.logged_gate&&LOAD(&run.seen_exposures)){uint32_t gate[3]={policy.silent_raw,run.volume,policy.audible};logit("SHUTTER_POLICY",r5sound_name(want_sel),0,gate,3);run.logged_gate=1;}
     if(!r5ss_configure(&run.scheduler,run.backend.installed_generation,policy.audible)){
      if(LOAD(&run.scheduler.serial)!=LOAD(&run.scheduler.consumed)||r5ss_bridge_active()){
       busy_cadence=1;
       unsigned active=r5ss_bridge_active();r5ss_ops ops=r5ss_backend_ops(&run.backend);int rc=r5ss_tick(&run.scheduler,&ops);
       if(active&&!r5ss_bridge_active()&&!run.logged_done){logit("PLAY_COMPLETE",r5sound_name(want_sel),0,0,0);run.logged_done=1;}
       if(rc<0){diagnostic("PLAY_FAILED",rc);run.changing_is_movie=0u;end_request(S_PLAY_ERROR,1);}
       else{
        if(rc>0&&!active&&!r5ss_bridge_active()){if(++run.shutter_busy_ticks==50u)diagnostic("SHUTTER_PLAY_BUSY",rc);}
        else run.shutter_busy_ticks=0;
        if(!run.logged_play&&run.scheduler.starts!=run.last_start){logit("PLAY_QUEUED",r5sound_name(want_sel),0,&run.scheduler.starts,1);run.logged_play=1;}
        if(!run.logged_stop&&run.scheduler.stops!=run.last_stop){logit("STOP_ACCEPTED",r5sound_name(want_sel),0,&run.scheduler.stops,1);run.logged_stop=1;}
       }
      }else run.shutter_busy_ticks=0;
     }else busy_cadence=1;
    }
   }
  }
 }
do_focus:
 if(service_focus(epoch,cur_movie,in_hs_burst))busy_cadence=1;
 return busy_cadence;
}
