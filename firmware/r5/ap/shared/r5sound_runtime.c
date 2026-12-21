/* One filesystem worker, shared with the 4.36 filter service. Event callbacks
 * only publish atomic metadata. Import never calls any audio/CP interface.
 * Supports two independent sound slots sharing the 60-slot R5S catalog:
 *   - Shutter (kind17, priority 6, AP-triggered on exposure)
 *   - Focus   (kind18, priority 3, CP-redirected on PIN kind4) */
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
#define LOAD(p) __atomic_load_n((p),__ATOMIC_ACQUIRE)
#define STORE(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
static struct {
 r5sound_catalog catalog;
 uint32_t published,selected,request,status,initial[2],completed[2],media[2];
 uint32_t epoch,token,desired,changing,attempts,retry,generation,fault,volume,last_start,last_stop,logged_play,logged_stop,step,target_step,revision,volume_request,logged_done,seen_exposures,logged_gate,persisted,resuming,restoring,shutter_busy_ticks,bridge_bound,queued_request;
 uint32_t shutter_resumed,focus_resumed;
 uint32_t focus_selected,focus_request,focus_queued_request,focus_status,focus_token,focus_desired,focus_changing,focus_attempts,focus_retry,focus_generation,focus_fault,focus_volume,focus_step,focus_target_step,focus_volume_request,focus_persisted,focus_restoring,focus_busy_ticks;
 void *(*alloc)(size_t);void (*free)(void *);
 uint8_t *audio;uint32_t encoded_bytes;
 uint8_t *focus_audio;uint32_t focus_encoded_bytes;
 r5ss_scheduler scheduler;r5ss_native_backend backend;
 r5ss_native_backend focus_backend;
} run;
enum {S_READY,S_SCAN,S_SCAN_ERROR,S_REQUEST,S_LOADING,S_ACTIVE,S_OFF,S_QUERY,S_REGISTER,S_SAVE_ERROR,S_BOOT_ERROR,S_POLICY,S_PLAY_ERROR};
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
unsigned r5sound_volume_get(void){unsigned s=LOAD(&run.step);return s?s:5;}
unsigned r5sound_revision(void){return LOAD(&run.revision);}
int r5sound_volume_blocked(void){return !LOAD(&run.published)||!LOAD(&run.selected)||LOAD(&run.request)||LOAD(&run.resuming)||LOAD(&run.fault);}
int r5sound_volume_enqueue(unsigned step){
 if(step<1||step>10||r5sound_volume_blocked())return -1;
 uint32_t z=0;if(!__atomic_compare_exchange_n(&run.request,&z,0x100u|step,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
 return 0;
}
unsigned r5sound_count(void){return LOAD(&run.published)?run.catalog.count:0;}
const char*r5sound_name(unsigned i){return i&&i<=r5sound_count()?run.catalog.entries[i-1].name:0;}
unsigned r5sound_selected(void){return LOAD(&run.selected);}
const char*r5sound_status(void){return status_text(LOAD(&run.request),LOAD(&run.status));}
static int enqueue_slot(uint32_t *req,uint32_t *queued,uint32_t val){
 uint32_t z=0;
 if(__atomic_compare_exchange_n(req,&z,val,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 0;
 STORE(queued,val);
 z=0;
 if(__atomic_compare_exchange_n(req,&z,val,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
  uint32_t expect=val;
  (void)__atomic_compare_exchange_n(queued,&expect,0,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
 }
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
 return 0;
}
unsigned r5focus_selected(void){return LOAD(&run.focus_selected);}
const char*r5focus_status(void){return status_text(LOAD(&run.focus_request),LOAD(&run.focus_status));}
int r5focus_request(unsigned i){
 if(LOAD(&run.resuming))return 1;
 if(!LOAD(&run.published)||i>run.catalog.count||LOAD(&run.focus_fault))return -1;
 return enqueue_slot(&run.focus_request,&run.focus_queued_request,i+1);
}
void r5sound_initial(uint32_t a,uint32_t b){STORE(&run.initial[0],a);STORE(&run.initial[1],b);}
void r5sound_completed(uint32_t slot){if(slot<2)STORE(&run.completed[slot],1);}
void r5sound_media(uint32_t slot,uint32_t status,uint32_t drive){if(slot<2)STORE(&run.media[slot],!status&&drive>='A'&&drive<='Z'?0x100u|drive:0);}
void r5sound_power(const uint32_t*m){if(m&&(m[0]==0x920143u||m[0]==0x92015au))r5ss_bridge_power();}
void r5sound_inbound(const uint8_t*p,uint32_t source){
 if(!LOAD(&run.token)||LOAD(&run.fault)||!r5_session_current())return;
 r5ss_exposure e;if(r5ss_parse_exposure(p,r5_osal_msg_size(p),source,&e)){__atomic_add_fetch(&run.seen_exposures,1,__ATOMIC_RELEASE);(void)r5ss_expose(&run.scheduler,e);}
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
 if(!run.alloc||!run.free){STORE(&run.status,S_BOOT_ERROR);STORE(&run.focus_status,S_BOOT_ERROR);return;}
 if(LOAD(&run.published))return;
 uint8_t scratch[R5SOUND_INDEX_BYTES];r5sound_catalog*c=0;
 struct r5_lut_directory d;r5sound_storage s;int rc=-1;unsigned selected=0,fselected=0;
 if(directory(&d,&s))goto done;
 logit("BUILD_R5S447_FOCUS",0,0,0,0);
 rc=r5sound_catalog_load(&s,&run.catalog,scratch,sizeof scratch);
 if(rc<0){logit("CATALOG_LOAD_FAILED",0,rc,0,0);memset(&run.catalog,0,sizeof run.catalog);}
 if(r5_session_cold_start()){
  STORE(&run.status,S_SCAN);STORE(&run.focus_status,S_SCAN);int failed=0,scanned=0;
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
  STORE(&run.status,st);STORE(&run.focus_status,st);
  logit(failed?"IMPORT_KEEP_PREVIOUS":"IMPORT_COMPLETE",0,failed,&run.catalog.count,1);
 }
 if(!r5_session_current()){(void)r5_lut_directory_release(&d);rc=-1;goto done;}
 unsigned step=5,fstep=5;
 int vol=r5sound_volume_load(&s,&step);STORE(&run.step,step);logit("VOLUME_LOAD",0,vol,&step,1);
 int sel=r5sound_selection_load(&s,&run.catalog,&selected);if(sel)logit("SELECTION_LOAD_FAILED",0,sel,0,0);
 int fvol=r5focus_volume_load(&s,&fstep);STORE(&run.focus_step,fstep);logit("FOCUS_VOLUME_LOAD",0,fvol,&fstep,1);
 int fsel=r5focus_selection_load(&s,&run.catalog,&fselected);if(fsel)logit("FOCUS_SEL_LOAD_FAILED",0,fsel,0,0);
 if(r5_lut_directory_release(&d)){rc=-1;goto done;}
 run.epoch=r5_session_epoch();
 STORE(&run.published,1);r5sound_menu_catalog_changed();rc=0;
 if(selected)(void)r5sound_request(selected);
 if(fselected)(void)r5focus_request(fselected);
done:
 if(c)run.free(c);
 if(rc<0){STORE(&run.status,S_BOOT_ERROR);STORE(&run.focus_status,S_BOOT_ERROR);}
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
 STORE(&run.status,status);run.changing=run.restoring=run.shutter_busy_ticks=0;
 if(fault||status==S_POLICY||status==S_PLAY_ERROR){STORE(&run.selected,0);(void)r5ss_configure(&run.scheduler,0,0);}
 if(fault)STORE(&run.fault,1);
 if(!fault&&run.selected&&run.backend.registered){
  r5ss_native_policy policy;
  if(run.backend.volume_step==r5sound_volume_get()&&!r5ss_native_gate(&policy))
   (void)r5ss_configure(&run.scheduler,run.backend.installed_generation,policy.audible);
  else {STORE(&run.selected,0);(void)r5ss_configure(&run.scheduler,0,0);}
 }
 if(run.audio&&!run.backend.mapped&&!run.backend.ap_owned){run.free(run.audio);run.audio=0;run.backend.encoded=0;}
 uint32_t next=0;
 if(!fault&&status!=S_SAVE_ERROR&&status!=S_POLICY&&status!=S_PLAY_ERROR&&!LOAD(&run.resuming)){
  next=__atomic_exchange_n(&run.queued_request,0,__ATOMIC_ACQ_REL);
  if(next&&(next&0x100u)&&!LOAD(&run.selected))next=0;
 }else STORE(&run.queued_request,0);
 STORE(&run.request,next);
 __atomic_add_fetch(&run.revision,1,__ATOMIC_RELEASE);
}
static void end_focus_request(unsigned status,int fault){
 STORE(&run.focus_status,status);run.focus_changing=run.focus_restoring=run.focus_busy_ticks=0;
 if(fault){STORE(&run.focus_selected,0);STORE(&run.focus_fault,1);}
 if(run.focus_audio&&!run.focus_backend.mapped&&!run.focus_backend.ap_owned){
  run.free(run.focus_audio);run.focus_audio=0;run.focus_backend.encoded=0;
 }
 uint32_t next=0;
 if(!fault&&status!=S_SAVE_ERROR&&!LOAD(&run.resuming)){
  next=__atomic_exchange_n(&run.focus_queued_request,0,__ATOMIC_ACQ_REL);
  if(next&&(next&0x100u)&&!LOAD(&run.focus_selected))next=0;
 }else STORE(&run.focus_queued_request,0);
 STORE(&run.focus_request,next);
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
static int save_config(unsigned index,unsigned step,int is_focus){
 struct r5_lut_directory d;r5sound_storage s;int rc=directory(&d,&s);
 if(!rc){
  if(is_focus)rc=step?r5focus_volume_save(&s,step):r5focus_selection_save(&s,&run.catalog,index);
  else rc=step?r5sound_volume_save(&s,step):r5sound_selection_save(&s,&run.catalog,index);
  if(r5_lut_directory_release(&d))rc=-1;
 }
 return rc;
}
static int resume_config(void){
 struct r5_lut_directory d;r5sound_storage s;unsigned step=5,selected=0,fstep=5,fselected=0;
 if(directory(&d,&s))return -1;
 int vol=r5sound_volume_load(&s,&step);
 int sel=r5sound_selection_load(&s,&run.catalog,&selected);
 int fvol=r5focus_volume_load(&s,&fstep);
 int fsel=r5focus_selection_load(&s,&run.catalog,&fselected);
 int close=r5_lut_directory_release(&d);
 if(vol<0||sel<0||fvol<0||fsel<0||close||!r5_session_current())return -1;
 STORE(&run.step,step);STORE(&run.focus_step,fstep);
 if(!LOAD(&run.fault)){run.restoring=1;STORE(&run.request,selected+1);}
 if(!LOAD(&run.focus_fault)){run.focus_restoring=1;STORE(&run.focus_request,fselected+1);}
 return 0;
}
static int service_focus(uint32_t epoch){
 if(LOAD(&run.focus_fault))return 0;
 if(run.focus_retry){run.focus_retry--;return 1;}
 uint32_t request=LOAD(&run.focus_request);
 if(!request)return 0;
 if(!run.focus_changing){
  run.focus_volume_request=!!(request&0x100u);
  run.focus_desired=run.focus_volume_request?LOAD(&run.focus_selected):request-1;
  run.focus_target_step=run.focus_volume_request?(request&255u):r5focus_volume_get();
  run.focus_changing=1;run.focus_attempts=run.focus_persisted=run.focus_busy_ticks=0;STORE(&run.focus_status,S_LOADING);
  logit("FOCUS_SELECT_BEGIN",run.focus_desired?r5sound_name(run.focus_desired):0,0,&run.focus_desired,1);
 }
 if(run.focus_desired&&!LOAD(&run.focus_token)){
  if(!run.bridge_bound){if(r5ss_bridge_bind_epoch(epoch))return 1;run.bridge_bound=1;}
  uint32_t token=0;int rc=r5ss_native_first_owner18(&token);
  if(rc){focus_diagnostic("FOCUS_INITIAL_QUERY",rc);run.focus_attempts++;if(rc<0||run.focus_attempts>=30){end_focus_request(S_QUERY,0);return 0;}run.focus_retry=99;return 1;}
  if(r5ss_backend_first_authorize(&run.focus_backend,token)){focus_diagnostic("FOCUS_INITIAL_AUTH_FAILED",-1);end_focus_request(S_REGISTER,1);return 0;}
  STORE(&run.focus_token,token);
 }
 if(!run.focus_desired){
  int rc=0;
  if(!run.focus_persisted&&!run.focus_restoring){rc=save_config(0,0,1);logit("FOCUS_OFF_SAVE",0,rc,0,0);if(rc){end_focus_request(S_SAVE_ERROR,0);return 0;}run.focus_persisted=1;}
  if(!r5_session_current()){end_focus_request(S_OFF,0);return 0;}
  rc=LOAD(&run.focus_token)?r5ss_focus_unload(&run.focus_backend):0;
  if(rc>0){if(++run.focus_busy_ticks==50u)focus_diagnostic("FOCUS_UNLOAD_BUSY",rc);return 1;}
  if(rc<0){focus_diagnostic("FOCUS_UNLOAD_FAILED",rc);end_focus_request(S_REGISTER,1);return 0;}
  STORE(&run.focus_selected,0);logit("FOCUS_SELECT_OFF",0,0,0,0);end_focus_request(S_OFF,0);return 0;
 }
 if(!run.focus_audio){
  if(run.focus_generation==UINT32_MAX||load_audio_slot(run.focus_desired,run.focus_target_step,&run.focus_audio,&run.focus_encoded_bytes,"FOCUS_AUDIO_PREPARE")){
   end_focus_request(S_REGISTER,0);return 0;
  }
  if(!run.focus_restoring){
   int saved=save_config(run.focus_desired,run.focus_volume_request?run.focus_target_step:0,1);
   logit(run.focus_volume_request?"FOCUS_VOLUME_SAVE":"FOCUS_SELECTION_SAVE",0,saved,run.focus_volume_request?&run.focus_target_step:&run.focus_desired,1);
   if(saved){end_focus_request(S_SAVE_ERROR,0);return 0;}
   if(run.focus_volume_request)STORE(&run.focus_step,run.focus_target_step);
  }
  if(!r5_session_current()){end_focus_request(S_READY,0);return 0;}
  run.focus_generation++;run.focus_volume=run.focus_target_step;
  int rc=r5ss_backend_stage(&run.focus_backend,run.focus_generation,run.focus_audio,run.focus_encoded_bytes,run.focus_encoded_bytes+R5SOUND_F0_GUARD,run.focus_volume);
  if(rc){focus_diagnostic("FOCUS_STAGE_FAILED",rc);end_focus_request(S_REGISTER,0);return 0;}
 }
 int rc=r5ss_focus_install(&run.focus_backend,run.focus_generation);
 if(rc>0){if(++run.focus_busy_ticks==50u)focus_diagnostic("FOCUS_DRAIN_BUSY",rc);return 1;}
 if(rc<0){focus_diagnostic("FOCUS_REGISTER_FAILED",rc);end_focus_request(S_REGISTER,1);return 0;}
 logit("FOCUS_REGISTER_OK",r5sound_name(run.focus_desired),0,&run.focus_backend.installed_bytes,1);
 run.free(run.focus_audio);run.focus_audio=0;run.focus_backend.encoded=0;
 STORE(&run.focus_selected,run.focus_desired);
 uint32_t applied[2]={run.focus_generation,run.focus_volume};logit("FOCUS_BIND_OK",r5sound_name(run.focus_desired),0,applied,2);
 end_focus_request(S_ACTIVE,0);
 return 1;
}
int r5sound_service(void){
 if(!r5_session_current()||!LOAD(&run.published))return 0;
 uint32_t epoch=r5_session_epoch();
 if(run.epoch!=epoch){
  if(r5ss_configure(&run.scheduler,0,0))return 1;
  run.epoch=epoch;run.bridge_bound=0;STORE(&run.resuming,1);run.shutter_resumed=0;run.focus_resumed=0;
  STORE(&run.selected,0);STORE(&run.request,0);STORE(&run.queued_request,0);run.changing=run.restoring=run.retry=run.shutter_busy_ticks=0;
  STORE(&run.focus_selected,0);STORE(&run.focus_request,0);STORE(&run.focus_queued_request,0);run.focus_changing=run.focus_restoring=run.focus_retry=run.focus_busy_ticks=0;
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
 int busy_cadence=0;
 if(!LOAD(&run.fault)){
  if(run.retry){run.retry--;busy_cadence=1;}
  else{
   uint32_t request=LOAD(&run.request);
   r5ss_native_policy policy;
   if((request||run.selected)&&r5ss_native_gate(&policy)){logit("POLICY_FAILED",0,-1,0,0);end_request(S_POLICY,LOAD(&run.token)!=0);}
   else if(request){
    busy_cadence=1;
    if(!run.changing){
     if(r5ss_configure(&run.scheduler,0,0))return 1;
     run.volume_request=!!(request&0x100u);run.desired=run.volume_request?LOAD(&run.selected):request-1;run.target_step=run.volume_request?(request&255u):r5sound_volume_get();run.changing=1;run.attempts=run.persisted=run.shutter_busy_ticks=0;STORE(&run.status,S_LOADING);
     logit("SELECT_BEGIN",run.desired?r5sound_name(run.desired):0,0,&run.desired,1);
    }
    if(run.desired&&!LOAD(&run.token)){
     if(!run.bridge_bound){if(r5ss_bridge_bind_epoch(epoch))return 1;run.bridge_bound=1;}
     uint32_t token=0;int rc=r5ss_native_first_owner17(&token);
     if(rc){diagnostic("INITIAL_QUERY",rc);run.attempts++;if(rc<0||run.attempts>=30){end_request(S_QUERY,0);return 1;}run.retry=99;return 1;}
     if(r5ss_backend_first_authorize(&run.backend,token)){diagnostic("INITIAL_AUTHORIZE_FAILED",-1);end_request(S_REGISTER,1);return 1;}STORE(&run.token,token);
    }
    if(!run.backend.shutter_pending_bind&&(run.backend.registered||r5ss_bridge_active())){
     r5ss_ops ops=r5ss_backend_ops(&run.backend);int rc=r5ss_tick(&run.scheduler,&ops);
     if(rc<0){diagnostic("RETIRE_FAILED",rc);end_request(S_REGISTER,1);return 1;}
     if(rc||r5ss_bridge_active())return 1;
    }
    if(!run.desired){
     int rc=0;
     if(!run.persisted&&!run.restoring){rc=save_config(0,0,0);logit("SELECT_OFF_SAVE",0,rc,0,0);if(rc){end_request(S_SAVE_ERROR,0);return 1;}run.persisted=1;}
     if(!r5_session_current()){end_request(S_OFF,0);return 1;}
     rc=LOAD(&run.token)?r5ss_backend_unload(&run.backend):0;if(rc>0)return 1;if(rc<0){diagnostic("UNLOAD_FAILED",rc);end_request(S_REGISTER,1);return 1;}
     STORE(&run.selected,0);logit("SELECT_OFF",0,0,0,0);end_request(S_OFF,0);return 1;
    }
    if(!run.audio){
     if(run.generation==UINT32_MAX||load_audio_slot(run.desired,run.target_step,&run.audio,&run.encoded_bytes,"AUDIO_PREPARE")){
      end_request(S_REGISTER,0);return 1;
     }
     if(!run.restoring){
      int saved=save_config(run.desired,run.volume_request?run.target_step:0,0);
      logit(run.volume_request?"VOLUME_SAVE":"SELECTION_SAVE",0,saved,run.volume_request?&run.target_step:&run.desired,1);
      if(saved){end_request(S_SAVE_ERROR,0);return 1;}
      if(run.volume_request)STORE(&run.step,run.target_step);
     }
     if(!r5_session_current()){end_request(S_READY,0);return 1;}
     run.generation++;run.volume=run.target_step;
     int rc=r5ss_backend_stage(&run.backend,run.generation,run.audio,run.encoded_bytes,run.encoded_bytes+R5SOUND_F0_GUARD,run.volume);
     if(rc){diagnostic("STAGE_FAILED",rc);end_request(S_REGISTER,0);return 1;}
    }
    int rc=r5ss_backend_install(&run.backend,run.generation);
    if(rc>0){if(++run.shutter_busy_ticks==50u)diagnostic("SHUTTER_INSTALL_BUSY",rc);return 1;}
    if(rc<0){diagnostic("REGISTER_FAILED",rc);end_request(S_REGISTER,1);return 1;}
    logit("REGISTER_OK",r5sound_name(run.desired),0,&run.backend.installed_bytes,1);
    run.free(run.audio);run.audio=0;run.backend.encoded=0;
    run.last_start=run.scheduler.starts;run.last_stop=run.scheduler.stops;run.logged_play=run.logged_stop=run.logged_done=run.logged_gate=0;STORE(&run.selected,run.desired);
    uint32_t applied[2]={run.generation,run.volume};logit("GAIN_BIND_OK",r5sound_name(run.desired),0,applied,2);
    end_request(S_ACTIVE,0);
   }else if(run.selected){
    busy_cadence=1;
    if(!run.logged_gate&&LOAD(&run.seen_exposures)){uint32_t gate[3]={policy.silent_raw,run.volume,policy.audible};logit("SHUTTER_POLICY",r5sound_name(run.selected),0,gate,3);run.logged_gate=1;}
    if(!r5ss_configure(&run.scheduler,run.backend.installed_generation,policy.audible)){
     if(LOAD(&run.scheduler.serial)!=LOAD(&run.scheduler.consumed)||r5ss_bridge_active()){
      unsigned active=r5ss_bridge_active();r5ss_ops ops=r5ss_backend_ops(&run.backend);int rc=r5ss_tick(&run.scheduler,&ops);
      if(active&&!r5ss_bridge_active()&&!run.logged_done){logit("PLAY_COMPLETE",r5sound_name(run.selected),0,0,0);run.logged_done=1;}
      if(rc<0){diagnostic("PLAY_FAILED",rc);end_request(S_PLAY_ERROR,1);}
      else{
       if(rc>0&&!active&&!r5ss_bridge_active()){if(++run.shutter_busy_ticks==50u)diagnostic("SHUTTER_PLAY_BUSY",rc);}
       else run.shutter_busy_ticks=0;
       if(!run.logged_play&&run.scheduler.starts!=run.last_start){logit("PLAY_QUEUED",r5sound_name(run.selected),0,&run.scheduler.starts,1);run.logged_play=1;}
       if(!run.logged_stop&&run.scheduler.stops!=run.last_stop){logit("STOP_ACCEPTED",r5sound_name(run.selected),0,&run.scheduler.stops,1);run.logged_stop=1;}
      }
     }else run.shutter_busy_ticks=0;
    }
   }
  }
 }
 if(service_focus(epoch))busy_cadence=1;
 return busy_cadence;
}
