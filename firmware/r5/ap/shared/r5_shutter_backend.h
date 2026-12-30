#ifndef R5_SHUTTER_NATIVE_BACKEND_H
#define R5_SHUTTER_NATIVE_BACKEND_H
#include "r5_shutter.h"
#include "native_loader_contract.h"
#define R5SS_NATIVE_KIND 17u
#define R5SS_FOCUS_KIND 18u
#define R5SS_FOCUS_PRIORITY 3u
#define R5SS_NATIVE_CAPACITY 51200u
#define R5SS_NATIVE_GUARD 64u
#define R5SS_NATIVE_MAX_ENCODED 49568u

typedef struct {
 uint32_t session_witness,offered_generation,installed_generation;
 uint32_t encoded_bytes,padded_bytes,registered,cp_owned,ap_owned,mapped,fault;
 uint32_t starts,stops,imports,last_native,abandoned,volume_step;
 uint32_t installed_bytes,cleanup_fault,cleanup_native,shutter_pending_bind;
 uint32_t focus_unbound,focus_stop_sent,focus_idle_streak,focus_pending_bind;
 uint32_t focus_bind_mode,shutter_bind_mode,rec_mode_used;
 const uint8_t *encoded;
 r5ss_dmm_extent ap,cp;
 r5ss_mem_map_reply map;
} r5ss_native_backend;

int r5ss_backend_session(r5ss_native_backend *b,uint32_t cp_session_witness);
int r5ss_backend_first_authorize(r5ss_native_backend *b,uint32_t authorization_token);
int r5ss_backend_resume(r5ss_native_backend *b);
int r5ss_backend_stage(r5ss_native_backend *b,uint32_t generation,
                       const uint8_t *encoded,uint32_t bytes,uint32_t padded,
                       uint32_t volume_step);
int r5ss_backend_poll(void *);
int r5ss_backend_unload(r5ss_native_backend *);
int r5ss_backend_stop(void *);
int r5ss_backend_authorize(void *);
int r5ss_backend_install(void *,uint32_t generation);
int r5ss_backend_install_mode(void *,uint32_t generation,uint32_t bind_mode);
int r5ss_backend_start(void *,uint32_t generation,uint32_t serial);
r5ss_ops r5ss_backend_ops(r5ss_native_backend *);

/* Focus / Movie REC Stop sound (kind18, priority 3) backend API.
 * bind_mode: 0 = register only (burst fallback), 1 = OP5 (Still kind4->18 + gain=7),
 *            2 = OP7 (Movie REC Stop gain=7 only, no kind4->18 redirect). */
int r5ss_focus_resume(r5ss_native_backend *b);
int r5ss_focus_install(r5ss_native_backend *b,uint32_t generation);
int r5ss_focus_install_mode(r5ss_native_backend *b,uint32_t generation,uint32_t bind_mode);
int r5ss_focus_unload(r5ss_native_backend *b);
#endif
