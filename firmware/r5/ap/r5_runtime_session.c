#include <stdint.h>
#include "r5_runtime_session.h"
#include "r5_filter_runtime.h"
#include "r5sound_runtime.h"
#include "r5_lenswb.h"
#include "r5_dcal.h"
#include "r5_uhdr_runtime.h"
#include "r5_pro_tools.h"
#include "r5_stack_runtime.h"
#include "r5_fn_pages.h"
#include "r5_video_burst.h"
#include "r5_localsend.h"
extern void *r5_stage411_dlsym(void *,const char *);
extern void *r5_stage411_child(void *);
extern int *r5_ap_posix_errno(void);
#define LOAD(p) __atomic_load_n((p),__ATOMIC_ACQUIRE)
#define STORE(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
#define CLOSED 0x80000000u
#define WAKE 0x40000000u
/* Linux aarch64 futex ABI (__NR_futex = 98, FUTEX_WAIT_PRIVATE = 128, FUTEX_WAKE_PRIVATE = 129). */
typedef long (*r5_sys_futex_fn)(long,uint32_t *,int,uint32_t,const void *,uint32_t *,uint32_t);
static r5_sys_futex_fn g_sys_futex;
static uint32_t g_futex_probed,g_futex_disabled,g_main_wake_seq;
static r5_sys_futex_fn probe_futex(void){
    if(!LOAD(&g_futex_probed)){
        r5_sys_futex_fn fn=(r5_sys_futex_fn)r5_stage411_dlsym(0,"syscall");
        STORE(&g_sys_futex,fn);
        STORE(&g_futex_probed,1u);
    }
    return LOAD(&g_futex_disabled)?0:LOAD(&g_sys_futex);
}
int r5_session_has_futex(void){return !LOAD(&g_futex_disabled)&&LOAD(&g_sys_futex)!=0;}
void r5_futex_wake_word(uint32_t *word){
    __atomic_fetch_add(word,1u,__ATOMIC_RELEASE);
    if(!LOAD(&g_futex_disabled)){
        r5_sys_futex_fn fn=LOAD(&g_sys_futex);
        if(fn)(void)fn(98L,word,129,1u,0,0,0);
    }
}
void r5_futex_wait_word(uint32_t *word,uint32_t expected,uint32_t ms,int (*sleep_fn)(const void *,void *)){
    struct time {int64_t sec,ns;};
    struct time ts={(int64_t)(ms/1000u),(int64_t)(ms%1000u)*1000000LL};
    r5_sys_futex_fn fn=probe_futex();
    if(fn){
        long rc=fn(98L,word,128,expected,&ts,0,0);
        if(rc==0)return;
        int *ep=r5_ap_posix_errno();
        int err=ep?*ep:0;
        if(err==11||err==110||err==4)return; /* EAGAIN, ETIMEDOUT, EINTR */
        STORE(&g_futex_disabled,1u);
    }
    if(sleep_fn)(void)sleep_fn(&ts,0);
}
void r5_session_wake(void){r5_futex_wake_word(&g_main_wake_seq);}
/* Epoch and wake intent share a CAS word so delayed power callbacks cannot
 * overwrite a newer wake intent. Only the file worker starts a session. */
static uint64_t gate;
static uint32_t handled,owner_epoch,owner_cold;
int r5_session_cold_start(void){return LOAD(&owner_cold)!=0;}
uint32_t r5_session_event_epoch(void){return (uint32_t)(LOAD(&gate)>>32);}
uint32_t r5_session_epoch(void){return LOAD(&owner_epoch);}
int r5_session_current(void){uint64_t g=LOAD(&gate);return (uint32_t)(g>>32)==LOAD(&owner_epoch)&&((uint32_t)g&WAKE)!=0;}
void r5_session_finish(void){__atomic_fetch_or(&gate,(uint64_t)CLOSED,__ATOMIC_ACQ_REL);}
void r5_stage421_power(const uint32_t *m){
    uint64_t old,next;uint32_t epoch,event;
    if(!m)return;event=m[0];if(event!=0x920143u&&event!=0x92015au)return;
    r5sound_power(m);old=LOAD(&gate);
    do{epoch=(uint32_t)(old>>32);if(epoch==0xfffffffeu)return;
       next=((uint64_t)(epoch+1)<<32)|CLOSED|(event==0x92015au?WAKE:0);
    }while(!__atomic_compare_exchange_n(&gate,&old,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
    r5_session_wake();
    r5_uhdr_wake();
    r5_localsend_wake();
}
void r5_session_cold(void){uint64_t expected=0;(void)__atomic_compare_exchange_n(&gate,&expected,CLOSED|WAKE,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);}
int r5_session_prepare(void){
    uint64_t old=LOAD(&gate);uint32_t epoch=(uint32_t)(old>>32);
    if((uint32_t)old!=(CLOSED|WAKE)||epoch+1==LOAD(&handled))return 0;
    STORE(&owner_epoch,epoch);
    if(!__atomic_compare_exchange_n(&gate,&old,old&~(uint64_t)CLOSED,0,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE))return 0;
    STORE(&owner_cold,LOAD(&handled)==0);STORE(&handled,epoch+1);return 1;
}
uint32_t r5_session_token(uint32_t salt){uint32_t t=((r5_session_epoch()+1)*0x9e3779b1u)^salt;return t?t:1;}
void *r5_stage421_loop(void *state){
    int (*sleep)(const void *,void *)=(void *)r5_stage411_dlsym(0,"nanosleep");int ready=0;
    if(!sleep)return 0;
    (void)probe_futex();
    for(;;){
        uint32_t wseq=LOAD(&g_main_wake_seq);
        if(r5_session_prepare()){ready=r5_stage411_child(state)!=0;if(ready)r5sound_boot();r5_session_finish();}
        r5_filter_service();r5_lenswb_service();r5_dcal_service();r5_vidbst_service();r5_uhdr_service();r5_localsend_service();r5_pro_service();r5_stack_service();r5_fn_service();
        int sound_busy=ready&&r5sound_service();
        uint32_t wait_ms=sound_busy?10u:(r5_filter_pending()?100u:(ready&&r5sound_burst_watch_active()?250u:1000u));
        r5_futex_wait_word(&g_main_wake_seq,wseq,wait_ms,sleep);
    }
}
int r5sound_worker_yield(void){
    struct time {int64_t sec,ns;};const struct time pause={0,1000000};
    static int (*cached_sleep)(const void *,void *);
    int (*sleep)(const void *,void *)=LOAD(&cached_sleep);
    if(!sleep){sleep=(void *)r5_stage411_dlsym(0,"nanosleep");if(sleep)STORE(&cached_sleep,sleep);}
    if(!r5_session_current())return 0;r5_filter_service();if(sleep)(void)sleep(&pause,0);return r5_session_current();
}
