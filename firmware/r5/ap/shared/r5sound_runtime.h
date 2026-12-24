#ifndef R5SOUND_RUNTIME_H
#define R5SOUND_RUNTIME_H
#include <stdint.h>
unsigned r5sound_volume_get(void);
unsigned r5sound_revision(void);
int r5sound_volume_blocked(void);
int r5sound_volume_enqueue(unsigned);
unsigned r5sound_count(void);
const char *r5sound_name(unsigned);
unsigned r5sound_selected(void);
int r5sound_request(unsigned);
const char *r5sound_status(void);
/* Independent focus beep sound (Still kind18) sharing the imported R5S catalog. */
unsigned r5focus_volume_get(void);
int r5focus_volume_blocked(void);
int r5focus_volume_enqueue(unsigned);
unsigned r5focus_selected(void);
int r5focus_request(unsigned);
const char *r5focus_status(void);
/* Independent Movie/S&Q REC Start (kind17) & REC Stop (kind18) sounds sharing R5S catalog. */
unsigned r5recstart_volume_get(void);
int r5recstart_volume_blocked(void);
int r5recstart_volume_enqueue(unsigned);
unsigned r5recstart_selected(void);
int r5recstart_request(unsigned);
const char *r5recstart_status(void);
unsigned r5recstop_volume_get(void);
int r5recstop_volume_blocked(void);
int r5recstop_volume_enqueue(unsigned);
unsigned r5recstop_selected(void);
int r5recstop_request(unsigned);
const char *r5recstop_status(void);
/* AP Movie REC Start (0x34c3424) & REC Stop (0x34ec590) audio gate hooks. */
int r5sound_rec_start_gate(void);
int r5sound_rec_stop_gate(void);
int r5sound_burst_watch_active(void);
void r5sound_boot(void);
int r5sound_service(void); /* background loop only: true selects 10ms cadence */
int r5sound_worker_yield(void);
void r5sound_initial(uint32_t,uint32_t);
void r5sound_completed(uint32_t);
void r5sound_media(uint32_t,uint32_t,uint32_t);
void r5sound_inbound(const uint8_t *,uint32_t);
void r5sound_power(const uint32_t *);
#endif
