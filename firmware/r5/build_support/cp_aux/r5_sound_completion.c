/* Candidate single original-cleanup observer, 6549DC. It preserves the full
 * native cleanup and records private kind17 (shutter) and kind18 (focus)
 * independently. Stock focus4 never changes the added state. */
#include "r5_sound_completion.h"
typedef unsigned char u8;
#ifdef R5SS_COMPLETION_HOST
extern unsigned r5ss_completion_read(unsigned,unsigned);
#define READ(a,b) r5ss_completion_read(a,b)
#else
#define READ(a,b) ((b)?*(volatile const u8 *)(a):*(volatile const unsigned *)(a))
#endif
r5ss_u32 r5ss_cp_completion_hook(void *object,r5ss_u32 result){
 /* Capture the current native packet before 654A2E clears it. Do not use any
  * native pointer after original cleanup, nor retain packet pointers. */
 unsigned active=READ(0x10a66e0u,1)!=0&&result!=0xe003u;
 unsigned kind=active?READ(0x10a66e2u,1):0;
 unsigned mine=(kind==17u||kind==18u);
 unsigned request_word4=mine?READ(0x10a66e4u,0):0;
 unsigned out=r5ss_cp_completion_original(object,result);
 struct r5ss_completion *s=kind==17u?r5ss_cp_completion_state():
                           kind==18u?r5ss_cp_focus_completion_state():0;
 if(mine&&s){
  s->last_native_result=result;s->last_request_word4=request_word4;s->observed=1;
  __atomic_fetch_add(&s->sequence,1,__ATOMIC_RELEASE);
 }
 return out;
}
