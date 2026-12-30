/* M4 gain policy adapted to R5 native APP/PIN/CLIP descriptor contracts,
 * extended for Ver. 4.40 zero-conflict 4-channel custom sound:
 *   - STATE17 (kind17): valid=1 (OP3 Still Shutter: gain=7 + suppress stock shutter PIN {1,2,3,7,8,9}),
 *                       valid=2 (OP8 Movie REC Start: gain=7 only, no stock shutter suppression),
 *                       valid=0 (OP9 Burst fallback / Unload: native stock shutter restored).
 *   - STATE18 (kind18): valid=1 (OP5 Still Focus: gain=7 + kind4->18 PIN redirect + prereq suppress),
 *                       valid=2 (OP7 Movie REC Stop: gain=7 only, no kind4 redirect),
 *                       valid=0 (OP6 Burst fallback / Unload: native focus restored).
 *   - Actor #1 (AP 0x6550fb) checks PATH()&1; PIN/CLIP (0x655541/0x656079) checks PATH()&2,
 *     matching Sony's native PATH=0x05 (Still Signals Off, Silent Off) vs 0x07 contract without
 *     ever mutating PATH(). Every rejection falls back to exact native behavior. */
#include "r5_sound_gain.h"
typedef unsigned char u8;
typedef r5ss_gain_u32 u32;
_Static_assert(sizeof(struct r5ss_gain_binding)==32,"gain binding32");
#ifdef R5SS_GAIN_HOST
extern struct r5ss_gain_binding *r5ss_gain_test_state(void);
extern struct r5ss_gain_binding *r5ss_gain_test_focus_state(void);
extern u32 r5ss_gain_test_path(void);
extern u32 r5ss_gain_test_read(u32,u32);
extern u32 r5ss_gain_test_exists_kind(u32);
extern u32 r5ss_gain_test_lookup18(u32 *);
extern u32 r5ss_gain_test_pin_original(void *,u8 *);
extern u32 r5ss_gain_test_prereq_original(void *,u8 *);
#define STATE17() r5ss_gain_test_state()
#define STATE18() r5ss_gain_test_focus_state()
#define PATH() r5ss_gain_test_path()
#define READ(a,b) r5ss_gain_test_read(a,b)
#define EXISTS(k) r5ss_gain_test_exists_kind(k)
#define LOOKUP18(out) r5ss_gain_test_lookup18(out)
#define PIN_ORIG(self,req) r5ss_gain_test_pin_original(self,req)
#define PREREQ_ORIG(self,req) r5ss_gain_test_prereq_original(self,req)
#else
#define STATE17() ((struct r5ss_gain_binding *)0x1a39478u)
#define STATE18() ((struct r5ss_gain_binding *)0x1a39fd8u)
#define PATH() (*(volatile const u32 *)0x109942cu)
#define READ(a,b) ((b)?*(volatile const u8 *)(a):*(volatile const u32 *)(a))
#define EXISTS(k) ((u32(*)(void *,u32))0x65660bu)((void *)0x11bd7a0u,(k))
#define LOOKUP18(out) ((u32(*)(void *,u32,void *))0x65669du)((void *)0x11bd7a0u,18u,out)
#define PIN_ORIG(self,req) ((u32(*)(void *,u8 *))0x19904du)(self,req)
#define PREREQ_ORIG(self,req) ((u32(*)(void *,u8 *))0x655b17u)(self,req)
#endif
static u32 rd(const u8 *p){return p[0]|(u32)p[1]<<8|(u32)p[2]<<16|(u32)p[3]<<24;}
static int descriptor(const volatile u32 *d,u32 lo,u32 hi,u32 bytes,u32 word3){
 return d&&d[0]==lo&&d[1]==hi&&d[2]==bytes&&d[3]==word3&&d[8]==lo;
}
static int is_shutter_pin(u32 kind){
 /* Stock Sony shutter PIN kinds: 1(KA), 2(SHA), 3(KASHA), 7(CONT), 8(SPOT), 9(CONT2). */
 return kind<=9u&&(((0x38eu>>kind)&1u)!=0u);
}
static __attribute__((noinline)) int bind_slot(struct r5ss_gain_binding *s,const u8 *p,const u32 *d,
                     u32 allowed,u32 word3,u32 valid_mode){
 u32 tag=rd(p+12),serial=rd(p+8),lo=rd(p+16),hi=rd(p+20),bytes=rd(p+24);
 if(!s||!allowed||!tag||!serial||!lo||(lo&63u)||!bytes||bytes>49568u||(bytes&31u)||
    !descriptor(d,lo,hi,bytes,word3))return 0;
 u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
 if((before&1u)||before>0xfffffffcu||
    (s->tag==tag&&serial<=s->serial))return 0;
 __atomic_store_n(&s->version,before+1,__ATOMIC_RELEASE);
 __atomic_thread_fence(__ATOMIC_RELEASE);
 s->tag=tag;s->serial=serial;s->lo=lo;s->hi=hi;s->bytes=bytes;s->valid=valid_mode;
 __atomic_store_n(&s->version,before+2,__ATOMIC_RELEASE);return 1;
}
static __attribute__((noinline)) int unbind_slot(struct r5ss_gain_binding *s,const u8 *p){
 u32 tag=rd(p+12),serial=rd(p+8);
 if(!s||!tag||!serial)return 0;
 u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
 if((before&1u)||before>0xfffffffcu||
    (s->tag==tag&&serial<=s->serial))return 0;
 __atomic_store_n(&s->version,before+1,__ATOMIC_RELEASE);
 __atomic_thread_fence(__ATOMIC_RELEASE);
 s->tag=tag;s->serial=serial;s->lo=0;s->hi=0;s->bytes=0;s->valid=0;
 __atomic_store_n(&s->version,before+2,__ATOMIC_RELEASE);return 1;
}
int r5ss_cp_bind_op(u32 op,const u8 *p,const u32 *d,u32 allowed){
 u32 is_f=(op==5u||op==7u);
 struct r5ss_gain_binding *s=is_f?STATE18():STATE17();
 u32 word3=is_f?0x00010312u:0x00010611u;
 u32 vmode=(op==7u||op==8u)?2u:1u;
 return bind_slot(s,p,d,allowed,word3,vmode);
}
int r5ss_cp_unbind_op(u32 op,const u8 *p){
 return unbind_slot(op==6u?STATE18():STATE17(),p);
}
u32 r5ss_cp_focus_inflight(void){
 const struct r5ss_gain_binding *s=STATE18();
 return s?__atomic_load_n(&s->reserved,__ATOMIC_ACQUIRE):0u;
}
static int match_binding(const struct r5ss_gain_binding *s,
                         const volatile u32 *d,u32 word3){
 if(!s)return 0;
 u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
 if(!before||(before&1u)||!s->valid||!s->tag||!s->serial||
    !descriptor(d,s->lo,s->hi,s->bytes,word3))return 0;
 __atomic_thread_fence(__ATOMIC_ACQUIRE);
 return before==__atomic_load_n(&s->version,__ATOMIC_RELAXED);
}
static __attribute__((noinline)) int binding_still_active(const struct r5ss_gain_binding *s,u32 kind){
 if(!s)return 0;
 u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
 if(!before||(before&1u)||s->valid!=1u||!s->tag||!s->serial||!s->lo||!s->bytes)return 0;
 __atomic_thread_fence(__ATOMIC_ACQUIRE);
 if(before!=__atomic_load_n(&s->version,__ATOMIC_RELAXED))return 0;
 return EXISTS(kind)==2u;
}
u32 r5ss_cp_gain_scalar(u32 original,u32 kind,const volatile u32 *d,u32 caller){
 if((kind!=17u&&kind!=18u)||original>7u||
    (caller!=0x6550fbu&&caller!=0x655541u&&caller!=0x656079u))return original;
 u32 pbit=(caller==0x6550fbu)?1u:2u;
 if(!(PATH()&pbit))return original;
 const struct r5ss_gain_binding *s=kind==17u?STATE17():STATE18();
 u32 word3=kind==17u?0x00010611u:0x00010312u;
 return match_binding(s,d,word3)?7u:original;
}
static int kind18_active_or_queued(void){
 for(u32 a=0x10a66e0u;a<=0x10a6740u;a+=0x20u)if(READ(a,1)&&READ(a+2u,1)==18u)return 1;
 return READ(0x198ad8cu,1)==18u;
}
u32 r5ss_cp_prereq_hook(void *self,u8 *req){
 if(req&&req[0]==1u){
  u32 kind=req[1];
  if(is_shutter_pin(kind)&&binding_still_active(STATE17(),17u))return 0xe002u;
  if(kind==4u&&binding_still_active(STATE18(),18u))return 0xe002u;
 }
 return PREREQ_ORIG(self,req);
}
u32 r5ss_cp_focus_pin_hook(void *self,u8 *req){
 if(req){
  u32 kind=req[2];
  if(is_shutter_pin(kind)&&binding_still_active(STATE17(),17u))return 0xe002u;
  struct r5ss_gain_binding *s=STATE18();
  if(s&&kind==4u){
   __atomic_fetch_add(&s->reserved,1u,__ATOMIC_ACQ_REL);
   if(req[0]==1u&&(PATH()&2u)&&EXISTS(4u)==2u){
    u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
    if(before&&!(before&1u)&&s->valid==1u&&s->tag&&s->serial&&s->lo&&s->bytes){
     u32 lo=s->lo,hi=s->hi,bytes=s->bytes;
     __atomic_thread_fence(__ATOMIC_ACQUIRE);
     if(before==__atomic_load_n(&s->version,__ATOMIC_RELAXED)){
      u32 d[10] __attribute__((aligned(8)))={0};
      if(!LOOKUP18(d)&&descriptor(d,lo,hi,bytes,0x00010312u)&&
         before==__atomic_load_n(&s->version,__ATOMIC_ACQUIRE)){
       req[2]=18u;
      }
     }
    }
   }else if(req[0]==2u){
    u32 before=__atomic_load_n(&s->version,__ATOMIC_ACQUIRE);
    if(before&&!(before&1u)&&s->valid==1u&&kind18_active_or_queued())req[2]=18u;
   }
   u32 out=PIN_ORIG(self,req);
   __atomic_fetch_sub(&s->reserved,1u,__ATOMIC_RELEASE);
   return out;
  }
 }
 return PIN_ORIG(self,req);
}
