#ifndef R5SS_BRIDGE_NATIVE_H
#define R5SS_BRIDGE_NATIVE_H
#include <stdint.h>
#include <stddef.h>
/* Separate private protocol on the existing AP/CP receive hooks. */
int r5ss_snapshot_inbound(const uint8_t *,uint32_t);
int r5ss_native_first_owner17(uint32_t *token);
int r5ss_native_owner_check17(uint64_t,uint32_t);
int r5ss_native_resume_check17(uint64_t,uint32_t,uint32_t *);
int r5ss_native_start_arm17(void);
int r5ss_native_retirement_poll(uint32_t);
int r5ss_bridge_active(void);
int r5ss_bridge_stop_ready(void);
/* Focus sound (kind18) snapshot/bind/unbind/stop bridge helpers. */
int r5ss_native_first_owner18(uint32_t *token);
int r5ss_native_focus_unbind18(uint32_t *pending18,uint32_t *idle);
int r5ss_native_focus_check18(uint64_t physical,uint32_t bytes,uint32_t *registered,uint32_t *pending18);
int r5ss_native_focus_bind18(uint64_t physical,uint32_t bytes);
int r5ss_native_focus_bind18_mode(uint64_t physical,uint32_t bytes,uint32_t gain_only);
int r5ss_native_focus_stop18(void);
int r5ss_native_gain_bind17_mode(uint64_t physical,uint32_t bytes,uint32_t movie_mode);
int r5ss_native_gain_unbind17(void);
int r5ss_native_idle_check17(void);
int r5ss_native_stop17_best_effort(void);
/* Mark each power event. No IO or resource ownership changes here. */
void r5ss_bridge_power(void);
int r5ss_bridge_bind_epoch(uint32_t);
#define R5SS_BRIDGE_DIAG_WORDS 21u
enum { R5SS_Q_OK=0,R5SS_Q_EPOCH=1,R5SS_Q_SYMBOLS=2,R5SS_Q_CLOCK=3,
 R5SS_Q_MAILBOX=4,R5SS_Q_SERIAL=5,R5SS_Q_SEND=6,R5SS_Q_TIMEOUT=7,
 R5SS_Q_CLOCK_CHANGED=8,R5SS_Q_SLEEP=9,R5SS_Q_FIELDS=10,
 R5SS_Q_REGISTRY=11,R5SS_Q_BUSY=12,R5SS_Q_ACTIVE=13 };
void r5ss_bridge_diagnostics(uint32_t out[R5SS_BRIDGE_DIAG_WORDS]);
#endif
