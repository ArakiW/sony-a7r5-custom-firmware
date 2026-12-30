/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.42 Built-in LocalSend v2.1 Wireless Transfer (MID 0x649) +
 * Playback Fn Direct Send (Current Photo / Starred ★1-5 Batch) +
 * Read-Only QCA6174 NAN / BLE AirDrop Hardware Probe.
 *
 * Menu: 网络 -> 传输/远程 (gid=36, 0x505b4d8, slot 7) + Fn assignable!
 * Rows: 0x1850..0x185b (12 rows), Res: 0x02ff4b00..0x02ff4b1f, Icon: 0x02001e86.
 */
#ifndef R5_LOCALSEND_H
#define R5_LOCALSEND_H

#include <stddef.h>
#include <stdint.h>

#define R5_LOCALSEND_MENU_ID        0x649u
#define R5_LOCALSEND_ROW_FIRST      0x1850u
#define R5_LOCALSEND_ROW_COUNT      12u
#define R5_LOCALSEND_TITLE_RESOURCE 0x02ff4b00u
#define R5_LOCALSEND_NAME_RESOURCE  0x02ff4b01u /* +0..+11 */
#define R5_LOCALSEND_HELP_RESOURCE  0x02ff4b1fu
#define R5_LOCALSEND_ICON_ID        0x02001e86u

#define R5_LS_PORT_DEFAULT          53317u
#define R5_LS_MAX_BATCH             24u
#define R5_LS_MAX_CANDIDATES        16u

enum {
 /* Persistent modes (0..4, saved in eMMC LSENDCFG.BIN v2) */
 R5_LS_ROW_OFF = 0,
 R5_LS_ROW_PBFN_CUR_JPG = 1,
 R5_LS_ROW_PBFN_CUR_RAWJPG = 2,
 R5_LS_ROW_PBFN_STAR_JPG = 3,
 R5_LS_ROW_AUTO_JPG = 4,
 R5_LS_MODE_MAX = 4,
 /* One-shot immediate actions (5..11, do not overwrite saved mode) */
 R5_LS_ROW_SEND_CUR_JPG = 5,
 R5_LS_ROW_SEND_CUR_RAWJPG = 6,
 R5_LS_ROW_SEND_STAR_JPG = 7,
 R5_LS_ROW_SEND_LAST1_JPG = 8,
 R5_LS_ROW_SEND_LAST5_JPG = 9,
 R5_LS_ROW_SEND_LAST1_MP4 = 10,
 R5_LS_ROW_AIRDROP_PROBE = 11,
};

enum {
 R5_LS_OK = 0,
 R5_LS_ERR_NO_PEER = -1,
 R5_LS_ERR_CONNECT = -2,
 R5_LS_ERR_TLS = -3,
 R5_LS_ERR_IO = -4,
 R5_LS_ERR_REJECTED = -5,   /* HTTP 403 */
 R5_LS_ERR_PIN = -6,        /* HTTP 401 */
 R5_LS_ERR_BUSY = -7,       /* HTTP 409 */
 R5_LS_ERR_HTTP = -8,
 R5_LS_ERR_NO_FILE = -9,
 R5_LS_ERR_CANCELED = -10,
};

struct r5_ls_peer {
 uint32_t ip_be;        /* IPv4 in network byte order */
 uint16_t port;         /* Host byte order (default 53317) */
 uint8_t  https;        /* 1 = HTTPS, 0 = HTTP */
 uint8_t  valid;
 char     ip_str[20];
 char     alias[40];
 char     fingerprint[68];
};

struct r5_ls_file_desc {
 char     id[8];        /* "f0".."f5" */
 char     path[64];     /* Full SD or host path */
 char     name[32];     /* Basename, e.g. "DSC01234.JPG" */
 char     mime[32];     /* e.g. "image/jpeg" */
 uint64_t size;
};

/* Abstract file-stream reader for zero-RAM-buffering 64 KiB chunked uploads */
struct r5_ls_reader_ops {
 void *ctx;
 int (*open)(void *ctx, const char *path, uint64_t *handle);
 int (*read)(void *ctx, uint64_t handle, void *buf, uint64_t len, uint64_t *got);
 int (*close)(void *ctx, uint64_t handle);
 int (*alive)(void *ctx);
 void (*progress)(void *ctx, unsigned file_idx, unsigned total_files,
                  uint64_t sent_bytes, uint64_t total_bytes);
};

/* Pure host-testable parsers, builders & LocalSend v2.1 protocol engine */
unsigned r5_ls_parse_proc_route(const char *text, uint32_t *ips_be, unsigned cap);
unsigned r5_ls_parse_proc_arp(const char *text, uint32_t *ips_be, unsigned cap);
int      r5_ls_parse_xmp_rating(const uint8_t *buf, size_t len);
void     r5_ls_ipv4_to_str(uint32_t ip_be, char out[20]);
int      r5_ls_str_to_ipv4(const char *s, uint32_t *ip_be_out);
size_t   r5_ls_url_encode(const char *in, char *out, size_t cap);
int      r5_ls_json_get_str(const char *json, const char *key, char *out, size_t cap);
int      r5_ls_json_get_u32(const char *json, const char *key, uint32_t *out);
int      r5_ls_json_get_file_token(const char *json, const char *file_id, char *out, size_t cap);
size_t   r5_ls_build_announce_json(char *out, size_t cap, int include_announce);
size_t   r5_ls_build_prepare_json(const struct r5_ls_file_desc *files, unsigned count,
                                  char *out, size_t cap);
int      r5_ls_probe_peer(uint32_t ip_be, uint16_t port, int try_https_first,
                          int timeout_ms, struct r5_ls_peer *out);
int      r5_ls_discover_peer(const uint32_t *extra_ips_be, unsigned extra_count,
                             uint16_t port, int udp_wait_ms, struct r5_ls_peer *out);
int      r5_ls_send_batch(const struct r5_ls_peer *peer,
                          const struct r5_ls_file_desc *files, unsigned count,
                          const struct r5_ls_reader_ops *ops,
                          uint8_t *chunk_buf, size_t chunk_cap,
                          unsigned *sent_count_out);

#ifndef R5_LOCALSEND_HOST_TEST
extern unsigned char r5_localsend_menu_descriptor[0xc0];

/* Menu integration hooks (UI thread, zero IO) */
void        r5_localsend_menu_register_extra(void *m);
void        r5_localsend_rows_register_extra(void *m);
unsigned    r5_localsend_menu_row_available(unsigned id);
const char *r5_localsend_menu_text(unsigned id);
unsigned    r5_localsend_menu_gui_changed(void);

/* Runtime lifecycle hooks (non-blocking) */
void r5_localsend_media(uint32_t slot, uint32_t status, uint32_t drive);
void r5_localsend_boot(void);
void r5_localsend_service(void);
void r5_localsend_wake(void);
int  r5_localsend_auto_enabled(void);
void r5_localsend_notify_new_file(char drv, const char *full_path, const char *name, uint64_t size);
void r5_localsend_on_playback_view(const char *dir, const char *stem, uint32_t is_movie);

/* Playback Fn (Send to Smartphone & Play Fn Menu) .rela.dyn / .text hooks */
uint64_t r5_localsend_pb_send_fn_hook(void *self, void *ev);
uint64_t r5_localsend_pb_send1_still_hook(void *self, void *ev);
uint64_t r5_localsend_pb_send1_movie_hook(void *self, void *ev);
uint64_t r5_localsend_pb_send1_autorev_hook(void *self, void *ev);
uint64_t r5_localsend_pb_send1_pseudo_hook(void *self, void *ev);
uint64_t r5_localsend_pb_play_fn_menu_hook(void *self, void *ev);
uint32_t r5_localsend_pb_try_intercept(void);
void     r5_localsend_rep_send1_tramp(void);
#endif

#endif
