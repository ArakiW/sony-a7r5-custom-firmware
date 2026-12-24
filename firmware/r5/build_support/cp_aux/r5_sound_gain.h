#ifndef R5_SOUND_GAIN_H
#define R5_SOUND_GAIN_H
typedef unsigned int r5ss_gain_u32;
/* Private identity only. Native registry/volume/path and descriptor are never
 * written. Original primary clear covers both 32B bindings (0x1a39478 & 0x1a39fd8).
 * For kind18, reserved doubles as an atomic in_flight counter for PIN redirect. */
struct r5ss_gain_binding {
 volatile r5ss_gain_u32 version;
 r5ss_gain_u32 tag,serial,lo,hi,bytes,valid;
 volatile r5ss_gain_u32 reserved;
};
int r5ss_cp_gain_bind(const unsigned char *,const r5ss_gain_u32 *,r5ss_gain_u32);
int r5ss_cp_focus_bind(const unsigned char *,const r5ss_gain_u32 *,r5ss_gain_u32);
int r5ss_cp_focus_bind_gain_only(const unsigned char *,const r5ss_gain_u32 *,r5ss_gain_u32);
int r5ss_cp_focus_unbind(const unsigned char *);
r5ss_gain_u32 r5ss_cp_focus_inflight(void);
r5ss_gain_u32 r5ss_cp_gain_scalar(r5ss_gain_u32,r5ss_gain_u32,
                                 const volatile r5ss_gain_u32 *,r5ss_gain_u32);
r5ss_gain_u32 r5ss_cp_focus_pin_hook(void *,unsigned char *);
#endif
