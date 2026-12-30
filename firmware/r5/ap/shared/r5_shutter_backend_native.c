#include "r5_shutter_backend.h"
#include "r5_shutter_ap.h"
#include "r5sound_runtime.h"
#include "r5_shutter_bridge_native.h"
extern int r5ss_native_gain_bind17(uint64_t,uint32_t);
extern uint32_t r5ss_native_signals_get(void);

static int bad(r5ss_native_backend *b,uint32_t why){
 b->fault=why;return R5SS_NATIVE;
}
static int extent(const r5ss_dmm_extent *e,uint32_t side){
 return e->status==0&&e->id==0x70817u&&e->handle>=0&&
        !!((uint32_t)e->handle&0x8000u)==!!side&&e->physical!=0&&
        e->bytes==R5SS_NATIVE_CAPACITY&&!e->reserved&&
        e->physical<=UINT64_MAX-e->bytes;
}
static int drop_ap(r5ss_native_backend *b){
 uint32_t status=~0u;
 if(b->mapped){
  const r5ss_mem_unmap_request r={b->map.map_base,b->map.map_bytes,b->map.fd};
  r5ss_native_mem_unmap(&r,&status);b->last_native=status;
  if(status){b->cleanup_fault=0x31u;b->cleanup_native=status;return bad(b,0x31u);}
  b->mapped=0;
 }
 if(b->ap_owned){
  const r5ss_dmm_release_request r={(uint32_t)b->ap.handle};status=~0u;
  r5ss_native_dmm_release(&r,&status);b->last_native=status;
  if(status){b->cleanup_fault=0x32u;b->cleanup_native=status;return bad(b,0x32u);}
  b->ap_owned=0;
 }
 return R5SS_OK;
}
static int fail_import(r5ss_native_backend *b,uint32_t why){
 uint32_t native=b->last_native;
 (void)drop_ap(b);b->last_native=native;return bad(b,why);
}
static int copy_staged_to_cp(r5ss_native_backend *b){
 uint32_t status=~0u;
 r5ss_dmm_claim_request claim={0x70817u,0};
 r5ss_native_dmm_claim(&claim,&b->ap);b->last_native=b->ap.status;
 if(!extent(&b->ap,0))return bad(b,0x52u);
 b->ap_owned=1;
 if(!b->cp_owned){
  claim.side=1;
  r5ss_native_dmm_claim(&claim,&b->cp);b->last_native=b->cp.status;
  if(!extent(&b->cp,1))return fail_import(b,0x53u);
  b->cp_owned=1;
 }
 const r5ss_mem_map_request map={"/dev/mem",b->ap.physical,b->ap.bytes,0,{0,0,0}};
 r5ss_native_mem_map(&map,&b->map);b->last_native=b->map.status;
 b->mapped=!b->map.status&&b->map.fd>=0;
 if(b->map.status||b->map.fd<0||!b->map.view||!b->map.map_base||
    b->map.view==(void *)(uintptr_t)UINTPTR_MAX||
    b->map.map_base==(void *)(uintptr_t)UINTPTR_MAX||
    b->map.view_bytes<b->padded_bytes||!b->map.map_bytes)
  return fail_import(b,0x54u);
 uintptr_t start=(uintptr_t)b->map.map_base,view=(uintptr_t)b->map.view;
 if(start>UINTPTR_MAX-b->map.map_bytes||view<start||
    view>start+b->map.map_bytes||b->padded_bytes>start+b->map.map_bytes-view)
  return fail_import(b,0x55u);
 volatile uint8_t *dst=(volatile uint8_t *)b->map.view;
 for(uint32_t i=0;i<b->padded_bytes;i++)dst[i]=b->encoded[i];
 const r5ss_native_copy_request copy={(uint32_t)b->ap.handle,0,
                                     (uint32_t)b->cp.handle,0,b->padded_bytes};
 status=~0u;r5ss_native_copy(&copy,&status);b->last_native=status;
 if(status)return fail_import(b,0x56u);
 if(drop_ap(b))return R5SS_NATIVE;
 return R5SS_OK;
}
int r5ss_backend_session(r5ss_native_backend *b,uint32_t witness){
 if(!b||!witness)return R5SS_INVALID;
 if(b->session_witness==witness)return b->fault?R5SS_NATIVE:R5SS_OK;
 uint32_t abandoned=b->abandoned+(b->cp_owned||b->ap_owned||b->mapped||b->registered);
 *b=(r5ss_native_backend){0};
 b->session_witness=witness;b->abandoned=abandoned;
 return R5SS_OK;
}
int r5ss_backend_first_authorize(r5ss_native_backend *b,uint32_t token){
 if(!b||!token||b->session_witness||b->cp_owned||b->ap_owned||b->registered||b->mapped)
  return R5SS_INVALID;
 b->session_witness=token;return R5SS_OK;
}
static int resume_lease(r5ss_native_backend *b){
 int stale=0;
 for(uint32_t command=0x28u;command<=0x2au;command+=2){
  uint32_t request[10]={0},reply[10]={0};
  request[0]=command;request[2]=(uint32_t)b->cp.handle;
  r5ss_native_sysnd_command(0x9061003cu,request,sizeof request,reply,
                           command==0x28u?24u:40u);
  int status=(int16_t)(reply[0]>>16);
  if((reply[0]&0xffffu)!=(command|0x8000u)||(reply[1]>>16))return -1;
  if(status){
   b->last_native=(uint32_t)status;
   if(status!=-5&&status!=-1)return -1;
   if(command==0x28u)stale=status;
   else if(stale!=status)return -1;
  }else{
   if(stale||(reply[2]&0xffffu)!=1u)return -1;
   if(command==0x28u){
    if(!(reply[2]>>16)||(reply[2]>>16)>255u||!(reply[3]&0xffffu)||
       (reply[3]&0xffffu)>255u||reply[4]!=R5SS_NATIVE_CAPACITY||reply[5]!=0x70817u)return -1;
   }else if(reply[3]!=(uint32_t)b->cp.handle||reply[6]!=(uint32_t)b->cp.physical||
       reply[7]!=(uint32_t)(b->cp.physical>>32)||reply[8]!=R5SS_NATIVE_CAPACITY)return -1;
  }
 }
 return stale?1:0;
}
int r5ss_backend_resume(r5ss_native_backend *b){
 if(!b)return R5SS_INVALID;
 if(!b->session_witness){
  if(b->cp_owned||b->ap_owned||b->mapped||b->registered||b->fault)return R5SS_INVALID;
  uint32_t registered=0;return r5ss_native_resume_check17(0,0,&registered);
 }
 if(b->mapped||b->ap_owned||b->cleanup_fault)return bad(b,0x81u);
 if(b->cp_owned&&!extent(&b->cp,1))return bad(b,0x82u);
 uint32_t registered=0;
 int state=r5ss_native_resume_check17(b->cp_owned?b->cp.physical:0,
                                     b->installed_bytes,&registered);
 if(state)return state<0?bad(b,0x83u):state;
 int stale=b->cp_owned?resume_lease(b):0;
 if(stale<0)return bad(b,0x82u);
 state=r5ss_native_resume_check17(b->cp_owned?b->cp.physical:0,
                                 b->installed_bytes,&registered);
 if(state)return state<0?bad(b,0x83u):state;
 if(registered){
  (void)r5ss_native_gain_unbind17();
  r5ss_table_request remove={0};uint32_t status=~0u;remove.kind=R5SS_NATIVE_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x84u);
 }else if(b->shutter_bind_mode){
  (void)r5ss_native_gain_unbind17();
 }
 b->registered=0;b->installed_generation=0;b->installed_bytes=0;b->shutter_pending_bind=0;b->shutter_bind_mode=0;b->rec_mode_used=0;
 if(stale){b->cp_owned=0;b->cp=(r5ss_dmm_extent){0};b->abandoned++;}
 b->encoded=0;b->offered_generation=0;b->encoded_bytes=0;b->padded_bytes=0;
 b->fault=0;b->last_native=0;return R5SS_OK;
}
int r5ss_backend_stage(r5ss_native_backend *b,uint32_t generation,
                       const uint8_t *encoded,uint32_t bytes,uint32_t padded,
                       uint32_t volume){
 if(!b||!generation||!encoded||!bytes||bytes>R5SS_NATIVE_MAX_ENCODED||
    padded!=bytes+R5SS_NATIVE_GUARD||padded>R5SS_NATIVE_CAPACITY||(volume<1u||volume>10u))
  return R5SS_INVALID;
 if(!b->session_witness||b->fault)return R5SS_NATIVE;
 if((uintptr_t)encoded>UINTPTR_MAX-padded)return R5SS_INVALID;
 for(uint32_t i=bytes;i<padded;i++)if(encoded[i])return R5SS_INVALID;
 b->offered_generation=generation;b->encoded=encoded;
 b->encoded_bytes=bytes;b->padded_bytes=padded;b->volume_step=volume;
 return R5SS_OK;
}
int r5ss_backend_poll(void *ctx){
 r5ss_native_backend *b=ctx;
 if(!b||!b->session_witness||b->fault)return R5SS_NATIVE;
 if(!b->cp_owned&&!b->registered)return 0;
 if(b->registered){
  int owner=r5ss_native_owner_check17(b->cp.physical,b->installed_bytes);
  if(owner)return owner<0?R5SS_NATIVE:1;
  if(b->rec_mode_used){
   int idle=r5ss_native_idle_check17();
   if(idle)return idle<0?R5SS_NATIVE:1;
  }
 }
 int r=r5ss_native_retirement_poll(R5SS_NATIVE_KIND);
 return r<0?R5SS_NATIVE:r?1:0;
}
int r5ss_backend_stop(void *ctx){
 r5ss_native_backend *b=ctx;
 if(!b||!b->session_witness||b->fault)return R5SS_NATIVE;
 if(!b->registered)return R5SS_OK;
 if(!r5ss_bridge_stop_ready())return R5SS_BUSY;
 const uint8_t request[16]={0x0d,0x20,0x29,0x03,0x10,0,1,0x80,
                            2,0,R5SS_NATIVE_KIND,0,0,0,0,0};
 uint32_t reply[3]={0};
 r5ss_native_sysnd_command(0x92840747u,request,sizeof request,reply,sizeof reply);
 uint32_t status=r5ss_native_sysnd_result(reply[2]);b->last_native=status;
 if(status)return bad(b,0x41u);
 b->stops++;
 return R5SS_OK;
}
int r5ss_backend_install_mode(void *ctx,uint32_t generation,uint32_t bind_mode){
 r5ss_native_backend *b=ctx;
 if(!b||!b->session_witness||b->fault||bind_mode>2u)return R5SS_NATIVE;
 if(b->installed_generation==generation&&b->registered&&!b->shutter_pending_bind&&
    b->shutter_bind_mode==bind_mode)return R5SS_OK;
 if(b->shutter_pending_bind&&b->installed_generation==generation&&b->registered){
  if(bind_mode==0u){
   if(b->shutter_bind_mode)(void)r5ss_native_gain_unbind17();
   b->shutter_pending_bind=0;b->shutter_bind_mode=0;
   b->imports++;b->encoded=0;
   return R5SS_OK;
  }
  int bind_rc=r5ss_native_gain_bind17_mode(b->cp.physical,b->installed_bytes,bind_mode==2u);
  if(bind_rc>0)return R5SS_BUSY;
  if(bind_rc<0){b->shutter_pending_bind=0;return bad(b,0x58u);}
  b->shutter_pending_bind=0;b->shutter_bind_mode=bind_mode;
  b->imports++;b->encoded=0;
  return R5SS_OK;
 }
 if(generation!=b->offered_generation||!b->encoded)return R5SS_INVALID;
 int state=r5ss_backend_poll(b);
 if(state)return state<0?state:R5SS_BUSY;
 uint32_t status=~0u;
 if(b->registered){
  if(b->shutter_bind_mode){(void)r5ss_native_gain_unbind17();b->shutter_bind_mode=0;}
  r5ss_table_request remove={0};remove.kind=R5SS_NATIVE_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x51u);
  b->registered=0;b->installed_generation=0;b->installed_bytes=0;b->shutter_pending_bind=0;b->rec_mode_used=0;
 }
 int copied=copy_staged_to_cp(b);
 if(copied)return copied;
 r5ss_table_request table={0};table.enabled=1;table.kind=R5SS_NATIVE_KIND;
 table.physical=b->cp.physical;table.bytes=b->encoded_bytes;table.priority=6;
 status=~0u;r5ss_native_set_table(&table,&status);b->last_native=status;
 if(status)return bad(b,0x57u);
 b->registered=1;b->installed_generation=generation;
 b->installed_bytes=b->encoded_bytes;
 if(bind_mode==0u){
  if(b->shutter_bind_mode)(void)r5ss_native_gain_unbind17();
  b->shutter_pending_bind=0;b->shutter_bind_mode=0;
  b->imports++;b->encoded=0;
  return R5SS_OK;
 }
 b->shutter_pending_bind=1;
 int bind_rc=r5ss_native_gain_bind17_mode(b->cp.physical,b->installed_bytes,bind_mode==2u);
 if(bind_rc>0)return R5SS_BUSY;
 if(bind_rc<0){b->shutter_pending_bind=0;return bad(b,0x58u);}
 b->shutter_pending_bind=0;b->shutter_bind_mode=bind_mode;
 b->imports++;
 b->encoded=0;
 return R5SS_OK;
}
int r5ss_backend_install(void *ctx,uint32_t generation){
 return r5ss_backend_install_mode(ctx,generation,1u);
}
int r5ss_backend_unload(r5ss_native_backend *b){
 if(!b||!b->session_witness||b->fault)return R5SS_NATIVE;
 b->shutter_pending_bind=0;
 int state=r5ss_backend_poll(b);if(state)return state<0?state:R5SS_BUSY;
 uint32_t status=~0u;
 if(b->shutter_bind_mode||b->registered){
  (void)r5ss_native_gain_unbind17();
  b->shutter_bind_mode=0;
 }
 if(b->registered){
  r5ss_table_request remove={0};remove.kind=R5SS_NATIVE_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x71u);
  b->registered=0;b->installed_generation=0;b->installed_bytes=0;
 }
 if(drop_ap(b))return R5SS_NATIVE;
 if(b->cp_owned){
  const r5ss_dmm_release_request r={(uint32_t)b->cp.handle};status=~0u;
  r5ss_native_dmm_release(&r,&status);b->last_native=status;
  if(status)return bad(b,0x72u);
  b->cp_owned=0;b->cp=(r5ss_dmm_extent){0};
 }
 b->encoded=0;b->offered_generation=0;b->encoded_bytes=0;b->padded_bytes=0;b->rec_mode_used=0;
 return R5SS_OK;
}
int r5ss_backend_start(void *ctx,uint32_t generation,uint32_t serial){
 r5ss_native_backend *b=ctx;(void)serial;
 if(!b||!b->session_witness||b->fault||!b->registered||b->shutter_pending_bind||
    b->installed_generation!=generation)return R5SS_NATIVE;
 int allowed=r5ss_backend_authorize(b);
 if(allowed<0)return allowed;
 if(!allowed)return R5SS_BUSY;
 int state=r5ss_backend_poll(b);
 if(state)return state<0?state:R5SS_BUSY;
 int armed=r5ss_native_start_arm17();
 if(armed)return armed<0?bad(b,0x62u):R5SS_BUSY;
 const uint32_t request[3]={R5SS_NATIVE_KIND,0,0};
 int32_t status=-1;r5ss_native_sysnd_start(request,&status);
 b->last_native=(uint32_t)status;
 if(status)return bad(b,0x61u);
 b->starts++;return R5SS_OK;
}
int r5ss_backend_authorize(void *ctx){
 r5ss_native_backend *b=ctx;r5ss_native_policy policy;
 if(!b||!b->session_witness||b->fault||r5ss_native_gate(&policy))return R5SS_NATIVE;
 return policy.audible&&r5ss_native_signals_get()<3u&&
        r5sound_volume_get()==b->volume_step?1:0;
}
r5ss_ops r5ss_backend_ops(r5ss_native_backend *b){
 return (r5ss_ops){b,r5ss_backend_poll,r5ss_backend_stop,
                   r5ss_backend_authorize,r5ss_backend_install,r5ss_backend_start};
}

/* Focus sound (kind18) drain protocol: atomically unbind CP kind4->18 redirect,
 * stop any active kind18 playback, and confirm two consecutive idle snapshots
 * across worker ticks before removing registry or writing/freeing CP DMM. */
static int focus_drain(r5ss_native_backend *b,uint32_t *registered_out){
 uint32_t pending18=0,idle=0,registered=0;
 if(!b->focus_unbound){
  if(r5ss_native_focus_unbind18(&pending18,&idle))return bad(b,0x91u);
  b->focus_unbound=1;b->focus_stop_sent=0;b->focus_idle_streak=0;
  if((pending18&1u)&&!b->focus_stop_sent){
   int stop_rc=r5ss_native_focus_stop18();
   if(stop_rc<0)return bad(b,0x92u);
   if(stop_rc==0){b->focus_stop_sent=1;b->stops++;}
  }
  if(b->registered||!idle)return R5SS_BUSY;
 }
 int rc=r5ss_native_focus_check18(b->cp_owned?b->cp.physical:0,
                                  b->installed_bytes,&registered,&pending18);
 if(rc<0)return bad(b,0x93u);
 if(rc>0){
  b->focus_idle_streak=0;
  if((pending18&1u)&&!b->focus_stop_sent){
   int stop_rc=r5ss_native_focus_stop18();
   if(stop_rc<0)return bad(b,0x92u);
   if(stop_rc==0){b->focus_stop_sent=1;b->stops++;}
  }
  return R5SS_BUSY;
 }
 b->focus_idle_streak++;
 if(registered&&b->focus_idle_streak<2u)return R5SS_BUSY;
 if(registered_out)*registered_out=registered;
 return R5SS_OK;
}
int r5ss_focus_resume(r5ss_native_backend *b){
 if(!b)return R5SS_INVALID;
 if(!b->session_witness){
  if(b->cp_owned||b->ap_owned||b->mapped||b->registered||b->fault)return R5SS_INVALID;
  uint32_t reg=0,p18=0;
  int rc=r5ss_native_focus_check18(0,0,&reg,&p18);
  return rc<0?R5SS_NATIVE:rc;
 }
 if(b->mapped||b->ap_owned||b->cleanup_fault)return bad(b,0x81u);
 if(b->cp_owned&&!extent(&b->cp,1))return bad(b,0x82u);
 uint32_t registered=0;
 int state=focus_drain(b,&registered);
 if(state)return state;
 int stale=b->cp_owned?resume_lease(b):0;
 if(stale<0)return bad(b,0x82u);
 uint32_t p18=0;
 state=r5ss_native_focus_check18(b->cp_owned?b->cp.physical:0,
                                 b->installed_bytes,&registered,&p18);
 if(state)return state<0?bad(b,0x83u):R5SS_BUSY;
 if(registered){
  r5ss_table_request remove={0};uint32_t status=~0u;remove.kind=R5SS_FOCUS_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x84u);
 }
 b->registered=0;b->installed_generation=0;b->installed_bytes=0;
 b->focus_unbound=0;b->focus_stop_sent=0;b->focus_idle_streak=0;b->focus_pending_bind=0;b->focus_bind_mode=0;
 if(stale){b->cp_owned=0;b->cp=(r5ss_dmm_extent){0};b->abandoned++;}
 b->encoded=0;b->offered_generation=0;b->encoded_bytes=0;b->padded_bytes=0;
 b->fault=0;b->last_native=0;return R5SS_OK;
}
int r5ss_focus_install_mode(r5ss_native_backend *b,uint32_t generation,uint32_t bind_mode){
 if(!b||!b->session_witness||b->fault||bind_mode>2u)return R5SS_NATIVE;
 if(b->installed_generation==generation&&b->registered&&!b->focus_pending_bind&&
    b->focus_bind_mode==bind_mode&&((bind_mode==0u)==(b->focus_unbound!=0u)))return R5SS_OK;
 if(b->focus_pending_bind&&b->installed_generation==generation&&b->registered){
  if(bind_mode==0u){
   b->focus_pending_bind=0;b->focus_unbound=1;b->focus_bind_mode=0;
   b->focus_stop_sent=0;b->focus_idle_streak=0;b->imports++;b->encoded=0;
   return R5SS_OK;
  }
  int bind_rc=r5ss_native_focus_bind18_mode(b->cp.physical,b->installed_bytes,bind_mode==2u);
  if(bind_rc>0)return R5SS_BUSY;
  if(bind_rc<0){b->focus_pending_bind=0;return bad(b,0x58u);}
  b->focus_pending_bind=0;
  b->focus_unbound=0;b->focus_bind_mode=bind_mode;b->focus_stop_sent=0;b->focus_idle_streak=0;
  b->imports++;b->encoded=0;
  return R5SS_OK;
 }
 if(generation!=b->offered_generation||!b->encoded)return R5SS_INVALID;
 uint32_t registered=0;
 int state=focus_drain(b,&registered);
 if(state)return state;
 uint32_t status=~0u;
 if(b->registered||registered){
  r5ss_table_request remove={0};remove.kind=R5SS_FOCUS_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x51u);
  b->registered=0;b->installed_generation=0;b->installed_bytes=0;b->focus_bind_mode=0;
 }
 int copied=copy_staged_to_cp(b);
 if(copied)return copied;
 r5ss_table_request table={0};table.enabled=1;table.kind=R5SS_FOCUS_KIND;
 table.physical=b->cp.physical;table.bytes=b->encoded_bytes;table.priority=R5SS_FOCUS_PRIORITY;
 status=~0u;r5ss_native_set_table(&table,&status);b->last_native=status;
 if(status)return bad(b,0x57u);
 b->registered=1;b->installed_generation=generation;
 b->installed_bytes=b->encoded_bytes;
 if(bind_mode==0u){
  b->focus_pending_bind=0;b->focus_unbound=1;b->focus_bind_mode=0;
  b->focus_stop_sent=0;b->focus_idle_streak=0;b->imports++;b->encoded=0;
  return R5SS_OK;
 }
 b->focus_pending_bind=1;
 int bind_rc=r5ss_native_focus_bind18_mode(b->cp.physical,b->installed_bytes,bind_mode==2u);
 if(bind_rc>0)return R5SS_BUSY;
 if(bind_rc<0){b->focus_pending_bind=0;return bad(b,0x58u);}
 b->focus_pending_bind=0;
 b->focus_unbound=0;b->focus_bind_mode=bind_mode;b->focus_stop_sent=0;b->focus_idle_streak=0;
 b->imports++;b->encoded=0;
 return R5SS_OK;
}
int r5ss_focus_install(r5ss_native_backend *b,uint32_t generation){
 return r5ss_focus_install_mode(b,generation,1u);
}
int r5ss_focus_unload(r5ss_native_backend *b){
 if(!b||!b->session_witness||b->fault)return R5SS_NATIVE;
 b->focus_pending_bind=0;
 uint32_t registered=0;
 int state=focus_drain(b,&registered);
 if(state)return state;
 uint32_t status=~0u;
 if(b->registered||registered){
  r5ss_table_request remove={0};remove.kind=R5SS_FOCUS_KIND;
  r5ss_native_set_table(&remove,&status);b->last_native=status;
  if(status)return bad(b,0x71u);
  b->registered=0;b->installed_generation=0;b->installed_bytes=0;
 }
 if(drop_ap(b))return R5SS_NATIVE;
 if(b->cp_owned){
  const r5ss_dmm_release_request r={(uint32_t)b->cp.handle};status=~0u;
  r5ss_native_dmm_release(&r,&status);b->last_native=status;
  if(status)return bad(b,0x72u);
  b->cp_owned=0;b->cp=(r5ss_dmm_extent){0};
 }
 b->focus_unbound=0;b->focus_stop_sent=0;b->focus_idle_streak=0;b->focus_pending_bind=0;b->focus_bind_mode=0;
 b->encoded=0;b->offered_generation=0;b->encoded_bytes=0;b->padded_bytes=0;
 return R5SS_OK;
}
