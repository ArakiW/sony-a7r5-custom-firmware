/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.42 Built-in LocalSend v2.1 Wireless Sender (MID 0x649) +
 * Playback Fn Direct Send (Current Photo / Starred 1-5 Batch) +
 * Read-Only QCA6174 Wi-Fi Aware (NAN) & BLE Hardware Probe (AirDrop track).
 *
 * Design invariants:
 *   - 100% freestanding C11, -mgeneral-regs-only (zero FP/SIMD), zero global ABS64 relocs.
 *   - Uses OpenSSL 3.0 (libssl.so.3, already DT_NEEDED in appFw.so) via dlsym for
 *     HTTPS with self-signed peer cert acceptance (SSL_VERIFY_NONE) + HTTP fallback.
 *   - Streams files from storage cards in 64 KiB chunks (0 full-file RAM buffering:
 *     supports 61MP ARW and 4K MP4 effortlessly, up to 24 files per batch).
 *   - Zero CPU / zero SD / zero network sockets when mode == OFF (0), and lazy thread
 *     spawn for Playback Fn modes (1..3).
 *   - AirDrop probe is strictly read-only: never modifies wlan.ko or qcom_cfg.ini.
 */
#include "r5_localsend.h"
#include <stddef.h>
#include <stdint.h>

#ifdef R5_LOCALSEND_HOST_TEST
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <openssl/ssl.h>

static int ls_errno(void) { return errno; }
static int ls_socket(int d, int t, int p) { return socket(d, t, p); }
static int ls_setsockopt(int fd, int lvl, int opt, const void *v, uint32_t l) {
 return setsockopt(fd, lvl, opt, v, (socklen_t)l);
}
static int ls_getsockopt(int fd, int lvl, int opt, void *v, uint32_t *l) {
 socklen_t sl = *l; int r = getsockopt(fd, lvl, opt, v, &sl); *l = (uint32_t)sl; return r;
}
static int ls_bind(int fd, const void *a, uint32_t l) { return bind(fd, (const struct sockaddr *)a, (socklen_t)l); }
static int ls_connect(int fd, const void *a, uint32_t l) { return connect(fd, (const struct sockaddr *)a, (socklen_t)l); }
static long ls_sendto(int fd, const void *b, size_t n, int f, const void *a, uint32_t l) {
 return (long)sendto(fd, b, n, f, (const struct sockaddr *)a, (socklen_t)l);
}
static long ls_recvfrom(int fd, void *b, size_t n, int f, void *a, uint32_t *l) {
 socklen_t sl = l ? *l : 0;
 long r = (long)recvfrom(fd, b, n, f, (struct sockaddr *)a, l ? &sl : NULL);
 if (l) *l = (uint32_t)sl;
 return r;
}
static long ls_send(int fd, const void *b, size_t n, int f) { return (long)send(fd, b, n, f); }
static long ls_recv(int fd, void *b, size_t n, int f) { return (long)recv(fd, b, n, f); }
static int  ls_poll(void *fds, unsigned long nfds, int timeout) { return poll((struct pollfd *)fds, (nfds_t)nfds, timeout); }
static int  ls_close(int fd) { return close(fd); }
static int  ls_set_nonblock(int fd, int nb) {
 int fl = fcntl(fd, F_GETFL, 0);
 if (fl < 0) return -1;
 return fcntl(fd, F_SETFL, nb ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}
static int ls_tls_ready(void) { return 1; }
static void *ls_ssl_ctx_new(void) {
 SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
 if (ctx) SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);
 return ctx;
}
static void  ls_ssl_ctx_free(void *c) { SSL_CTX_free((SSL_CTX *)c); }
static void *ls_ssl_new(void *c) { return SSL_new((SSL_CTX *)c); }
static void  ls_ssl_free(void *s) { SSL_free((SSL *)s); }
static int   ls_ssl_set_fd(void *s, int fd) { return SSL_set_fd((SSL *)s, fd); }
static int   ls_ssl_connect(void *s) { return SSL_connect((SSL *)s); }
static int   ls_ssl_write(void *s, const void *b, int n) { return SSL_write((SSL *)s, b, n); }
static int   ls_ssl_read(void *s, void *b, int n) { return SSL_read((SSL *)s, b, n); }
static int ls_ssl_shutdown(void *s) { return SSL_shutdown((SSL *)s); }
static void *ls_malloc(size_t n) { return malloc(n); }
static void  ls_free(void *p) { free(p); }

#define LS_AF_INET          AF_INET
#define LS_SOCK_STREAM      SOCK_STREAM
#define LS_SOCK_DGRAM       SOCK_DGRAM
#define LS_IPPROTO_IP       IPPROTO_IP
#define LS_IPPROTO_TCP      IPPROTO_TCP
#define LS_IPPROTO_UDP      IPPROTO_UDP
#define LS_SOL_SOCKET       SOL_SOCKET
#define LS_SO_REUSEADDR     SO_REUSEADDR
#define LS_SO_REUSEPORT     SO_REUSEPORT
#define LS_SO_ERROR         SO_ERROR
#define LS_SO_SNDBUF        SO_SNDBUF
#define LS_SO_RCVTIMEO      SO_RCVTIMEO
#define LS_SO_SNDTIMEO      SO_SNDTIMEO
#define LS_TCP_NODELAY      1
#define LS_IP_MULTICAST_TTL IP_MULTICAST_TTL
#define LS_IP_ADD_MEMBERSHIP IP_ADD_MEMBERSHIP
#define LS_POLLIN           POLLIN
#define LS_POLLOUT          POLLOUT
#define LS_EINPROGRESS      EINPROGRESS
#define LS_EINTR            EINTR
#define LS_MSG_NOSIGNAL     0
#define LS_SOCKADDR_IN      struct sockaddr_in
#define LS_POLLFD           struct pollfd
#define LS_TIMEVAL          struct timeval
#define LS_IP_MREQ          struct ip_mreq
static void ls_fill_sockaddr_in(LS_SOCKADDR_IN *sa, uint32_t ip_be, uint16_t port_host) {
 memset(sa, 0, sizeof(*sa));
 sa->sin_family = AF_INET;
 sa->sin_port = htons(port_host);
 sa->sin_addr.s_addr = ip_be;
}
static uint32_t ls_sockaddr_ip(const LS_SOCKADDR_IN *sa) { return sa->sin_addr.s_addr; }
static void ls_fill_mreq(LS_IP_MREQ *mr, uint32_t mcast_be) {
 mr->imr_multiaddr.s_addr = mcast_be;
 mr->imr_interface.s_addr = 0u;
}

#else /* Camera freestanding Linux 4.9 aarch64 */
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern int  *r5_ap_posix_errno(void);
extern int   r5_native_fsys_open(const char *, uint32_t, uint64_t *);
extern int   r5_native_fsys_read(uint64_t, void *, uint64_t, uint64_t *);
extern int   r5_native_fsys_write(uint64_t, const void *, uint64_t);
extern int   r5_native_fsys_close(uint64_t);
extern int   r5_native_fsys_find_first(const char *, void *);
extern int   r5_native_fsys_find_next(void *);
extern int   r5_native_fsys_remove(const char *);
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void  r5_native_menu_insert(void *, const void *, const void *);
extern void  r5_native_row_insert(void *, const void *, const void *);
extern void            r5_ui_native_model_lock(void *);
extern void            r5_ui_native_model_unlock(void *);
extern const uint8_t  *r5_ls_native_pb_ci0_ptr(void);
extern const uint8_t  *r5_ls_native_pb_ci1_ptr(void);
extern const uint32_t *r5_ls_native_pb_tag_ptr(void);
extern uint64_t        r5_ls_native_pb_send_fn(void *, void *);
extern uint64_t        r5_ls_native_pb_send1_still(void *, void *);
extern uint64_t        r5_ls_native_pb_send1_movie(void *, void *);
extern uint64_t        r5_ls_native_pb_send1_autorev(void *, void *);
extern uint64_t        r5_ls_native_pb_send1_pseudo(void *, void *);
extern uint64_t        r5_ls_native_pb_play_fn_menu(void *, void *);

/* Exact Linux 4.9 aarch64 UAPI constants */
#define LS_AF_INET           2
#define LS_AF_NETLINK        16
#define LS_AF_BLUETOOTH      31
#define LS_SOCK_STREAM       1
#define LS_SOCK_DGRAM        2
#define LS_SOCK_RAW          3
#define LS_IPPROTO_IP        0
#define LS_IPPROTO_TCP       6
#define LS_IPPROTO_UDP       17
#define LS_NETLINK_GENERIC   16
#define LS_BTPROTO_HCI       1
#define LS_SOL_SOCKET        1
#define LS_SO_REUSEADDR      2
#define LS_SO_ERROR          4
#define LS_SO_SNDBUF         7
#define LS_SO_REUSEPORT      15
#define LS_SO_RCVTIMEO       20
#define LS_SO_SNDTIMEO       21
#define LS_TCP_NODELAY       1
#define LS_IP_MULTICAST_TTL  33
#define LS_IP_ADD_MEMBERSHIP 35
#define LS_F_GETFL           3
#define LS_F_SETFL           4
#define LS_O_NONBLOCK        0x800
#define LS_POLLIN            1
#define LS_POLLOUT           4
#define LS_EINPROGRESS       115
#define LS_EINTR             4
#define LS_MSG_NOSIGNAL      0x4000

struct ls_sockaddr_in {
 uint16_t sin_family;
 uint16_t sin_port;
 uint32_t sin_addr;
 uint8_t  sin_zero[8];
};
struct ls_pollfd {
 int32_t fd;
 int16_t events;
 int16_t revents;
};
struct ls_timeval {
 int64_t tv_sec;
 int64_t tv_usec;
};
struct ls_ip_mreq {
 uint32_t imr_multiaddr;
 uint32_t imr_interface;
};
#define LS_SOCKADDR_IN struct ls_sockaddr_in
#define LS_POLLFD      struct ls_pollfd
#define LS_TIMEVAL     struct ls_timeval
#define LS_IP_MREQ     struct ls_ip_mreq

struct ls_posix_api {
 uint32_t resolved;
 int  (*socket)(int, int, int);
 int  (*setsockopt)(int, int, int, const void *, uint32_t);
 int  (*getsockopt)(int, int, int, void *, uint32_t *);
 int  (*bind)(int, const void *, uint32_t);
 int  (*connect)(int, const void *, uint32_t);
 long (*sendto)(int, const void *, size_t, int, const void *, uint32_t);
 long (*recvfrom)(int, void *, size_t, int, void *, uint32_t *);
 long (*send)(int, const void *, size_t, int);
 long (*recv)(int, void *, size_t, int);
 int  (*poll)(void *, unsigned long, int);
 int  (*fcntl)(int, int, ...);
 int  (*ioctl)(int, unsigned long, ...);
 int  (*open)(const char *, int, ...);
 long (*read)(int, void *, size_t);
 int  (*close)(int);
 void *(*malloc)(size_t);
 void  (*free)(void *);
 int  (*clock_gettime)(int, void *);
 int  (*nanosleep)(const void *, void *);
 /* OpenSSL 3.0 (libssl.so.3) */
 const void *(*TLS_client_method)(void);
 void *(*SSL_CTX_new)(const void *);
 void  (*SSL_CTX_free)(void *);
 void  (*SSL_CTX_set_verify)(void *, int, void *);
 void *(*SSL_new)(void *);
 void  (*SSL_free)(void *);
 int   (*SSL_set_fd)(void *, int);
 int   (*SSL_connect)(void *);
 int   (*SSL_write)(void *, const void *, int);
 int   (*SSL_read)(void *, void *, int);
 int   (*SSL_shutdown)(void *);
 int   (*Fsys_Stat)(const char *, void *);
};
static struct ls_posix_api g_api;
_Static_assert(sizeof(struct ls_posix_api) == 8u + 31u * sizeof(void *), "ls_api_layout");

static int ls_resolve_api(void) {
 if (__atomic_load_n(&g_api.resolved, __ATOMIC_ACQUIRE)) return 0;
 static const char k_syms[] =
  "socket\0setsockopt\0getsockopt\0bind\0connect\0"
  "sendto\0recvfrom\0send\0recv\0poll\0"
  "fcntl\0ioctl\0open\0read\0close\0"
  "malloc\0free\0clock_gettime\0nanosleep\0"
  "TLS_client_method\0SSL_CTX_new\0SSL_CTX_free\0SSL_CTX_set_verify\0"
  "SSL_new\0SSL_free\0SSL_set_fd\0SSL_connect\0SSL_write\0SSL_read\0SSL_shutdown\0"
  "Fsys_Stat\0";
 void **ptrs = (void **)&g_api.socket;
 const char *p = k_syms;
 for (unsigned i = 0; i < 31u; i++) {
  ptrs[i] = r5_stage411_dlsym(0, p);
  while (*p) p++;
  p++;
 }
 if (!g_api.socket || !g_api.setsockopt || !g_api.getsockopt || !g_api.bind ||
     !g_api.connect || !g_api.sendto || !g_api.recvfrom || !g_api.send ||
     !g_api.recv || !g_api.poll || !g_api.close || !g_api.malloc || !g_api.free) return -1;
 __atomic_store_n(&g_api.resolved, 1u, __ATOMIC_RELEASE);
 return 0;
}

static int ls_errno(void) { int *e = r5_ap_posix_errno(); return e ? *e : 0; }
#define ls_socket(d,t,p)          g_api.socket((d),(t),(p))
#define ls_setsockopt(f,l,o,v,sz) g_api.setsockopt((f),(l),(o),(v),(sz))
#define ls_getsockopt(f,l,o,v,sz) g_api.getsockopt((f),(l),(o),(v),(sz))
#define ls_bind(f,a,sz)           g_api.bind((f),(a),(sz))
#define ls_connect(f,a,sz)        g_api.connect((f),(a),(sz))
#define ls_sendto(f,b,n,fl,a,sz)  g_api.sendto((f),(b),(n),(fl),(a),(sz))
#define ls_recvfrom(f,b,n,fl,a,s) g_api.recvfrom((f),(b),(n),(fl),(a),(s))
#define ls_send(f,b,n,fl)         g_api.send((f),(b),(n),(fl))
#define ls_recv(f,b,n,fl)         g_api.recv((f),(b),(n),(fl))
#define ls_poll(fds,nf,tm)        g_api.poll((fds),(nf),(tm))
#define ls_close(f)               g_api.close((f))
static int ls_set_nonblock(int fd, int nb) {
 if (!g_api.fcntl) return -1;
 int fl = g_api.fcntl(fd, LS_F_GETFL, 0);
 if (fl < 0) return -1;
 return g_api.fcntl(fd, LS_F_SETFL, nb ? (fl | LS_O_NONBLOCK) : (fl & ~LS_O_NONBLOCK));
}
static int ls_tls_ready(void) {
 void *const *ptrs = (void *const *)&g_api.TLS_client_method;
 for (unsigned i = 0; i < 11u; i++) if (!ptrs[i]) return 0;
 return 1;
}
static void *ls_ssl_ctx_new(void) {
 void *ctx = g_api.SSL_CTX_new(g_api.TLS_client_method());
 if (ctx) g_api.SSL_CTX_set_verify(ctx, 0, 0);
 return ctx;
}
#define ls_ssl_ctx_free(c)  g_api.SSL_CTX_free((c))
#define ls_ssl_new(c)       g_api.SSL_new((c))
#define ls_ssl_free(s)      g_api.SSL_free((s))
#define ls_ssl_set_fd(s,f)  g_api.SSL_set_fd((s),(f))
#define ls_ssl_connect(s)   g_api.SSL_connect((s))
#define ls_ssl_write(s,b,n) g_api.SSL_write((s),(b),(n))
#define ls_ssl_read(s,b,n)  g_api.SSL_read((s),(b),(n))
#define ls_ssl_shutdown(s)  g_api.SSL_shutdown((s))
static void *ls_malloc(size_t n) { return g_api.malloc ? g_api.malloc(n) : 0; }
static void  ls_free(void *p) { if (g_api.free && p) g_api.free(p); }

static void ls_fill_sockaddr_in(LS_SOCKADDR_IN *sa, uint32_t ip_be, uint16_t port_host) {
 uint8_t *p = (uint8_t *)sa;
 for (unsigned i = 0; i < sizeof(*sa); i++) p[i] = 0;
 sa->sin_family = LS_AF_INET;
 sa->sin_port = (uint16_t)((port_host >> 8) | ((port_host & 0xffu) << 8));
 sa->sin_addr = ip_be;
}
static uint32_t ls_sockaddr_ip(const LS_SOCKADDR_IN *sa) { return sa->sin_addr; }
static void ls_fill_mreq(LS_IP_MREQ *mr, uint32_t mcast_be) {
 mr->imr_multiaddr = mcast_be;
 mr->imr_interface = 0u;
}
#endif /* R5_LOCALSEND_HOST_TEST */

/* ---------------- Tiny Freestanding String / Formatting Helpers ---------------- */
static size_t ls_strlen(const char *s) { size_t n = 0; while (s && s[n]) n++; return n; }
static void ls_zero(void *p, size_t n) { uint8_t *b = (uint8_t *)p; for (size_t i = 0; i < n; i++) b[i] = 0; }
static void ls_copy(void *d, const void *s, size_t n) {
 uint8_t *a = (uint8_t *)d; const uint8_t *b = (const uint8_t *)s;
 for (size_t i = 0; i < n; i++) a[i] = b[i];
}
static void ls_strlcpy(char *dst, const char *src, size_t cap) {
 if (!cap) return;
 size_t i = 0;
 while (src && src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
 dst[i] = 0;
}
static int ls_streq(const char *a, const char *b) {
 if (!a || !b) return 0;
 while (*a && *b) { if (*a != *b) return 0; a++; b++; }
 return *a == *b;
}
static int ls_strnieq(const char *a, const char *b, size_t n) {
 for (size_t i = 0; i < n; i++) {
  char ca = a[i], cb = b[i];
  if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
  if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
  if (ca != cb) return 0;
  if (!ca) return 1;
 }
 return 1;
}
static void ls_append_str(char *buf, size_t cap, size_t *pos, const char *s) {
 if (!buf || !pos || !s) return;
 while (*s && *pos + 1u < cap) buf[(*pos)++] = *s++;
 if (*pos < cap) buf[*pos] = 0;
}
static void ls_append_char(char *buf, size_t cap, size_t *pos, char c) {
 if (!buf || !pos || *pos + 1u >= cap) return;
 buf[(*pos)++] = c;
 buf[*pos] = 0;
}
static void ls_append_u64(char *buf, size_t cap, size_t *pos, uint64_t v) {
 char tmp[24]; unsigned n = 0;
 if (!v) tmp[n++] = '0';
 while (v && n < sizeof(tmp)) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
 while (n) ls_append_char(buf, cap, pos, tmp[--n]);
}
#ifndef R5_LOCALSEND_HOST_TEST
static void ls_append_hex32(char *buf, size_t cap, size_t *pos, uint32_t v) {
 static const char hx[] = "0123456789abcdef";
 for (int i = 7; i >= 0; i--) ls_append_char(buf, cap, pos, hx[(v >> (i * 4)) & 15u]);
}
#endif
static void ls_append_json_str(char *buf, size_t cap, size_t *pos, const char *s) {
 ls_append_char(buf, cap, pos, '"');
 for (; s && *s; s++) {
  uint8_t c = (uint8_t)*s;
  if (c == '"' || c == '\\') { ls_append_char(buf, cap, pos, '\\'); ls_append_char(buf, cap, pos, (char)c); }
  else if (c >= 0x20u) ls_append_char(buf, cap, pos, (char)c);
 }
 ls_append_char(buf, cap, pos, '"');
}

static uint32_t ls_make_ipv4_be(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
 /* Network byte order in memory is [a, b, c, d]. On little-endian uint32 that is a|(b<<8)|(c<<16)|(d<<24). */
 return (uint32_t)a | ((uint32_t)b << 8) | ((uint32_t)c << 16) | ((uint32_t)d << 24);
}
void r5_ls_ipv4_to_str(uint32_t ip_be, char out[20]) {
 size_t pos = 0;
 out[0] = 0;
 for (unsigned i = 0; i < 4u; i++) {
  if (i) ls_append_char(out, 20, &pos, '.');
  ls_append_u64(out, 20, &pos, (ip_be >> (i * 8u)) & 0xffu);
 }
}
int r5_ls_str_to_ipv4(const char *s, uint32_t *ip_be_out) {
 if (!s || !ip_be_out) return -1;
 uint8_t oct[4] = {0, 0, 0, 0};
 const char *p = s;
 for (unsigned i = 0; i < 4u; i++) {
  if (*p < '0' || *p > '9') return -1;
  uint32_t v = 0;
  while (*p >= '0' && *p <= '9') {
   v = v * 10u + (uint32_t)(*p - '0');
   if (v > 255u) return -1;
   p++;
  }
  oct[i] = (uint8_t)v;
  if (i < 3u) { if (*p != '.') return -1; p++; }
 }
 if (*p != 0 && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return -1;
 *ip_be_out = ls_make_ipv4_be(oct[0], oct[1], oct[2], oct[3]);
 return 0;
}

static int ls_hex_val(char c) {
 if (c >= '0' && c <= '9') return c - '0';
 if (c >= 'a' && c <= 'f') return c - 'a' + 10;
 if (c >= 'A' && c <= 'F') return c - 'A' + 10;
 return -1;
}
static int ls_ip_usable(uint32_t ip_be) {
 uint8_t a = (uint8_t)(ip_be & 0xffu);
 if (!ip_be || ip_be == 0xffffffffu) return 0;
 if (a == 0u || a == 127u || a >= 224u) return 0;
 return 1;
}
static void ls_push_unique_ip(uint32_t *arr, unsigned *cnt, unsigned cap, uint32_t ip_be) {
 if (!ls_ip_usable(ip_be) || *cnt >= cap) return;
 for (unsigned i = 0; i < *cnt; i++) if (arr[i] == ip_be) return;
 arr[(*cnt)++] = ip_be;
}

/* Parse Linux /proc/net/route: "Iface\tDest\tGateway\tFlags..." -> default gateway IPv4s */
unsigned r5_ls_parse_proc_route(const char *text, uint32_t *ips_be, unsigned cap) {
 unsigned cnt = 0;
 if (!text || !ips_be || !cap) return 0;
 const char *p = text;
 /* Skip header line */
 while (*p && *p != '\n') p++;
 if (*p == '\n') p++;
 while (*p && cnt < cap) {
  const char *eol = p;
  while (*eol && *eol != '\n') eol++;
  /* Col 0: iface, Col 1: dest hex(8), Col 2: gw hex(8) */
  const char *c = p;
  while (c < eol && *c != '\t' && *c != ' ') c++;
  while (c < eol && (*c == '\t' || *c == ' ')) c++;
  const char *dest = c;
  while (c < eol && *c != '\t' && *c != ' ') c++;
  size_t dlen = (size_t)(c - dest);
  while (c < eol && (*c == '\t' || *c == ' ')) c++;
  const char *gw = c;
  while (c < eol && *c != '\t' && *c != ' ') c++;
  size_t glen = (size_t)(c - gw);
  if (dlen == 8u && glen == 8u) {
   uint32_t dv = 0, gv = 0; int ok = 1;
   for (unsigned i = 0; i < 8u; i++) {
    int dh = ls_hex_val(dest[i]), gh = ls_hex_val(gw[i]);
    if (dh < 0 || gh < 0) { ok = 0; break; }
    dv = (dv << 4) | (uint32_t)dh;
    gv = (gv << 4) | (uint32_t)gh;
   }
   /* Linux prints little-endian u32 in hex, so uint32 value IS network byte order! */
   if (ok && dv == 0u && gv != 0u) ls_push_unique_ip(ips_be, &cnt, cap, gv);
  }
  p = *eol ? eol + 1 : eol;
 }
 return cnt;
}

/* Parse Linux /proc/net/arp: "IP  HWtype  Flags  HWaddr  Mask  Device" -> reachable neighbor IPs */
unsigned r5_ls_parse_proc_arp(const char *text, uint32_t *ips_be, unsigned cap) {
 unsigned cnt = 0;
 if (!text || !ips_be || !cap) return 0;
 const char *p = text;
 while (*p && *p != '\n') p++;
 if (*p == '\n') p++;
 while (*p && cnt < cap) {
  const char *eol = p;
  while (*eol && *eol != '\n') eol++;
  const char *c = p;
  const char *ip_s = c;
  while (c < eol && *c != ' ' && *c != '\t') c++;
  while (c < eol && (*c == ' ' || *c == '\t')) c++;
  /* Skip HWtype */
  while (c < eol && *c != ' ' && *c != '\t') c++;
  while (c < eol && (*c == ' ' || *c == '\t')) c++;
  /* Flags (e.g. 0x2 = complete, 0x0 = incomplete) */
  const char *fl = c;
  while (c < eol && *c != ' ' && *c != '\t') c++;
  size_t fllen = (size_t)(c - fl);
  while (c < eol && (*c == ' ' || *c == '\t')) c++;
  /* HWaddr */
  const char *mac = c;
  int complete = (fllen >= 3u && fl[0] == '0' && (fl[1] == 'x' || fl[1] == 'X') && fl[2] != '0');
  int nonzero_mac = (eol - mac >= 17 && !ls_strnieq(mac, "00:00:00:00:00:00", 17));
  uint32_t ip_be = 0;
  if (complete && nonzero_mac && !r5_ls_str_to_ipv4(ip_s, &ip_be)) {
   ls_push_unique_ip(ips_be, &cnt, cap, ip_be);
  }
  p = *eol ? eol + 1 : eol;
 }
 return cnt;
}

/* Parse Sony in-place XMP Star Rating (verified against libmpr.so SetXmpRating & real HIF):
 *   Element form:   <xmp:Rating>3</xmp:Rating>  (optional whitespace / space-padding)
 *   Attribute form: xmp:Rating="3" or xmp:Rating='3'
 * Returns: 1..5 if starred, 0 if explicitly rated 0 / rejected (-1), -1 if absent. */
int r5_ls_parse_xmp_rating(const uint8_t *buf, size_t len) {
 if (!buf || len < 14u) return -1;
 size_t limit = len - 12u;
 for (size_t i = 0; i <= limit; i++) {
  if (buf[i] != 'x') continue;
  if (buf[i + 1] != 'm' || buf[i + 2] != 'p' || buf[i + 3] != ':' ||
      buf[i + 4] != 'R' || buf[i + 5] != 'a' || buf[i + 6] != 't' ||
      buf[i + 7] != 'i' || buf[i + 8] != 'n' || buf[i + 9] != 'g')
   continue;
  size_t p = i + 10u;
  /* Element form: <xmp:Rating>N</xmp:Rating> */
  if (i > 0u && buf[i - 1u] == '<' && p < len && buf[p] == '>') {
   p++;
   while (p < len && (buf[p] == ' ' || buf[p] == '\t' || buf[p] == '\r' || buf[p] == '\n')) p++;
   if (p >= len) return -1;
   int val = -1;
   if (buf[p] == '-' && p + 1u < len && buf[p + 1u] >= '0' && buf[p + 1u] <= '9') {
    val = 0; p += 2u;
   } else if (buf[p] >= '0' && buf[p] <= '5') {
    val = (int)(buf[p] - '0'); p++;
   }
   if (val >= 0) {
    while (p < len && (buf[p] == ' ' || buf[p] == '\t' || buf[p] == '\r' || buf[p] == '\n')) p++;
    if (p < len && buf[p] == '<') return val;
   }
   continue;
  }
  /* Attribute form: xmp:Rating="N" or xmp:Rating='N' */
  while (p < len && (buf[p] == ' ' || buf[p] == '\t' || buf[p] == '\r' || buf[p] == '\n')) p++;
  if (p < len && buf[p] == '=') {
   p++;
   while (p < len && (buf[p] == ' ' || buf[p] == '\t' || buf[p] == '\r' || buf[p] == '\n')) p++;
   if (p < len && (buf[p] == '"' || buf[p] == '\'')) {
    uint8_t q = buf[p++];
    while (p < len && (buf[p] == ' ' || buf[p] == '\t')) p++;
    if (p >= len) return -1;
    int val = -1;
    if (buf[p] == '-' && p + 1u < len && buf[p + 1u] >= '0' && buf[p + 1u] <= '9') {
     val = 0; p += 2u;
    } else if (buf[p] >= '0' && buf[p] <= '5') {
     val = (int)(buf[p] - '0'); p++;
    }
    if (val >= 0) {
     while (p < len && (buf[p] == ' ' || buf[p] == '\t')) p++;
     if (p < len && buf[p] == q) return val;
    }
   }
  }
 }
 return -1;
}

size_t r5_ls_url_encode(const char *in, char *out, size_t cap) {
 static const char hx[] = "0123456789ABCDEF";
 size_t pos = 0;
 if (!out || !cap) return 0;
 out[0] = 0;
 for (; in && *in; in++) {
  uint8_t c = (uint8_t)*in;
  int safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
             (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
  if (safe) {
   ls_append_char(out, cap, &pos, (char)c);
  } else {
   if (pos + 3u >= cap) break;
   out[pos++] = '%';
   out[pos++] = hx[c >> 4];
   out[pos++] = hx[c & 15u];
   out[pos] = 0;
  }
 }
 return pos;
}

/* ---------------- Tiny Bounds-Checked JSON Helpers ---------------- */
static const char *ls_skip_ws(const char *p) {
 while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
 return p;
}
static const char *ls_find_json_key_in(const char *begin, const char *end, const char *key) {
 size_t klen = ls_strlen(key);
 int depth = 0;
 const char *p = begin;
 while (p < end && *p) {
  if (*p == '{') { depth++; p++; continue; }
  if (*p == '}') { depth--; if (depth < 0) break; p++; continue; }
  if (*p == '"') {
   const char *s = ++p;
   while (p < end && *p && *p != '"') { if (*p == '\\' && p + 1 < end) p += 2; else p++; }
   size_t slen = (size_t)(p - s);
   if (p < end && *p == '"') p++;
   const char *q = ls_skip_ws(p);
   if (depth <= 1 && q < end && *q == ':') {
    if (slen == klen && ls_strnieq(s, key, klen)) {
     /* Exact case match */
     int eq = 1;
     for (size_t i = 0; i < klen; i++) if (s[i] != key[i]) { eq = 0; break; }
     if (eq) return ls_skip_ws(q + 1);
    }
   }
   continue;
  }
  p++;
 }
 return 0;
}
static int ls_parse_json_string_val(const char *val, char *out, size_t cap) {
 if (!val || *val != '"' || !out || !cap) return -1;
 const char *p = val + 1;
 size_t pos = 0;
 out[0] = 0;
 while (*p && *p != '"') {
  char c = *p++;
  if (c == '\\' && *p) {
   char e = *p++;
   if (e == 'n') c = '\n';
   else if (e == 'r') c = '\r';
   else if (e == 't') c = '\t';
   else c = e;
  }
  if (pos + 1u < cap) out[pos++] = c;
 }
 out[pos] = 0;
 return (*p == '"') ? 0 : -1;
}
int r5_ls_json_get_str(const char *json, const char *key, char *out, size_t cap) {
 if (!json || !key) return -1;
 const char *val = ls_find_json_key_in(json, json + ls_strlen(json), key);
 return ls_parse_json_string_val(val, out, cap);
}
int r5_ls_json_get_u32(const char *json, const char *key, uint32_t *out) {
 if (!json || !key || !out) return -1;
 const char *val = ls_find_json_key_in(json, json + ls_strlen(json), key);
 if (!val || *val < '0' || *val > '9') return -1;
 uint32_t v = 0;
 while (*val >= '0' && *val <= '9') { v = v * 10u + (uint32_t)(*val - '0'); val++; }
 *out = v;
 return 0;
}
int r5_ls_json_get_file_token(const char *json, const char *file_id, char *out, size_t cap) {
 if (!json || !file_id || !out || !cap) return -1;
 const char *fobj = ls_find_json_key_in(json, json + ls_strlen(json), "files");
 if (!fobj || *fobj != '{') return -1;
 /* Locate matching '}' for files object */
 int depth = 0;
 const char *p = fobj;
 while (*p) {
  if (*p == '"') {
   p++;
   while (*p && *p != '"') { if (*p == '\\' && p[1]) p += 2; else p++; }
   if (*p == '"') p++;
   continue;
  }
  if (*p == '{') depth++;
  else if (*p == '}') { depth--; if (depth == 0) { p++; break; } }
  p++;
 }
 const char *val = ls_find_json_key_in(fobj, p, file_id);
 return ls_parse_json_string_val(val, out, cap);
}

#define R5_LS_OWN_FINGERPRINT "a7rv-440-localsend"

size_t r5_ls_build_announce_json(char *out, size_t cap, int include_announce) {
 size_t pos = 0;
 out[0] = 0;
 ls_append_str(out, cap, &pos,
  "{\"alias\":\"Sony A7R V\",\"version\":\"2.1\",\"deviceModel\":\"ILCE-7RM5\","
  "\"deviceType\":\"headless\",\"fingerprint\":\"" R5_LS_OWN_FINGERPRINT "\","
  "\"port\":53317,\"protocol\":\"http\",\"download\":false");
 if (include_announce) ls_append_str(out, cap, &pos, ",\"announce\":true");
 ls_append_char(out, cap, &pos, '}');
 return pos;
}

size_t r5_ls_build_prepare_json(const struct r5_ls_file_desc *files, unsigned count,
                                char *out, size_t cap) {
 size_t pos = 0;
 out[0] = 0;
 ls_append_str(out, cap, &pos, "{\"info\":");
 char info[256];
 (void)r5_ls_build_announce_json(info, sizeof(info), 0);
 ls_append_str(out, cap, &pos, info);
 ls_append_str(out, cap, &pos, ",\"files\":{");
 for (unsigned i = 0; i < count; i++) {
  if (i) ls_append_char(out, cap, &pos, ',');
  ls_append_json_str(out, cap, &pos, files[i].id);
  ls_append_str(out, cap, &pos, ":{\"id\":");
  ls_append_json_str(out, cap, &pos, files[i].id);
  ls_append_str(out, cap, &pos, ",\"fileName\":");
  ls_append_json_str(out, cap, &pos, files[i].name);
  ls_append_str(out, cap, &pos, ",\"size\":");
  ls_append_u64(out, cap, &pos, files[i].size);
  ls_append_str(out, cap, &pos, ",\"fileType\":");
  ls_append_json_str(out, cap, &pos, files[i].mime[0] ? files[i].mime : "application/octet-stream");
  ls_append_char(out, cap, &pos, '}');
 }
 ls_append_str(out, cap, &pos, "}}");
 return pos;
}

/* ---------------- TCP + OpenSSL 3.0 Transport Helpers ---------------- */
struct ls_conn {
 int   fd;
 void *ctx;
 void *ssl;
};

static void ls_conn_close(struct ls_conn *c) {
 if (!c) return;
 if (c->ssl) { (void)ls_ssl_shutdown(c->ssl); ls_ssl_free(c->ssl); c->ssl = 0; }
 if (c->ctx) { ls_ssl_ctx_free(c->ctx); c->ctx = 0; }
 if (c->fd >= 0) { (void)ls_close(c->fd); c->fd = -1; }
}

static int ls_conn_set_timeout(int fd, int timeout_ms) {
 LS_TIMEVAL tv;
 tv.tv_sec = timeout_ms / 1000;
 tv.tv_usec = (timeout_ms % 1000) * 1000;
 (void)ls_setsockopt(fd, LS_SOL_SOCKET, LS_SO_RCVTIMEO, &tv, (uint32_t)sizeof(tv));
 (void)ls_setsockopt(fd, LS_SOL_SOCKET, LS_SO_SNDTIMEO, &tv, (uint32_t)sizeof(tv));
 return 0;
}

static int ls_conn_open(struct ls_conn *c, uint32_t ip_be, uint16_t port,
                        int use_https, int connect_ms, int io_ms) {
 c->fd = -1; c->ctx = 0; c->ssl = 0;
 if (use_https && !ls_tls_ready()) return R5_LS_ERR_TLS;
 int fd = ls_socket(LS_AF_INET, LS_SOCK_STREAM, LS_IPPROTO_TCP);
 if (fd < 0) return R5_LS_ERR_CONNECT;
 (void)ls_set_nonblock(fd, 1);
 LS_SOCKADDR_IN sa;
 ls_fill_sockaddr_in(&sa, ip_be, port);
 int rc = ls_connect(fd, &sa, (uint32_t)sizeof(sa));
 if (rc < 0) {
  if (ls_errno() != LS_EINPROGRESS) { (void)ls_close(fd); return R5_LS_ERR_CONNECT; }
  LS_POLLFD pfd;
  pfd.fd = fd; pfd.events = LS_POLLOUT; pfd.revents = 0;
  int pr = ls_poll(&pfd, 1, connect_ms);
  if (pr <= 0) { (void)ls_close(fd); return R5_LS_ERR_CONNECT; }
  int soerr = 0; uint32_t sl = (uint32_t)sizeof(soerr);
  if (ls_getsockopt(fd, LS_SOL_SOCKET, LS_SO_ERROR, &soerr, &sl) < 0 || soerr != 0) {
   (void)ls_close(fd); return R5_LS_ERR_CONNECT;
  }
 }
 (void)ls_set_nonblock(fd, 0);
 ls_conn_set_timeout(fd, io_ms);
 {
  int one = 1, sbuf = 524288;
  (void)ls_setsockopt(fd, LS_IPPROTO_TCP, LS_TCP_NODELAY, &one, (uint32_t)sizeof(one));
  (void)ls_setsockopt(fd, LS_SOL_SOCKET, LS_SO_SNDBUF, &sbuf, (uint32_t)sizeof(sbuf));
 }
 c->fd = fd;
 if (use_https) {
  c->ctx = ls_ssl_ctx_new();
  if (!c->ctx) { ls_conn_close(c); return R5_LS_ERR_TLS; }
  c->ssl = ls_ssl_new(c->ctx);
  if (!c->ssl) { ls_conn_close(c); return R5_LS_ERR_TLS; }
  if (ls_ssl_set_fd(c->ssl, fd) != 1 || ls_ssl_connect(c->ssl) != 1) {
   ls_conn_close(c); return R5_LS_ERR_TLS;
  }
 }
 return R5_LS_OK;
}

static int ls_conn_write_all(struct ls_conn *c, const void *buf, size_t len) {
 const uint8_t *p = (const uint8_t *)buf;
 size_t done = 0;
 while (done < len) {
  long w;
  if (c->ssl) {
   int chunk = (len - done > 65536u) ? 65536 : (int)(len - done);
   w = (long)ls_ssl_write(c->ssl, p + done, chunk);
  } else {
   w = ls_send(c->fd, p + done, len - done, LS_MSG_NOSIGNAL);
   if (w < 0 && ls_errno() == LS_EINTR) continue;
  }
  if (w <= 0) return R5_LS_ERR_IO;
  done += (size_t)w;
 }
 return R5_LS_OK;
}

static long ls_conn_read_some(struct ls_conn *c, void *buf, size_t cap) {
 for (;;) {
  long r = c->ssl ? (long)ls_ssl_read(c->ssl, buf, (int)cap) : ls_recv(c->fd, buf, cap, 0);
  if (r < 0 && !c->ssl && ls_errno() == LS_EINTR) continue;
  return r;
 }
}

/* Read HTTP/1.1 response header + body (handles Content-Length, chunked, or EOF) */
static int ls_http_read_response(struct ls_conn *c, int *status_out,
                                 char *body_out, size_t body_cap) {
 char raw[2048];
 size_t used = 0;
 char *hdr_end = 0;
 *status_out = 0;
 if (body_out && body_cap) body_out[0] = 0;
 while (used + 1u < sizeof(raw)) {
  long r = ls_conn_read_some(c, raw + used, sizeof(raw) - 1u - used);
  if (r <= 0) break;
  used += (size_t)r;
  raw[used] = 0;
  for (size_t i = 0; i + 4u <= used; i++) {
   if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
    hdr_end = raw + i + 4u; break;
   }
  }
  if (hdr_end) break;
 }
 if (!hdr_end) return R5_LS_ERR_HTTP;
 /* Parse "HTTP/1.x NNN" */
 const char *sp = raw;
 while (sp < hdr_end && *sp != ' ') sp++;
 while (sp < hdr_end && *sp == ' ') sp++;
 int code = 0;
 for (unsigned i = 0; i < 3u && sp + i < hdr_end && sp[i] >= '0' && sp[i] <= '9'; i++)
  code = code * 10 + (sp[i] - '0');
 *status_out = code;
 /* Check Content-Length and Transfer-Encoding: chunked */
 int has_cl = 0, chunked = 0;
 size_t clen = 0;
 for (char *ln = raw; ln < hdr_end; ) {
  char *e = ln;
  while (e < hdr_end && *e != '\n') e++;
  if ((size_t)(e - ln) >= 15u && ls_strnieq(ln, "content-length:", 15u)) {
   const char *v = ln + 15u;
   while (v < e && (*v == ' ' || *v == '\t')) v++;
   clen = 0;
   while (v < e && *v >= '0' && *v <= '9') { clen = clen * 10u + (size_t)(*v - '0'); v++; }
   has_cl = 1;
  } else if ((size_t)(e - ln) >= 18u && ls_strnieq(ln, "transfer-encoding:", 18u)) {
   for (const char *v = ln + 18u; v + 7u <= e; v++) {
    if (ls_strnieq(v, "chunked", 7u)) { chunked = 1; break; }
   }
  }
  ln = (e < hdr_end) ? e + 1 : hdr_end;
 }
 if (!body_out || !body_cap || code == 204) return R5_LS_OK;
 size_t body_have = used - (size_t)(hdr_end - raw);
 size_t target = has_cl ? clen : (body_cap - 1u);
 if (target >= body_cap) target = body_cap - 1u;
 char stack_tmp[2048];
 char *tmp = stack_tmp;
 size_t tmp_cap = sizeof(stack_tmp);
 int tmp_heap = 0;
 if (body_cap > 1536u) {
  size_t want = body_cap + 512u;
  char *hb = (char *)ls_malloc(want);
  if (hb) { tmp = hb; tmp_cap = want; tmp_heap = 1; }
 }
 size_t tlen = body_have < tmp_cap - 1u ? body_have : tmp_cap - 1u;
 ls_copy(tmp, hdr_end, tlen);
 tmp[tlen] = 0;
 while (tlen + 1u < tmp_cap) {
  if (has_cl && tlen >= clen) break;
  if (chunked && tlen >= 5u && tmp[tlen - 5] == '0' && tmp[tlen - 4] == '\r' && tmp[tlen - 3] == '\n') break;
  long r = ls_conn_read_some(c, tmp + tlen, tmp_cap - 1u - tlen);
  if (r <= 0) break;
  tlen += (size_t)r;
  tmp[tlen] = 0;
 }
 if (!chunked) {
  size_t cp = tlen < target ? tlen : target;
  ls_copy(body_out, tmp, cp);
  body_out[cp] = 0;
 } else {
  /* Decode simple HTTP/1.1 chunked body into body_out */
  size_t pos = 0, outp = 0;
  while (pos < tlen && outp + 1u < body_cap) {
   size_t csz = 0; int any = 0;
   while (pos < tlen) {
    int hv = ls_hex_val(tmp[pos]);
    if (hv < 0) break;
    csz = (csz << 4) | (size_t)hv; any = 1; pos++;
   }
   while (pos < tlen && tmp[pos] != '\n') pos++;
   if (pos < tlen && tmp[pos] == '\n') pos++;
   if (!any || csz == 0) break;
   size_t avail = tlen - pos;
   if (csz > avail) csz = avail;
   size_t cp = (outp + csz < body_cap) ? csz : (body_cap - 1u - outp);
   ls_copy(body_out + outp, tmp + pos, cp);
   outp += cp;
   pos += csz;
   if (pos + 2u <= tlen && tmp[pos] == '\r' && tmp[pos + 1] == '\n') pos += 2u;
  }
  body_out[outp] = 0;
 }
 if (tmp_heap) ls_free(tmp);
 return R5_LS_OK;
}

static int ls_http_json_req(uint32_t ip_be, uint16_t port, int use_https,
                            const char *method, const char *path,
                            const char *req_body, int connect_ms, int io_ms,
                            int *status_out, char *resp_body, size_t resp_cap) {
 struct ls_conn c;
 int rc = ls_conn_open(&c, ip_be, port, use_https, connect_ms, io_ms);
 if (rc != R5_LS_OK) return rc;
 char host[20];
 r5_ls_ipv4_to_str(ip_be, host);
 size_t blen = req_body ? ls_strlen(req_body) : 0;
 char hdr[512]; size_t hpos = 0; hdr[0] = 0;
 ls_append_str(hdr, sizeof(hdr), &hpos, method);
 ls_append_char(hdr, sizeof(hdr), &hpos, ' ');
 ls_append_str(hdr, sizeof(hdr), &hpos, path);
 ls_append_str(hdr, sizeof(hdr), &hpos, " HTTP/1.1\r\nHost: ");
 ls_append_str(hdr, sizeof(hdr), &hpos, host);
 ls_append_char(hdr, sizeof(hdr), &hpos, ':');
 ls_append_u64(hdr, sizeof(hdr), &hpos, port);
 ls_append_str(hdr, sizeof(hdr), &hpos, "\r\nConnection: close\r\n");
 if (req_body) {
  ls_append_str(hdr, sizeof(hdr), &hpos, "Content-Type: application/json\r\nContent-Length: ");
  ls_append_u64(hdr, sizeof(hdr), &hpos, blen);
  ls_append_str(hdr, sizeof(hdr), &hpos, "\r\n");
 }
 ls_append_str(hdr, sizeof(hdr), &hpos, "\r\n");
 rc = ls_conn_write_all(&c, hdr, hpos);
 if (rc == R5_LS_OK && blen) rc = ls_conn_write_all(&c, req_body, blen);
 if (rc == R5_LS_OK) rc = ls_http_read_response(&c, status_out, resp_body, resp_cap);
 ls_conn_close(&c);
 return rc;
}

/* ---------------- LocalSend v2.1 Peer Probe & Discovery ---------------- */
int r5_ls_probe_peer(uint32_t ip_be, uint16_t port, int try_https_first,
                     int timeout_ms, struct r5_ls_peer *out) {
 if (!out || !ip_be) return R5_LS_ERR_NO_PEER;
 ls_zero(out, sizeof(*out));
 if (!port) port = R5_LS_PORT_DEFAULT;
 char ann[256];
 (void)r5_ls_build_announce_json(ann, sizeof(ann), 0);
 int protos[2];
 protos[0] = try_https_first ? 1 : 0;
 protos[1] = try_https_first ? 0 : 1;
 for (unsigned pi = 0; pi < 2u; pi++) {
  int https = protos[pi];
  if (https && !ls_tls_ready()) continue;
  int st = 0; char resp[1024]; resp[0] = 0;
  int rc = ls_http_json_req(ip_be, port, https, "POST", "/api/localsend/v2/register",
                            ann, timeout_ms, timeout_ms, &st, resp, sizeof(resp));
  if (rc == R5_LS_ERR_CONNECT) return R5_LS_ERR_CONNECT; /* TCP unreachable; no need to retry other proto */
  if (rc != R5_LS_OK || st != 200) {
   rc = ls_http_json_req(ip_be, port, https, "GET", "/api/localsend/v2/info",
                         0, timeout_ms, timeout_ms, &st, resp, sizeof(resp));
  }
  if (rc == R5_LS_OK && st == 200) {
   char fp[68]; fp[0] = 0;
   (void)r5_ls_json_get_str(resp, "fingerprint", fp, sizeof(fp));
   if (ls_streq(fp, R5_LS_OWN_FINGERPRINT)) continue;
   out->ip_be = ip_be;
   out->port = port;
   out->https = (uint8_t)https;
   out->valid = 1u;
   r5_ls_ipv4_to_str(ip_be, out->ip_str);
   if (r5_ls_json_get_str(resp, "alias", out->alias, sizeof(out->alias)) != 0 || !out->alias[0])
    ls_strlcpy(out->alias, out->ip_str, sizeof(out->alias));
   ls_strlcpy(out->fingerprint, fp, sizeof(out->fingerprint));
   return R5_LS_OK;
  }
 }
 return R5_LS_ERR_NO_PEER;
}

int r5_ls_discover_peer(const uint32_t *extra_ips_be, unsigned extra_count,
                        uint16_t port, int udp_wait_ms, struct r5_ls_peer *out) {
 if (!out) return R5_LS_ERR_NO_PEER;
 ls_zero(out, sizeof(*out));
 if (!port) port = R5_LS_PORT_DEFAULT;

 /* Phase 1: Try cached / gateway / ARP candidates directly first (instant on iPhone Hotspot / Camera SoftAP!) */
 for (unsigned i = 0; i < extra_count; i++) {
  if (!extra_ips_be[i]) continue;
  if (r5_ls_probe_peer(extra_ips_be[i], port, 1, 900, out) == R5_LS_OK) return R5_LS_OK;
 }

 /* Phase 2: UDP Multicast 224.0.0.167:53317 announce + listen (standard LocalSend LAN discovery) */
 if (udp_wait_ms > 0) {
  int ufd = ls_socket(LS_AF_INET, LS_SOCK_DGRAM, LS_IPPROTO_UDP);
  if (ufd >= 0) {
   int one = 1;
   (void)ls_setsockopt(ufd, LS_SOL_SOCKET, LS_SO_REUSEADDR, &one, (uint32_t)sizeof(one));
   (void)ls_setsockopt(ufd, LS_SOL_SOCKET, LS_SO_REUSEPORT, &one, (uint32_t)sizeof(one));
   LS_SOCKADDR_IN bind_sa;
   ls_fill_sockaddr_in(&bind_sa, 0u, port);
   if (ls_bind(ufd, &bind_sa, (uint32_t)sizeof(bind_sa)) < 0) {
    ls_fill_sockaddr_in(&bind_sa, 0u, 0u);
    (void)ls_bind(ufd, &bind_sa, (uint32_t)sizeof(bind_sa));
   }
   uint32_t mcast_be = ls_make_ipv4_be(224, 0, 0, 167);
   LS_IP_MREQ mreq;
   ls_fill_mreq(&mreq, mcast_be);
   (void)ls_setsockopt(ufd, LS_IPPROTO_IP, LS_IP_ADD_MEMBERSHIP, &mreq, (uint32_t)sizeof(mreq));
   uint8_t ttl = 2u;
   (void)ls_setsockopt(ufd, LS_IPPROTO_IP, LS_IP_MULTICAST_TTL, &ttl, 1u);

   char ann[256];
   size_t alen = r5_ls_build_announce_json(ann, sizeof(ann), 1);
   LS_SOCKADDR_IN dst;
   ls_fill_sockaddr_in(&dst, mcast_be, port);
   (void)ls_sendto(ufd, ann, alen, 0, &dst, (uint32_t)sizeof(dst));

   int remain = udp_wait_ms;
   while (remain > 0) {
    int step = remain > 250 ? 250 : remain;
    LS_POLLFD pfd; pfd.fd = ufd; pfd.events = LS_POLLIN; pfd.revents = 0;
    int pr = ls_poll(&pfd, 1, step);
    remain -= step;
    if (pr <= 0) {
     if (remain > 0 && remain <= udp_wait_ms / 2)
      (void)ls_sendto(ufd, ann, alen, 0, &dst, (uint32_t)sizeof(dst));
     continue;
    }
    char rbuf[1024];
    LS_SOCKADDR_IN from; uint32_t flen = (uint32_t)sizeof(from);
    long n = ls_recvfrom(ufd, rbuf, sizeof(rbuf) - 1u, 0, &from, &flen);
    if (n <= 0) continue;
    rbuf[n] = 0;
    char fp[68], proto[16], alias[40];
    fp[0] = proto[0] = alias[0] = 0;
    (void)r5_ls_json_get_str(rbuf, "fingerprint", fp, sizeof(fp));
    if (ls_streq(fp, R5_LS_OWN_FINGERPRINT)) continue;
    if (r5_ls_json_get_str(rbuf, "alias", alias, sizeof(alias)) != 0 || !alias[0]) continue;
    uint32_t pport = port;
    (void)r5_ls_json_get_u32(rbuf, "port", &pport);
    (void)r5_ls_json_get_str(rbuf, "protocol", proto, sizeof(proto));
    uint32_t fip = ls_sockaddr_ip(&from);
    if (!fip) continue;
    out->ip_be = fip;
    out->port = (uint16_t)(pport ? pport : port);
    out->https = (proto[0] == 0 || ls_strnieq(proto, "https", 5u)) ? 1u : 0u;
    out->valid = 1u;
    r5_ls_ipv4_to_str(fip, out->ip_str);
    ls_strlcpy(out->alias, alias, sizeof(out->alias));
    ls_strlcpy(out->fingerprint, fp, sizeof(out->fingerprint));
    (void)ls_close(ufd);
    return R5_LS_OK;
   }
   (void)ls_close(ufd);
  }
 }
 return R5_LS_ERR_NO_PEER;
}

/* ---------------- LocalSend v2.1 Streaming Batch Upload ---------------- */
int r5_ls_send_batch(const struct r5_ls_peer *peer,
                     const struct r5_ls_file_desc *files, unsigned count,
                     const struct r5_ls_reader_ops *ops,
                     uint8_t *chunk_buf, size_t chunk_cap,
                     unsigned *sent_count_out) {
 if (sent_count_out) *sent_count_out = 0;
 if (!peer || !peer->valid || !files || !count || count > R5_LS_MAX_BATCH ||
     !ops || !ops->open || !ops->read || !ops->close || !chunk_buf || chunk_cap < 4096u)
  return R5_LS_ERR_IO;

 /* Step 1: POST /api/localsend/v2/prepare-upload (heap 8 KiB buffers for up to 24 files!) */
 const size_t jcap = 8192u;
 char *req = (char *)ls_malloc(jcap);
 char *resp = (char *)ls_malloc(jcap);
 if (!req || !resp) {
  if (req) ls_free(req);
  if (resp) ls_free(resp);
  return R5_LS_ERR_IO;
 }
 size_t plen = r5_ls_build_prepare_json(files, count, req, jcap);
 if (plen + 1u >= jcap) { ls_free(req); ls_free(resp); return R5_LS_ERR_IO; }
 int st = 0; resp[0] = 0;
 int rc = ls_http_json_req(peer->ip_be, peer->port, peer->https,
                           "POST", "/api/localsend/v2/prepare-upload",
                           req, 3500, 35000, &st, resp, jcap);
 ls_free(req);
 if (rc != R5_LS_OK) { ls_free(resp); return rc; }
 if (st == 204) { ls_free(resp); return R5_LS_OK; }
 if (st == 401) { ls_free(resp); return R5_LS_ERR_PIN; }
 if (st == 403) { ls_free(resp); return R5_LS_ERR_REJECTED; }
 if (st == 409) { ls_free(resp); return R5_LS_ERR_BUSY; }
 if (st != 200) { ls_free(resp); return R5_LS_ERR_HTTP; }

 char sid[128], sid_enc[256];
 if (r5_ls_json_get_str(resp, "sessionId", sid, sizeof(sid)) != 0 || !sid[0]) {
  ls_free(resp);
  return R5_LS_ERR_HTTP;
 }
 (void)r5_ls_url_encode(sid, sid_enc, sizeof(sid_enc));

 /* Step 2: Stream each accepted file in 64 KiB chunks via POST /api/localsend/v2/upload */
 unsigned sent_ok = 0;
 char host[20];
 r5_ls_ipv4_to_str(peer->ip_be, host);

 for (unsigned i = 0; i < count; i++) {
  if (ops->alive && !ops->alive(ops->ctx)) { rc = R5_LS_ERR_CANCELED; break; }
  char tok[128], tok_enc[256];
  if (r5_ls_json_get_file_token(resp, files[i].id, tok, sizeof(tok)) != 0 || !tok[0])
   continue; /* Peer skipped this file */
  (void)r5_ls_url_encode(tok, tok_enc, sizeof(tok_enc));

  uint64_t fh = 0;
  if (ops->open(ops->ctx, files[i].path, &fh) != 0) { rc = R5_LS_ERR_NO_FILE; break; }

  struct ls_conn c;
  rc = ls_conn_open(&c, peer->ip_be, peer->port, peer->https, 5000, 20000);
  if (rc != R5_LS_OK) { (void)ops->close(ops->ctx, fh); break; }

  char hdr[768]; size_t hpos = 0; hdr[0] = 0;
  ls_append_str(hdr, sizeof(hdr), &hpos, "POST /api/localsend/v2/upload?sessionId=");
  ls_append_str(hdr, sizeof(hdr), &hpos, sid_enc);
  ls_append_str(hdr, sizeof(hdr), &hpos, "&fileId=");
  ls_append_str(hdr, sizeof(hdr), &hpos, files[i].id);
  ls_append_str(hdr, sizeof(hdr), &hpos, "&token=");
  ls_append_str(hdr, sizeof(hdr), &hpos, tok_enc);
  ls_append_str(hdr, sizeof(hdr), &hpos, " HTTP/1.1\r\nHost: ");
  ls_append_str(hdr, sizeof(hdr), &hpos, host);
  ls_append_char(hdr, sizeof(hdr), &hpos, ':');
  ls_append_u64(hdr, sizeof(hdr), &hpos, peer->port);
  ls_append_str(hdr, sizeof(hdr), &hpos,
                "\r\nContent-Type: application/octet-stream\r\nConnection: close\r\nContent-Length: ");
  ls_append_u64(hdr, sizeof(hdr), &hpos, files[i].size);
  ls_append_str(hdr, sizeof(hdr), &hpos, "\r\n\r\n");

  rc = ls_conn_write_all(&c, hdr, hpos);
  uint64_t sent_bytes = 0;
  while (rc == R5_LS_OK && sent_bytes < files[i].size) {
   if (ops->alive && !ops->alive(ops->ctx)) { rc = R5_LS_ERR_CANCELED; break; }
   uint64_t rem = files[i].size - sent_bytes;
   uint64_t want = rem > (uint64_t)chunk_cap ? (uint64_t)chunk_cap : rem;
   uint64_t got = 0;
   if (ops->read(ops->ctx, fh, chunk_buf, want, &got) != 0 || got == 0) {
    rc = R5_LS_ERR_IO; break;
   }
   rc = ls_conn_write_all(&c, chunk_buf, (size_t)got);
   if (rc != R5_LS_OK) break;
   sent_bytes += got;
   if (ops->progress) ops->progress(ops->ctx, i, count, sent_bytes, files[i].size);
  }
  (void)ops->close(ops->ctx, fh);

  if (rc == R5_LS_OK) {
   int ust = 0; char uresp[256];
   rc = ls_http_read_response(&c, &ust, uresp, sizeof(uresp));
   if (rc == R5_LS_OK && ust != 200) rc = R5_LS_ERR_HTTP;
  }
  ls_conn_close(&c);
  if (rc != R5_LS_OK) break;
  sent_ok++;
  if (sent_count_out) *sent_count_out = sent_ok;
 }
 ls_free(resp);
 return rc;
}

/* ============================================================================
 * Camera-Only Menu (MID 0x649), Persistence, SD Scanner, Worker & AirDrop Probe
 * ============================================================================ */
#ifndef R5_LOCALSEND_HOST_TEST

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define CAS(p, e, v) __atomic_compare_exchange_n((p), (e), (v), 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)

#define LS_CFG_FILE      "LSENDCFG.BIN"
#define LS_CFG_PENDING   "LSENDCFG.NEW"
#define LS_CFG_MAGIC     0x444e534cu /* "LSND" */
#define LS_CFG_VER_V2    2u
#define LS_CFG_SIZE      16u
#define LS_CHUNK_BYTES   262144u
#define LS_AUTOQ_CAP     8u
#define LS_STAR_SCAN_CAP 512u
#define LS_STAR_MAX_DIRS 4u

static void ls_format_fid(char id[8], unsigned idx) {
 size_t pos = 0; id[0] = 0;
 ls_append_char(id, 8u, &pos, 'f');
 ls_append_u64(id, 8u, &pos, idx);
}

static uint32_t ls_get32_le(const uint8_t *p) {
 return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t ls_get64_le(const uint8_t *p) {
 return (uint64_t)ls_get32_le(p) | ((uint64_t)ls_get32_le(p + 4) << 32);
}
static void ls_put32_le(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t ls_crc32(const uint8_t *p, size_t n) {
 uint32_t c = ~0u;
 for (size_t i = 0; i < n; i++) {
  c ^= p[i];
  for (unsigned b = 0; b < 8u; b++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
 }
 return ~c;
}

/* Lock-free state */
static uint32_t g_mode;         /* 0..4 persistent mode (R5_LS_ROW_OFF..R5_LS_ROW_AUTO_JPG) */
static uint32_t g_cfg_dirty;
static uint32_t g_boot_done;
static uint32_t g_thread_started;
static uint32_t g_pending_cmd;  /* 0=none, 5..11=one-shot action row */
static uint32_t g_busy;
static uint32_t g_ok_total;
static uint32_t g_media[2];
static uint32_t g_wake_seq;
static uint32_t g_revision;
static uint32_t g_gui_revision;

/* Double-buffered lock-free UTF-8 status string for UI menu help text */
static char     g_status_buf[2][96];
static uint32_t g_status_idx;
static uint32_t g_status_custom;

/* Double-buffered Playback content view cache & trigger-time snapshot */
struct ls_pb_ref {
 char     dir[12];
 char     stem[32];
 uint32_t is_movie;
 uint32_t valid;
};
static struct ls_pb_ref g_pb_view[2];
static uint32_t         g_pb_view_idx;
static struct ls_pb_ref g_pb_snap[2];
static uint32_t         g_pb_snap_idx;

/* Ring queue for Auto-Send newly captured files (producer: UHDR thread, consumer: LS thread) */
struct ls_auto_item {
 char     path[64];
 char     name[32];
 uint64_t size;
 uint32_t ready;
};
static struct ls_auto_item g_autoq[LS_AUTOQ_CAP];
static uint32_t g_autoq_wr, g_autoq_rd;

static struct r5_ls_peer g_cached_peer;

static void ls_set_status(const char *msg) {
 uint32_t next = LOAD(&g_status_idx) ^ 1u;
 ls_strlcpy(g_status_buf[next], msg, sizeof(g_status_buf[0]));
 STORE(&g_status_idx, next);
 STORE(&g_status_custom, 1u);
 __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
}

void r5_localsend_wake(void) { r5_futex_wake_word(&g_wake_seq); }
int  r5_localsend_auto_enabled(void) { return LOAD(&g_mode) == R5_LS_ROW_AUTO_JPG; }

static void ls_spawn_thread_if_needed(void);

/* ---------------- Live Playback Content Reader & Fn Hooks ---------------- */
static void ls_sanitize_pb_field(const char *src, char *dst, size_t cap, int strip_ext) {
 size_t n = 0;
 if (!dst || !cap) return;
 dst[0] = 0;
 if (!src) return;
 while (src[n] && n + 1u < cap) {
  uint8_t c = (uint8_t)src[n];
  if (c < 0x21u || c > 0x7eu || c == '/' || c == '\\') break;
  dst[n++] = (char)c;
 }
 dst[n] = 0;
 if (strip_ext && n >= 5u && dst[n - 4u] == '.') {
  const char *e = dst + n - 3u;
  if (ls_strnieq(e, "JPG", 3u) || ls_strnieq(e, "ARW", 3u) ||
      ls_strnieq(e, "HIF", 3u) || ls_strnieq(e, "MP4", 3u)) {
   dst[n - 4u] = 0;
  }
 }
}

void r5_localsend_on_playback_view(const char *dir, const char *stem, uint32_t is_movie) {
 if (!stem || (uint8_t)stem[0] < 0x21u) return;
 char sdir[12], sstem[32];
 ls_sanitize_pb_field(dir, sdir, sizeof(sdir), 0);
 ls_sanitize_pb_field(stem, sstem, sizeof(sstem), 1);
 if (ls_strlen(sstem) < 4u) return;
 uint32_t cur = LOAD(&g_pb_view_idx) & 1u;
 if (g_pb_view[cur].valid &&
     g_pb_view[cur].is_movie == (is_movie ? 1u : 0u) &&
     ls_streq(g_pb_view[cur].dir, sdir) &&
     ls_streq(g_pb_view[cur].stem, sstem))
  return;
 uint32_t nxt = cur ^ 1u;
 ls_strlcpy(g_pb_view[nxt].dir, sdir, sizeof(g_pb_view[nxt].dir));
 ls_strlcpy(g_pb_view[nxt].stem, sstem, sizeof(g_pb_view[nxt].stem));
 g_pb_view[nxt].is_movie = is_movie ? 1u : 0u;
 g_pb_view[nxt].valid = 1u;
 STORE(&g_pb_view_idx, nxt);
}

static void ls_snapshot_current_playback(void) {
 struct ls_pb_ref tmp;
 ls_zero(&tmp, sizeof(tmp));
 /* 1. Primary: read live Sony Playback content_info_t under native model lock (works in DISP=NoInfo!) */
 uint64_t lock[4] = {0, 0, 0, 0};
 r5_ui_native_model_lock(lock);
 const uint32_t *tp = r5_ls_native_pb_tag_ptr();
 uint32_t tag = tp ? *tp : 0u;
 const uint8_t *ci = (tag == 1u) ? r5_ls_native_pb_ci1_ptr() : r5_ls_native_pb_ci0_ptr();
 if (ci) {
  ls_sanitize_pb_field((const char *)(ci + 0xfbu), tmp.dir, sizeof(tmp.dir), 0);
  ls_sanitize_pb_field((const char *)(ci + 0x104u), tmp.stem, sizeof(tmp.stem), 1);
  tmp.is_movie = (ls_get32_le(ci) != 0u) ? 1u : 0u;
  if (ls_strlen(tmp.stem) >= 4u) tmp.valid = 1u;
 }
 r5_ui_native_model_unlock(lock);
 /* 2. Fallback: last seen view cached via r5_uhdr_playback_badge_id */
 if (!tmp.valid) {
  uint32_t vi = LOAD(&g_pb_view_idx) & 1u;
  if (g_pb_view[vi].valid) tmp = g_pb_view[vi];
 }
 uint32_t nxt = (LOAD(&g_pb_snap_idx) ^ 1u) & 1u;
 g_pb_snap[nxt] = tmp;
 STORE(&g_pb_snap_idx, nxt);
}

static uint64_t ls_pb_trigger_action(uint32_t mode) {
 uint32_t cmd = R5_LS_ROW_SEND_CUR_JPG;
 if (mode == R5_LS_ROW_PBFN_CUR_RAWJPG) cmd = R5_LS_ROW_SEND_CUR_RAWJPG;
 else if (mode == R5_LS_ROW_PBFN_STAR_JPG) cmd = R5_LS_ROW_SEND_STAR_JPG;

 if (LOAD(&g_busy) || LOAD(&g_pending_cmd) != 0u) {
  ls_set_status("正在执行传输任务，请稍候...");
  return 1u;
 }
 if (cmd == R5_LS_ROW_SEND_CUR_JPG || cmd == R5_LS_ROW_SEND_CUR_RAWJPG)
  ls_snapshot_current_playback();
 STORE(&g_pending_cmd, cmd);
 ls_set_status(cmd == R5_LS_ROW_SEND_STAR_JPG
               ? "回放Fn: 正在扫描1-5星标星照片..."
               : "回放Fn: 正在发送当前回放文件...");
 ls_spawn_thread_if_needed();
 __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
 r5_localsend_wake();
 return 1u;
}

uint64_t r5_localsend_pb_send_fn_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_send_fn(self, ev);
 return ls_pb_trigger_action(mode);
}
uint64_t r5_localsend_pb_send1_still_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_send1_still(self, ev);
 return ls_pb_trigger_action(mode);
}
uint64_t r5_localsend_pb_send1_movie_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_send1_movie(self, ev);
 return ls_pb_trigger_action(mode);
}
uint64_t r5_localsend_pb_send1_autorev_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_send1_autorev(self, ev);
 return ls_pb_trigger_action(mode);
}
uint64_t r5_localsend_pb_send1_pseudo_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_send1_pseudo(self, ev);
 return ls_pb_trigger_action(mode);
}
uint64_t r5_localsend_pb_play_fn_menu_hook(void *self, void *ev) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX)
  return r5_ls_native_pb_play_fn_menu(self, ev);
 return ls_pb_trigger_action(mode);
}
uint32_t r5_localsend_pb_try_intercept(void) {
 uint32_t mode = LOAD(&g_mode);
 if (mode == R5_LS_ROW_OFF || mode > R5_LS_MODE_MAX) return 0u;
 (void)ls_pb_trigger_action(mode);
 return 1u;
}
__asm__(
 ".text\n"
 ".balign 4\n"
 ".global r5_localsend_rep_send1_tramp\n"
 ".type r5_localsend_rep_send1_tramp, %function\n"
 "r5_localsend_rep_send1_tramp:\n"
 "  bl r5_localsend_pb_try_intercept\n"
 "  cbnz w0, .Lr5_ls_rep_done\n"
 "  mov x0, x19\n"
 "  b r5_ls_native_rep_send1_continue\n"
 ".Lr5_ls_rep_done:\n"
 "  b r5_ls_native_rep_send1_done\n"
 ".size r5_localsend_rep_send1_tramp, .-r5_localsend_rep_send1_tramp\n"
);

/* ---------------- Native Menu (MID 0x649) ---------------- */
struct ls_pair { uint64_t key; const void *pointer; };
unsigned char r5_localsend_menu_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char g_ls_rows[R5_LOCALSEND_ROW_COUNT][0x80] __attribute__((aligned(8)));
static struct ls_pair g_ls_menu_pair, g_ls_row_pairs[R5_LOCALSEND_ROW_COUNT];
static unsigned g_ls_menu_init;

static void putptr_d(unsigned char *d, unsigned off, const void *v) {
 uintptr_t x = (uintptr_t)v;
 for (unsigned i = 0; i < sizeof(x); i++) d[off + i] = (unsigned char)(x >> (8 * i));
}
static unsigned ls_ret_yes(void) { return 1; }
static unsigned ls_ret_no(void) { return 0; }

static unsigned ls_menu_selected(void) {
 uint32_t cmd = LOAD(&g_pending_cmd);
 if (cmd > R5_LS_MODE_MAX && cmd < R5_LOCALSEND_ROW_COUNT) return cmd;
 uint32_t m = LOAD(&g_mode);
 return (m <= R5_LS_MODE_MAX) ? m : R5_LS_ROW_OFF;
}
static void ls_menu_stage(unsigned raw) { (void)raw; }
static int ls_menu_commit(unsigned alias) {
 unsigned n = alias;
 if (n >= R5_LOCALSEND_ROW_FIRST && n < R5_LOCALSEND_ROW_FIRST + R5_LOCALSEND_ROW_COUNT)
  n -= R5_LOCALSEND_ROW_FIRST;
 if (n >= R5_LOCALSEND_ROW_COUNT) return -1;
 if (n <= R5_LS_MODE_MAX) {
  STORE(&g_mode, n);
  STORE(&g_cfg_dirty, 1u);
  STORE(&g_pending_cmd, 0u);
  if (n == R5_LS_ROW_OFF) {
   STORE(&g_status_custom, 0u);
  } else if (n == R5_LS_ROW_PBFN_CUR_JPG) {
   ls_set_status("已开启: 回放按Fn直发当前图(JPG)到LocalSend");
  } else if (n == R5_LS_ROW_PBFN_CUR_RAWJPG) {
   ls_set_status("已开启: 回放按Fn直发当前图(RAW+JPG)");
  } else if (n == R5_LS_ROW_PBFN_STAR_JPG) {
   ls_set_status("已开启: 回放按Fn一键发1-5星标星照片(JPG)");
  } else {
   ls_set_status("已开启: 边拍边传JPG + 回放按Fn发当前图");
   ls_spawn_thread_if_needed();
  }
  __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
  r5_session_wake();
  r5_localsend_wake();
  return 0;
 }
 /* Rows 5..11: one-shot async action (preserves saved mode 0..4!) */
 if (LOAD(&g_busy)) {
  ls_set_status("正在执行传输任务，请稍候...");
  return 0;
 }
 if (n == R5_LS_ROW_SEND_CUR_JPG || n == R5_LS_ROW_SEND_CUR_RAWJPG)
  ls_snapshot_current_playback();
 STORE(&g_pending_cmd, n);
 ls_set_status(n == R5_LS_ROW_AIRDROP_PROBE ? "正在运行AirDrop/Wi-Fi硬件探针..."
             : n == R5_LS_ROW_SEND_STAR_JPG ? "正在扫描1-5星标星照片..."
                                            : "正在准备无线快传...");
 ls_spawn_thread_if_needed();
 __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
 r5_localsend_wake();
 return 0;
}

static void ls_menu_init(void) {
 if (LOAD(&g_ls_menu_init)) return;
 unsigned char *d = r5_localsend_menu_descriptor;
 ls_copy(d, r5_native_menu_template, 0xc0);
 ls_put32_le(d + 0x00, R5_LOCALSEND_TITLE_RESOURCE);
 ls_put32_le(d + 0x04, ~0u); ls_put32_le(d + 0x08, ~0u);
 ls_put32_le(d + 0x0c, R5_LOCALSEND_HELP_RESOURCE); ls_put32_le(d + 0x10, ~0u);
 ls_put32_le(d + 0x18, 0x20000001u); ls_put32_le(d + 0x1c, 0x20000001u);
 ls_put32_le(d + 0x20, 0x2edu); ls_put32_le(d + 0x24, 0x0d4u);
 ls_put32_le(d + 0x54, R5_LOCALSEND_ROW_COUNT);
 putptr_d(d, 0x58, g_ls_rows);
 ls_put32_le(d + 0x60, R5_LOCALSEND_ICON_ID);
 ls_put32_le(d + 0x64, 0x39fcu);
 putptr_d(d, 0x70, (const void *)ls_ret_yes);
 putptr_d(d, 0x78, (const void *)ls_menu_selected);
 putptr_d(d, 0x80, (const void *)ls_menu_stage);
 putptr_d(d, 0x88, (const void *)ls_menu_commit);
 putptr_d(d, 0x90, 0); putptr_d(d, 0x98, 0); putptr_d(d, 0xa0, 0);
 putptr_d(d, 0xa8, (const void *)ls_ret_no);
 putptr_d(d, 0xb0, 0);
 g_ls_menu_pair.key = R5_LOCALSEND_MENU_ID;
 g_ls_menu_pair.pointer = d;
 for (unsigned n = 0; n < R5_LOCALSEND_ROW_COUNT; n++) {
  unsigned char *r = g_ls_rows[n];
  ls_copy(r, r5_native_row_template, 0x80);
  ls_put32_le(r + 0x00, R5_LOCALSEND_ROW_FIRST + n);
  ls_put32_le(r + 0x04, R5_LOCALSEND_ROW_FIRST + n);
  ls_put32_le(r + 0x08, R5_LOCALSEND_NAME_RESOURCE + n);
  ls_put32_le(r + 0x0c, ~0u);
  ls_put32_le(r + 0x10, R5_LOCALSEND_HELP_RESOURCE);
  ls_put32_le(r + 0x14, ~0u);
  ls_put32_le(r + 0x18, 0x4cfu);
  ls_put32_le(r + 0x20, ~0u); ls_put32_le(r + 0x24, ~0u);
  ls_put32_le(r + 0x28, ~0u); ls_put32_le(r + 0x2c, ~0u);
  ls_put32_le(r + 0x34, n); ls_put32_le(r + 0x38, 0x39fcu);
  r[0x6c] = 0x36; r[0x6d] = 0; r[0x6e] = 0x36; r[0x6f] = 0;
  r[0x74] = 0x86; r[0x75] = 0x10; r[0x76] = 0x12; r[0x77] = 0;
  r[0x78] = 0x4f; r[0x79] = 0; ls_put32_le(r + 0x7c, 0);
  g_ls_row_pairs[n].key = R5_LOCALSEND_ROW_FIRST + n;
  g_ls_row_pairs[n].pointer = r;
 }
 STORE(&g_ls_menu_init, 1u);
}

void r5_localsend_menu_register_extra(void *m) {
 ls_menu_init();
 r5_native_menu_insert(m, &g_ls_menu_pair, &g_ls_menu_pair + 1);
}
void r5_localsend_rows_register_extra(void *m) {
 ls_menu_init();
 r5_native_row_insert(m, g_ls_row_pairs, g_ls_row_pairs + R5_LOCALSEND_ROW_COUNT);
}
unsigned r5_localsend_menu_row_available(unsigned id) {
 return (id - R5_LOCALSEND_ROW_FIRST) < R5_LOCALSEND_ROW_COUNT ? 1u : 0u;
}
unsigned r5_localsend_menu_gui_changed(void) {
 uint32_t rev = LOAD(&g_revision);
 if (rev != g_gui_revision) { g_gui_revision = rev; return 1u; }
 return 0u;
}
const char *r5_localsend_menu_text(unsigned id) {
 if (id == R5_LOCALSEND_TITLE_RESOURCE) return "LocalSend 无线快传";
 if (id == R5_LOCALSEND_HELP_RESOURCE) {
  if (LOAD(&g_status_custom)) return g_status_buf[LOAD(&g_status_idx) & 1u];
  switch (LOAD(&g_mode)) {
  case R5_LS_ROW_PBFN_CUR_JPG:    return "回放按Fn直发当前图(JPG) | 手机/电脑开LocalSend";
  case R5_LS_ROW_PBFN_CUR_RAWJPG: return "回放按Fn直发当前图(RAW+JPG) | 支持双卡分开存";
  case R5_LS_ROW_PBFN_STAR_JPG:   return "回放按Fn批量发1-5星标星图(最多24张JPG)";
  case R5_LS_ROW_AUTO_JPG:        return "边拍边传待机 + 回放按Fn发当前图(端口53317)";
  default:                        return "回放按Fn可直发当前图或标星图，免App直传LocalSend";
  }
 }
 unsigned n = id - R5_LOCALSEND_NAME_RESOURCE;
 switch (n) {
 case R5_LS_ROW_OFF:              return "关闭";
 case R5_LS_ROW_PBFN_CUR_JPG:     return "回放Fn: 发当前图 (JPG)";
 case R5_LS_ROW_PBFN_CUR_RAWJPG:  return "回放Fn: 发当前图 (RAW+JPG)";
 case R5_LS_ROW_PBFN_STAR_JPG:    return "回放Fn: 发标星图 (1-5星)";
 case R5_LS_ROW_AUTO_JPG:         return "边拍边传 (JPG) + 回放Fn";
 case R5_LS_ROW_SEND_CUR_JPG:     return "立即发: 当前回放图 (JPG)";
 case R5_LS_ROW_SEND_CUR_RAWJPG:  return "立即发: 当前回放图 (RAW+JPG)";
 case R5_LS_ROW_SEND_STAR_JPG:    return "立即发: 所有标星图 (1-5星)";
 case R5_LS_ROW_SEND_LAST1_JPG:   return "立即发: 最新1张 (JPG)";
 case R5_LS_ROW_SEND_LAST5_JPG:   return "立即发: 最近5张 (JPG)";
 case R5_LS_ROW_SEND_LAST1_MP4:   return "立即发: 最新视频 (MP4)";
 case R5_LS_ROW_AIRDROP_PROBE:    return "AirDrop/Wi-Fi 硬件探针";
 default: return 0;
 }
}

void r5_localsend_media(uint32_t slot, uint32_t status, uint32_t drive) {
 if (slot >= 2u) return;
 if (status == 0x31u && (LOAD(&g_media[slot]) & 0x100u)) return;
 STORE(&g_media[slot], (!status && drive >= 'A' && drive <= 'Z') ? (0x100u | drive) : 0u);
}

void r5_localsend_notify_new_file(char drv, const char *full_path, const char *name, uint64_t size) {
 (void)drv;
 if (!r5_localsend_auto_enabled() || !full_path || !name || size < 1024u) return;
 uint32_t wr = LOAD(&g_autoq_wr);
 uint32_t rd = LOAD(&g_autoq_rd);
 if (wr - rd >= LS_AUTOQ_CAP) return;
 struct ls_auto_item *it = &g_autoq[wr % LS_AUTOQ_CAP];
 ls_strlcpy(it->path, full_path, sizeof(it->path));
 ls_strlcpy(it->name, name, sizeof(it->name));
 it->size = size;
 STORE(&it->ready, 1u);
 STORE(&g_autoq_wr, wr + 1u);
 ls_spawn_thread_if_needed();
 r5_localsend_wake();
}

/* ---------------- eMMC Config Persistence (LSENDCFG.BIN) ---------------- */
static int ls_cfg_io(int save, uint32_t *mode_io) {
 struct r5_lut_directory dir;
 struct r5_lut_directory_api api;
 uint8_t *scratch = 0;
 ls_zero(&dir, sizeof(dir));
 if (ls_resolve_api() || !g_api.malloc || !g_api.free) return -1;
 scratch = g_api.malloc(65537u);
 if (!scratch) return -1;
 int rc = r5_native_lut_directory_api_init(&api);
 if (!rc) rc = r5_lut_directory_acquire(&dir, &api, scratch, 65537u);
 g_api.free(scratch);
 if (rc) { if (dir.phase == 2) (void)r5_lut_directory_release(&dir); return -1; }
 if (!save) {
  uint8_t buf[LS_CFG_SIZE]; size_t got = 0; uintptr_t h = 0;
  rc = r5_lut_directory_read_open(&dir, LS_CFG_FILE, &h);
  if (!rc) {
   rc = r5_lut_directory_read(&dir, h, buf, sizeof(buf), &got);
   if (r5_lut_directory_close(&dir, h)) rc = -1;
  }
  if (!rc && got == LS_CFG_SIZE &&
      ls_get32_le(buf + 0) == LS_CFG_MAGIC &&
      ls_get32_le(buf + 12) == ls_crc32(buf, 12u)) {
   uint32_t ver = ls_get32_le(buf + 4);
   uint32_t m = ls_get32_le(buf + 8);
   if (ver == LS_CFG_VER_V2) {
    *mode_io = (m <= R5_LS_MODE_MAX) ? m : 0u;
   } else if (ver == 1u) {
    *mode_io = (m == 1u) ? R5_LS_ROW_AUTO_JPG : 0u;
   } else {
    *mode_io = 0u; rc = -1;
   }
  } else {
   *mode_io = 0u; rc = -1;
  }
 } else {
  uint8_t buf[LS_CFG_SIZE]; uintptr_t h = 0; size_t written = 0;
  ls_put32_le(buf + 0, LS_CFG_MAGIC);
  ls_put32_le(buf + 4, LS_CFG_VER_V2);
  ls_put32_le(buf + 8, (*mode_io <= R5_LS_MODE_MAX) ? *mode_io : 0u);
  ls_put32_le(buf + 12, ls_crc32(buf, 12u));
  (void)r5_lut_directory_unlink(&dir, LS_CFG_PENDING);
  rc = r5_lut_directory_create(&dir, LS_CFG_PENDING, &h);
  if (!rc) {
   rc = r5_lut_directory_write(&dir, h, buf, sizeof(buf), &written);
   if (!rc && written != sizeof(buf)) rc = -1;
   if (!rc) rc = r5_lut_directory_sync(&dir, h);
   if (r5_lut_directory_close(&dir, h)) rc = -1;
   if (!rc) rc = r5_lut_directory_rename(&dir, LS_CFG_PENDING, LS_CFG_FILE);
   if (rc) (void)r5_lut_directory_unlink(&dir, LS_CFG_PENDING);
  }
 }
 if (r5_lut_directory_release(&dir)) rc = -1;
 return rc;
}

void r5_localsend_service(void) {
 if (!LOAD(&g_boot_done) || !r5_session_current()) return;
 if (LOAD(&g_cfg_dirty)) {
  uint32_t m = LOAD(&g_mode);
  if (!ls_cfg_io(1, &m)) STORE(&g_cfg_dirty, 0u);
 }
}

/* ---------------- Storage Card File & Log Helpers ---------------- */
static void ls_build_path(char *dst, size_t cap, char drv, const char *p1, const char *p2, const char *p3) {
 size_t pos = 0; dst[0] = 0;
 ls_append_char(dst, cap, &pos, drv);
 ls_append_str(dst, cap, &pos, ":/");
 if (p1 && *p1) ls_append_str(dst, cap, &pos, p1);
 if (p2 && *p2) { ls_append_char(dst, cap, &pos, '/'); ls_append_str(dst, cap, &pos, p2); }
 if (p3 && *p3) { ls_append_char(dst, cap, &pos, '/'); ls_append_str(dst, cap, &pos, p3); }
}

static const char *ls_finfo_name(const void *finfo) {
 uintptr_t lo = (uintptr_t)finfo, hi = lo + 4096u;
 uintptr_t np = (uintptr_t)ls_get64_le((const uint8_t *)finfo);
 return (np >= lo && np < hi) ? (const char *)np : 0;
}
static int ls_finfo_is_dir(const void *finfo) {
 return (((const uint8_t *)finfo)[0x26u] & 0x10u) != 0u;
}
static int ls_stat_size(const char *path, uint64_t *sz_out) {
 uint8_t st[64];
 ls_zero(st, sizeof(st));
 if (!g_api.Fsys_Stat || !path || !sz_out || g_api.Fsys_Stat(path, st) != 0) return -1;
 *sz_out = ls_get64_le(st);
 return 0;
}

static unsigned ls_collect_drives(char out[2], uint64_t *finfo) {
 unsigned n = 0;
 out[0] = 0; out[1] = 0;
 for (unsigned s = 0; s < 2u; s++) {
  uint32_t mv = LOAD(&g_media[s]);
  if (mv & 0x100u) {
   char d = (char)(mv & 255u);
   if (d >= 'A' && d <= 'Z' && (n == 0 || out[0] != d) && n < 2u) out[n++] = d;
  }
 }
 /* Live fallback probe (handles CFexpress A / warm wake / post-USB / status==0x31!) */
 if (n < 2u && finfo) {
  static const char k_cands[] = "ABEFCD";
  for (unsigned pass = 0; pass < 2u && n < 2u; pass++) {
   if (pass == 1u && n > 0u) break;
   for (unsigned i = 0; k_cands[i] && n < 2u; i++) {
    char d = k_cands[i];
    if ((n >= 1u && out[0] == d) || (n >= 2u && out[1] == d)) continue;
    char pat[20];
    ls_build_path(pat, sizeof(pat), d, pass == 0u ? "DCIM" : "PRIVATE", "*", 0);
    ls_zero(finfo, 4096u);
    if (!r5_native_fsys_find_first(pat, finfo)) {
     out[n++] = d;
     for (unsigned s = 0; s < 2u; s++) {
      uint32_t mv = LOAD(&g_media[s]);
      if ((mv & 0x100u) && (char)(mv & 255u) == d) break;
      if (!(mv & 0x100u)) { STORE(&g_media[s], 0x100u | (uint32_t)(uint8_t)d); break; }
     }
    }
   }
  }
 }
 return n;
}

static void ls_sd_write_file(char drv, const char *fname, const char *data, size_t len) {
 if (!drv || !fname || !data || !len) return;
 char path[32];
 ls_build_path(path, sizeof(path), drv, fname, 0, 0);
 (void)r5_native_fsys_remove(path);
 uint64_t h = 0;
 if (!r5_native_fsys_open(path, 0x00000016u, &h)) {
  (void)r5_native_fsys_write(h, data, (uint64_t)len);
  (void)r5_native_fsys_close(h);
 }
}

static int ls_read_proc_file(const char *path, char *buf, size_t cap) {
 if (!g_api.open || !g_api.read || !g_api.close || !buf || cap < 2u) return -1;
 int fd = g_api.open(path, 0 /* O_RDONLY */, 0);
 if (fd < 0) return -1;
 size_t used = 0;
 while (used + 1u < cap) {
  long r = g_api.read(fd, buf + used, cap - 1u - used);
  if (r <= 0) break;
  used += (size_t)r;
 }
 (void)g_api.close(fd);
 buf[used] = 0;
 return (int)used;
}

/* Parse Sony Fsys_FindFirst/Next 4096-byte fileinfo struct (verified real-hardware layout:
 * +0x00 = char* filename pointer inside [finfo, finfo+4096), +0x26 & 0x10 = is_dir). */
static int ls_parse_dcf_dir_num(const char *name, uint32_t *num) {
 if (!name || ls_strlen(name) != 8u) return 0;
 if (name[0] < '1' || name[0] > '9' || name[1] < '0' || name[1] > '9' || name[2] < '0' || name[2] > '9') return 0;
 *num = (uint32_t)((name[0] - '0') * 100 + (name[1] - '0') * 10 + (name[2] - '0'));
 return 1;
}
static int ls_has_ext3(const char *name, const char *ext3) {
 size_t n = ls_strlen(name);
 if (n < 5u || name[n - 4u] != '.') return 0;
 return ls_strnieq(name + n - 3u, ext3, 3u);
}
static uint32_t ls_extract_trailing_num(const char *name) {
 size_t n = ls_strlen(name);
 if (n < 5u) return 0;
 size_t dot = n - 4u;
 uint32_t v = 0, mul = 1;
 for (int i = (int)dot - 1; i >= 0 && mul <= 1000000u; i--) {
  if (name[i] < '0' || name[i] > '9') break;
  v += (uint32_t)(name[i] - '0') * mul;
  mul *= 10u;
 }
 return v;
}

/* Collect top-K newest files across ALL ready storage cards (supports dual-slot split RAW/JPG!) */
static unsigned ls_find_newest_dcim_multi(const char *drives, unsigned ndrv, const char *ext3,
                                          uint64_t *finfo, struct r5_ls_file_desc *out,
                                          unsigned want_k, char out_dirs[R5_LS_MAX_BATCH][12]) {
 uint64_t keys[R5_LS_MAX_BATCH];
 unsigned found = 0;
 if (want_k > R5_LS_MAX_BATCH) want_k = R5_LS_MAX_BATCH;
 if (out_dirs) {
  for (unsigned i = 0; i < R5_LS_MAX_BATCH; i++) out_dirs[i][0] = 0;
 }
 for (unsigned di = 0; di < ndrv; di++) {
  char drv = drives[di];
  char pat[32];
  ls_build_path(pat, sizeof(pat), drv, "DCIM", "*", 0);
  ls_zero(finfo, 4096u);
  uint32_t best_dnum = 0; char best_dir[12]; best_dir[0] = 0;
  if (!r5_native_fsys_find_first(pat, finfo)) {
   for (unsigned lim = 0; lim < 256u; lim++) {
    const char *nm = ls_finfo_name(finfo);
    uint32_t dn = 0;
    if (nm && ls_finfo_is_dir(finfo) && ls_parse_dcf_dir_num(nm, &dn) && dn >= best_dnum) {
     best_dnum = dn; ls_strlcpy(best_dir, nm, sizeof(best_dir));
    }
    if (r5_native_fsys_find_next(finfo)) break;
   }
  }
  if (!best_dir[0]) continue;

  ls_build_path(pat, sizeof(pat), drv, "DCIM", best_dir, "*");
  ls_zero(finfo, 4096u);
  if (!r5_native_fsys_find_first(pat, finfo)) {
   for (unsigned lim = 0; lim < 8192u; lim++) {
    const char *nm = ls_finfo_name(finfo);
    if (nm && !ls_finfo_is_dir(finfo) && ls_has_ext3(nm, ext3)) {
     uint32_t num = ls_extract_trailing_num(nm);
     uint64_t skey = ((uint64_t)best_dnum << 32) | (uint64_t)num;
     unsigned pos = found;
     for (unsigned j = 0; j < found; j++) {
      if (skey > keys[j]) { pos = j; break; }
     }
     if (pos < want_k) {
      unsigned move_end = (found < want_k) ? found : (want_k - 1u);
      for (unsigned j = move_end; j > pos; j--) {
       keys[j] = keys[j - 1u];
       out[j] = out[j - 1u];
       if (out_dirs) ls_strlcpy(out_dirs[j], out_dirs[j - 1u], 12u);
      }
      keys[pos] = skey;
      ls_zero(&out[pos], sizeof(out[pos]));
      ls_build_path(out[pos].path, sizeof(out[pos].path), drv, "DCIM", best_dir, nm);
      ls_strlcpy(out[pos].name, nm, sizeof(out[pos].name));
      ls_strlcpy(out[pos].mime, ls_strnieq(ext3, "JPG", 3u) ? "image/jpeg" : "image/x-sony-arw",
                 sizeof(out[pos].mime));
      if (out_dirs) ls_strlcpy(out_dirs[pos], best_dir, 12u);
      if (found < want_k) found++;
     }
    }
    if (r5_native_fsys_find_next(finfo)) break;
   }
  }
 }
 /* Stat only the final selected top-K files (instant O(K) instead of scanning 4000 stats!) */
 unsigned keep = 0;
 for (unsigned i = 0; i < found; i++) {
  uint64_t sz = 0;
  if (!ls_stat_size(out[i].path, &sz) && sz >= 4096u) {
   if (keep != i) {
    out[keep] = out[i];
    if (out_dirs) ls_strlcpy(out_dirs[keep], out_dirs[i], 12u);
   }
   out[keep].size = sz;
   ls_format_fid(out[keep].id, keep);
   keep++;
  }
 }
 return keep;
}

static unsigned ls_find_newest_mp4_multi(const char *drives, unsigned ndrv,
                                         uint64_t *finfo, struct r5_ls_file_desc *out) {
 uint32_t best_num = 0; unsigned found = 0;
 for (unsigned di = 0; di < ndrv; di++) {
  char drv = drives[di];
  char pat[32];
  ls_build_path(pat, sizeof(pat), drv, "PRIVATE", "M4ROOT", "CLIP");
  size_t plen = ls_strlen(pat);
  if (plen + 2u < sizeof(pat)) { pat[plen] = '/'; pat[plen + 1] = '*'; pat[plen + 2] = 0; }
  ls_zero(finfo, 4096u);
  if (!r5_native_fsys_find_first(pat, finfo)) {
   for (unsigned lim = 0; lim < 2048u; lim++) {
    const char *nm = ls_finfo_name(finfo);
    if (nm && !ls_finfo_is_dir(finfo) && ls_has_ext3(nm, "MP4")) {
     uint32_t num = ls_extract_trailing_num(nm);
     if (!found || num >= best_num) {
      best_num = num; found = 1;
      ls_zero(out, sizeof(*out));
      size_t p = 0;
      ls_append_char(out->path, sizeof(out->path), &p, drv);
      ls_append_str(out->path, sizeof(out->path), &p, ":/PRIVATE/M4ROOT/CLIP/");
      ls_append_str(out->path, sizeof(out->path), &p, nm);
      ls_strlcpy(out->name, nm, sizeof(out->name));
      ls_strlcpy(out->mime, "video/mp4", sizeof(out->mime));
      out->id[0] = 'f'; out->id[1] = '0'; out->id[2] = 0;
     }
    }
    if (r5_native_fsys_find_next(finfo)) break;
   }
  }
 }
 if (found) {
  uint64_t sz = 0;
  if (ls_stat_size(out->path, &sz) || sz < 16384u) return 0;
  out->size = sz;
 }
 return found;
}

/* ---------------- Playback Current File Resolver & Starred (1-5) Multi-Slot Scanner ---------------- */
static int ls_parse_dcf_prefix3(const char *s, uint32_t *num_out) {
 if (!s || s[0] < '1' || s[0] > '9' || s[1] < '0' || s[1] > '9' || s[2] < '0' || s[2] > '9') return 0;
 *num_out = (uint32_t)((s[0] - '0') * 100 + (s[1] - '0') * 10 + (s[2] - '0'));
 return 1;
}

static int ls_find_dir_for_dnum(char drv, uint32_t want_dnum, uint64_t *finfo, char out_dir[12]) {
 out_dir[0] = 0;
 char pat[32];
 ls_build_path(pat, sizeof(pat), drv, "DCIM", "*", 0);
 ls_zero(finfo, 4096u);
 uint32_t best_dn = 0;
 if (!r5_native_fsys_find_first(pat, finfo)) {
  for (unsigned lim = 0; lim < 256u; lim++) {
   const char *nm = ls_finfo_name(finfo);
   uint32_t dn = 0;
   if (nm && ls_finfo_is_dir(finfo) && ls_parse_dcf_dir_num(nm, &dn)) {
    if (want_dnum && dn == want_dnum) {
     ls_strlcpy(out_dir, nm, 12u);
     return 1;
    }
    if (!want_dnum && dn >= best_dn) {
     best_dn = dn; ls_strlcpy(out_dir, nm, 12u);
    }
   }
   if (r5_native_fsys_find_next(finfo)) break;
  }
 }
 return out_dir[0] != 0;
}

static int ls_try_stat_still(const char *drives, unsigned ndrv, const char *dir_hint,
                             uint32_t dnum_hint, const char *stem, const char *ext3,
                             const char *mime, uint64_t min_sz, uint64_t *finfo,
                             struct r5_ls_file_desc *out) {
 char fname[40]; size_t fp = 0; fname[0] = 0;
 ls_append_str(fname, sizeof(fname), &fp, stem);
 ls_append_char(fname, sizeof(fname), &fp, '.');
 ls_append_str(fname, sizeof(fname), &fp, ext3);

 for (unsigned di = 0; di < ndrv; di++) {
  char path[64]; uint64_t sz = 0;
  /* Fast O(1) stat when exact 8-char DCF directory name is known */
  if (dir_hint && ls_strlen(dir_hint) == 8u) {
   ls_build_path(path, sizeof(path), drives[di], "DCIM", dir_hint, fname);
   if (!ls_stat_size(path, &sz) && sz >= min_sz) {
    ls_zero(out, sizeof(*out));
    ls_strlcpy(out->path, path, sizeof(out->path));
    ls_strlcpy(out->name, fname, sizeof(out->name));
    ls_strlcpy(out->mime, mime, sizeof(out->mime));
    out->size = sz;
    return 1;
   }
  }
  /* Fallback: resolve 3-digit prefix (e.g. "114" -> "114MSDCF") or newest dir */
  char rdir[12];
  if (ls_find_dir_for_dnum(drives[di], dnum_hint, finfo, rdir)) {
   if (!dir_hint || !ls_streq(rdir, dir_hint)) {
    ls_build_path(path, sizeof(path), drives[di], "DCIM", rdir, fname);
    if (!ls_stat_size(path, &sz) && sz >= min_sz) {
     ls_zero(out, sizeof(*out));
     ls_strlcpy(out->path, path, sizeof(out->path));
     ls_strlcpy(out->name, fname, sizeof(out->name));
     ls_strlcpy(out->mime, mime, sizeof(out->mime));
     out->size = sz;
     return 1;
    }
   }
  }
 }
 return 0;
}

static unsigned ls_resolve_current_playback(const char *drives, unsigned ndrv,
                                            const struct ls_pb_ref *snap,
                                            int want_raw_pair, uint64_t *finfo,
                                            struct r5_ls_file_desc *out) {
 unsigned n = 0;
 if (!snap || !snap->valid) {
  /* User triggered "立即发: 当前回放图" before entering Playback: fall back to newest photo */
  char dirs[R5_LS_MAX_BATCH][12];
  n = ls_find_newest_dcim_multi(drives, ndrv, "JPG", finfo, out, 1u, dirs);
  if (want_raw_pair && n == 1u && dirs[0][0]) {
   char stem[32]; ls_sanitize_pb_field(out[0].name, stem, sizeof(stem), 1);
   uint32_t dn = 0; (void)ls_parse_dcf_prefix3(dirs[0], &dn);
   if (ls_try_stat_still(drives, ndrv, dirs[0], dn, stem, "ARW", "image/x-sony-arw",
                         65536u, finfo, &out[1])) {
    ls_format_fid(out[1].id, 1u);
    n = 2u;
   }
  } else if (n == 0u) {
   n = ls_find_newest_dcim_multi(drives, ndrv, "ARW", finfo, out, 1u, dirs);
  }
  return n;
 }

 /* Movie clip currently viewed in Playback */
 if (snap->is_movie) {
  char fname[40]; size_t fp = 0; fname[0] = 0;
  ls_append_str(fname, sizeof(fname), &fp, snap->stem);
  ls_append_str(fname, sizeof(fname), &fp, ".MP4");
  for (unsigned di = 0; di < ndrv; di++) {
   char path[64]; size_t pp = 0; path[0] = 0;
   ls_append_char(path, sizeof(path), &pp, drives[di]);
   ls_append_str(path, sizeof(path), &pp, ":/PRIVATE/M4ROOT/CLIP/");
   ls_append_str(path, sizeof(path), &pp, fname);
   uint64_t sz = 0;
   if (!ls_stat_size(path, &sz) && sz >= 16384u) {
    ls_zero(&out[0], sizeof(out[0]));
    ls_format_fid(out[0].id, 0u);
    ls_strlcpy(out[0].path, path, sizeof(out[0].path));
    ls_strlcpy(out[0].name, fname, sizeof(out[0].name));
    ls_strlcpy(out[0].mime, "video/mp4", sizeof(out[0].mime));
    out[0].size = sz;
    return 1u;
   }
  }
 }

 /* Still image currently viewed in Playback (handles split-slot CFexpress RAW + SD JPG!) */
 uint32_t dnum = 0;
 (void)ls_parse_dcf_prefix3(snap->dir, &dnum);
 if (ls_try_stat_still(drives, ndrv, snap->dir, dnum, snap->stem, "JPG", "image/jpeg",
                       4096u, finfo, &out[n])) {
  ls_format_fid(out[n].id, n); n++;
 } else if (ls_try_stat_still(drives, ndrv, snap->dir, dnum, snap->stem, "HIF", "image/heif",
                              4096u, finfo, &out[n])) {
  ls_format_fid(out[n].id, n); n++;
 }
 if (want_raw_pair || n == 0u) {
  if (ls_try_stat_still(drives, ndrv, snap->dir, dnum, snap->stem, "ARW", "image/x-sony-arw",
                        65536u, finfo, &out[n])) {
   ls_format_fid(out[n].id, n); n++;
  }
 }
 return n;
}

/* Read XMP star rating (1..5, 0 if unstarred, -1 if absent):
 *   - Real A7R V .ARW puts <xmp:Rating> at offset ~588 B -> single 4 KiB fast read!
 *   - Real A7R V .JPG puts <xmp:Rating> at offset ~48.6 KiB (.HIF ~4.3 KiB) -> single 64 KiB read!
 *   - Falls back up to 128 KiB (JPG/HIF) or 256 KiB (ARW, matching Sony libmpr.so) if needed. */
static int ls_read_file_xmp_rating(const char *path, int is_arw, uint8_t *io_buf, size_t io_cap) {
 if (!path || !io_buf || io_cap < 65536u) return -1;
 uint64_t h = 0;
 if (r5_native_fsys_open(path, 1u, &h) != 0) return -1;
 int rating = -1;
 uint64_t got = 0;
 size_t first_sz = is_arw ? 4096u : 65536u;
 if (!r5_native_fsys_read(h, io_buf, (uint64_t)first_sz, &got) && got > 0u) {
  rating = r5_ls_parse_xmp_rating(io_buf, (size_t)got);
  if (rating < 0 && got == (uint64_t)first_sz) {
   size_t tail_off = first_sz;
   if (first_sz < 65536u) {
    uint64_t got2 = 0;
    if (!r5_native_fsys_read(h, io_buf + first_sz, (uint64_t)(65536u - first_sz), &got2) && got2 > 0u) {
     rating = r5_ls_parse_xmp_rating(io_buf + first_sz - 64u, (size_t)got2 + 64u);
     tail_off = first_sz + (size_t)got2;
    } else {
     tail_off = 0u;
    }
   }
   if (rating < 0 && tail_off == 65536u) {
    unsigned extra = is_arw ? 3u : 1u;
    for (unsigned c = 0; c < extra; c++) {
     ls_copy(io_buf, io_buf + 65536u - 64u, 64u);
     uint64_t gotc = 0;
     if (r5_native_fsys_read(h, io_buf + 64u, 65536u - 64u, &gotc) != 0 || gotc == 0u) break;
     rating = r5_ls_parse_xmp_rating(io_buf, (size_t)gotc + 64u);
     if (rating >= 0 || gotc < 65536u - 64u) break;
    }
   }
  }
 }
 (void)r5_native_fsys_close(h);
 return rating;
}

struct ls_star_dir {
 uint32_t dnum;
 char     name[12];
};
struct ls_star_cand {
 uint64_t sort_key;
 char     dir[12];
 char     stem[16];
 char     jpg_drv;
 char     hif_drv;
 char     arw_drv;
 uint8_t  pad;
};

static unsigned ls_find_starred_dcim_multi(const char *drives, unsigned ndrv,
                                           uint64_t *finfo, struct r5_ls_file_desc *out) {
 /* Step 1: Collect top-4 newest DCF directories across ALL ready drives */
 struct ls_star_dir dirs[LS_STAR_MAX_DIRS];
 unsigned ndirs = 0;
 for (unsigned di = 0; di < ndrv; di++) {
  char pat[32];
  ls_build_path(pat, sizeof(pat), drives[di], "DCIM", "*", 0);
  ls_zero(finfo, 4096u);
  if (!r5_native_fsys_find_first(pat, finfo)) {
   for (unsigned lim = 0; lim < 256u; lim++) {
    const char *nm = ls_finfo_name(finfo);
    uint32_t dn = 0;
    if (nm && ls_finfo_is_dir(finfo) && ls_parse_dcf_dir_num(nm, &dn)) {
     int dup = 0;
     for (unsigned k = 0; k < ndirs; k++) {
      if (dirs[k].dnum == dn && ls_strnieq(dirs[k].name, nm, 8u)) { dup = 1; break; }
     }
     if (!dup) {
      unsigned pos = ndirs;
      for (unsigned k = 0; k < ndirs; k++) if (dn > dirs[k].dnum) { pos = k; break; }
      if (pos < LS_STAR_MAX_DIRS) {
       unsigned end = (ndirs < LS_STAR_MAX_DIRS) ? ndirs : (LS_STAR_MAX_DIRS - 1u);
       for (unsigned k = end; k > pos; k--) dirs[k] = dirs[k - 1u];
       dirs[pos].dnum = dn;
       ls_strlcpy(dirs[pos].name, nm, sizeof(dirs[pos].name));
       if (ndirs < LS_STAR_MAX_DIRS) ndirs++;
      }
     }
    }
    if (r5_native_fsys_find_next(finfo)) break;
   }
  }
 }
 if (!ndirs) return 0u;

 /* Step 2: Merge up to 512 newest stems across BOTH drives (cross-slot RAW+JPG pairing!) */
 struct ls_star_cand *cands = (struct ls_star_cand *)ls_malloc(LS_STAR_SCAN_CAP * sizeof(*cands));
 uint8_t *io_buf = (uint8_t *)ls_malloc(65536u);
 if (!cands || !io_buf) {
  if (cands) ls_free(cands);
  if (io_buf) ls_free(io_buf);
  return 0u;
 }
 unsigned ncands = 0;
 for (unsigned k = 0; k < ndirs; k++) {
  for (unsigned di = 0; di < ndrv; di++) {
   char drv = drives[di];
   char pat[32];
   ls_build_path(pat, sizeof(pat), drv, "DCIM", dirs[k].name, "*");
   ls_zero(finfo, 4096u);
   if (r5_native_fsys_find_first(pat, finfo)) continue;
   for (unsigned lim = 0; lim < 8192u; lim++) {
    const char *nm = ls_finfo_name(finfo);
    if (nm && !ls_finfo_is_dir(finfo)) {
     int kind = ls_has_ext3(nm, "JPG") ? 1 : ls_has_ext3(nm, "HIF") ? 2 : ls_has_ext3(nm, "ARW") ? 3 : 0;
     if (kind) {
      char stem[16];
      ls_sanitize_pb_field(nm, stem, sizeof(stem), 1);
      if (stem[0]) {
       uint64_t skey = ((uint64_t)dirs[k].dnum << 32) | (uint64_t)ls_extract_trailing_num(nm);
       /* Binary search first entry with sort_key <= skey (descending order) */
       unsigned lo = 0, hi = ncands;
       while (lo < hi) {
        unsigned mid = (lo + hi) >> 1;
        if (cands[mid].sort_key > skey) lo = mid + 1u; else hi = mid;
       }
       /* Check if matching (dir, stem) already exists at same sort_key */
       int merged = 0;
       for (unsigned j = lo; j < ncands && cands[j].sort_key == skey; j++) {
        if (ls_strnieq(cands[j].dir, dirs[k].name, 12u) && ls_strnieq(cands[j].stem, stem, 16u)) {
         if (kind == 1 && !cands[j].jpg_drv) cands[j].jpg_drv = drv;
         else if (kind == 2 && !cands[j].hif_drv) cands[j].hif_drv = drv;
         else if (kind == 3 && !cands[j].arw_drv) cands[j].arw_drv = drv;
         merged = 1;
         break;
        }
       }
       if (!merged && lo < LS_STAR_SCAN_CAP) {
        unsigned end = (ncands < LS_STAR_SCAN_CAP) ? ncands : (LS_STAR_SCAN_CAP - 1u);
        for (unsigned j = end; j > lo; j--) cands[j] = cands[j - 1u];
        ls_zero(&cands[lo], sizeof(cands[lo]));
        cands[lo].sort_key = skey;
        ls_strlcpy(cands[lo].dir, dirs[k].name, sizeof(cands[lo].dir));
        ls_strlcpy(cands[lo].stem, stem, sizeof(cands[lo].stem));
        if (kind == 1) cands[lo].jpg_drv = drv;
        else if (kind == 2) cands[lo].hif_drv = drv;
        else cands[lo].arw_drv = drv;
        if (ncands < LS_STAR_SCAN_CAP) ncands++;
       }
      }
     }
    }
    if (r5_native_fsys_find_next(finfo)) break;
   }
  }
 }

 /* Step 3: Check XMP Rating across JPG/HIF and paired ARW (newest first, max 24 files) */
 unsigned found = 0;
 for (unsigned i = 0; i < ncands && found < R5_LS_MAX_BATCH; i++) {
  if (!r5_session_current()) break;
  if ((i & 15u) == 0u) {
   char msg[96]; size_t mp = 0; msg[0] = 0;
   ls_append_str(msg, sizeof(msg), &mp, "扫描标星中 ");
   ls_append_u64(msg, sizeof(msg), &mp, i);
   ls_append_char(msg, sizeof(msg), &mp, '/');
   ls_append_u64(msg, sizeof(msg), &mp, ncands);
   ls_append_str(msg, sizeof(msg), &mp, " (已找");
   ls_append_u64(msg, sizeof(msg), &mp, found);
   ls_append_str(msg, sizeof(msg), &mp, "张)...");
   ls_set_status(msg);
  }
  int rating = -1;
  char path[64], fname[32];
  if (cands[i].jpg_drv) {
   size_t fp = 0; fname[0] = 0;
   ls_append_str(fname, sizeof(fname), &fp, cands[i].stem);
   ls_append_str(fname, sizeof(fname), &fp, ".JPG");
   ls_build_path(path, sizeof(path), cands[i].jpg_drv, "DCIM", cands[i].dir, fname);
   rating = ls_read_file_xmp_rating(path, 0, io_buf, 65536u);
  }
  if (rating <= 0 && cands[i].hif_drv) {
   size_t fp = 0; fname[0] = 0;
   ls_append_str(fname, sizeof(fname), &fp, cands[i].stem);
   ls_append_str(fname, sizeof(fname), &fp, ".HIF");
   ls_build_path(path, sizeof(path), cands[i].hif_drv, "DCIM", cands[i].dir, fname);
   rating = ls_read_file_xmp_rating(path, 0, io_buf, 65536u);
  }
  if (rating <= 0 && cands[i].arw_drv) {
   size_t fp = 0; fname[0] = 0;
   ls_append_str(fname, sizeof(fname), &fp, cands[i].stem);
   ls_append_str(fname, sizeof(fname), &fp, ".ARW");
   ls_build_path(path, sizeof(path), cands[i].arw_drv, "DCIM", cands[i].dir, fname);
   rating = ls_read_file_xmp_rating(path, 1, io_buf, 65536u);
  }
  if (rating >= 1 && rating <= 5) {
   /* Always send JPG (or HIF, or RAW-only fallback) even when star was written on Slot 1 ARW! */
   char send_drv = cands[i].jpg_drv ? cands[i].jpg_drv : cands[i].hif_drv ? cands[i].hif_drv : cands[i].arw_drv;
   const char *ext = cands[i].jpg_drv ? ".JPG" : cands[i].hif_drv ? ".HIF" : ".ARW";
   const char *mime = cands[i].jpg_drv ? "image/jpeg" : cands[i].hif_drv ? "image/heif" : "image/x-sony-arw";
   size_t fp = 0; fname[0] = 0;
   ls_append_str(fname, sizeof(fname), &fp, cands[i].stem);
   ls_append_str(fname, sizeof(fname), &fp, ext);
   ls_build_path(path, sizeof(path), send_drv, "DCIM", cands[i].dir, fname);
   uint64_t sz = 0;
   if (!ls_stat_size(path, &sz) && sz >= 4096u) {
    ls_zero(&out[found], sizeof(out[found]));
    ls_format_fid(out[found].id, found);
    ls_strlcpy(out[found].path, path, sizeof(out[found].path));
    ls_strlcpy(out[found].name, fname, sizeof(out[found].name));
    ls_strlcpy(out[found].mime, mime, sizeof(out[found].mime));
    out[found].size = sz;
    found++;
   }
  }
 }
 ls_free(io_buf);
 ls_free(cands);
 return found;
}

/* ---------------- Read-Only AirDrop (QCA6174 NAN + BLE) Hardware Probe ---------------- */
struct nl_hdr { uint32_t len; uint16_t type, flags; uint32_t seq, pid; };
struct genl_hdr { uint8_t cmd, version; uint16_t reserved; };
struct nla_hdr { uint16_t len, type; };
struct nl_sa { uint16_t family, pad; uint32_t pid, groups; };

static int ls_nl_get_family_id(int fd, const char *name, uint16_t *id_out, int *err_out) {
 uint8_t req[64]; ls_zero(req, sizeof(req));
 size_t nlen = ls_strlen(name) + 1u;
 uint16_t alen = (uint16_t)(4u + nlen);
 uint32_t total = (uint32_t)(16u + 4u + ((alen + 3u) & ~3u));
 struct nl_hdr *nh = (struct nl_hdr *)req;
 struct genl_hdr *gh = (struct genl_hdr *)(req + 16);
 struct nla_hdr *ah = (struct nla_hdr *)(req + 20);
 nh->len = total; nh->type = 0x10u /* GENL_ID_CTRL */; nh->flags = 1u /* NLM_F_REQUEST */; nh->seq = 1u;
 gh->cmd = 3u /* CTRL_CMD_GETFAMILY */; gh->version = 1u;
 ah->len = alen; ah->type = 2u /* CTRL_ATTR_FAMILY_NAME */;
 ls_copy(req + 24, name, nlen);
 struct nl_sa dst; ls_zero(&dst, sizeof(dst)); dst.family = LS_AF_NETLINK;
 if (ls_sendto(fd, req, total, 0, &dst, (uint32_t)sizeof(dst)) < 0) {
  if (err_out) *err_out = ls_errno();
  return -1;
 }
 uint8_t resp[2048];
 long r = ls_recv(fd, resp, sizeof(resp), 0);
 if (r < 20) { if (err_out) *err_out = ls_errno(); return -2; }
 struct nl_hdr *rh = (struct nl_hdr *)resp;
 if (rh->type == 2u /* NLMSG_ERROR */) {
  int nlerr = (r >= 20) ? (int)ls_get32_le(resp + 16) : -1;
  if (err_out) *err_out = nlerr < 0 ? -nlerr : nlerr;
  return -3;
 }
 if (rh->len < 20u || rh->len > (uint32_t)r) return -4;
 size_t off = 20u;
 while (off + 4u <= rh->len) {
  struct nla_hdr *a = (struct nla_hdr *)(resp + off);
  if (a->len < 4u || off + a->len > rh->len) break;
  if ((a->type & 0x3fffu) == 1u /* CTRL_ATTR_FAMILY_ID */ && a->len >= 6u) {
   *id_out = (uint16_t)(resp[off + 4] | ((uint16_t)resp[off + 5] << 8));
   return 0;
  }
  off += (a->len + 3u) & ~3u;
 }
 return -5;
}

static void ls_run_airdrop_probe(const char *drives, unsigned ndrv) {
 char *rep = g_api.malloc(8192u);
 if (!rep) { ls_set_status("探针内存分配失败"); return; }
 size_t pos = 0; rep[0] = 0;
 ls_append_str(rep, 8192u, &pos, "=== Sony A7R V Ver.4.44 AirDrop (NAN/AWDL + BLE) Read-Only Probe ===\n");
 ls_append_str(rep, 8192u, &pos, "Ready Drives: ");
 if (!ndrv) ls_append_str(rep, 8192u, &pos, "(none)");
 for (unsigned i = 0; i < ndrv; i++) {
  if (i) ls_append_char(rep, 8192u, &pos, ',');
  ls_append_char(rep, 8192u, &pos, drives[i]);
  ls_append_char(rep, 8192u, &pos, ':');
 }
 ls_append_char(rep, 8192u, &pos, '\n');

 /* 0. Process credentials / capabilities */
 char *tmp = g_api.malloc(16384u);
 if (tmp) {
  if (ls_read_proc_file("/proc/self/status", tmp, 4096u) > 0) {
   ls_append_str(rep, 8192u, &pos, "\n[0] /proc/self/status (Uid/Gid/Cap):\n");
   const char *p = tmp;
   while (*p) {
    const char *e = p; while (*e && *e != '\n') e++;
    size_t l = (size_t)(e - p);
    if ((l >= 4u && (ls_strnieq(p, "Uid:", 4u) || ls_strnieq(p, "Gid:", 4u) || ls_strnieq(p, "Cap", 3u)))) {
     for (size_t k = 0; k < l && pos + 2u < 8192u; k++) ls_append_char(rep, 8192u, &pos, p[k]);
     ls_append_char(rep, 8192u, &pos, '\n');
    }
    p = *e ? e + 1 : e;
   }
  }
  /* 1. Network interfaces, routes, ARP neighbors */
  if (ls_read_proc_file("/proc/net/dev", tmp, 4096u) > 0) {
   ls_append_str(rep, 8192u, &pos, "\n[1] /proc/net/dev:\n");
   ls_append_str(rep, 8192u, &pos, tmp);
  }
  if (ls_read_proc_file("/proc/net/route", tmp, 4096u) > 0) {
   uint32_t gws[8]; unsigned ng = r5_ls_parse_proc_route(tmp, gws, 8);
   ls_append_str(rep, 8192u, &pos, "\n[2] Default Gateways: ");
   ls_append_u64(rep, 8192u, &pos, ng);
   for (unsigned i = 0; i < ng; i++) {
    char ips[20]; r5_ls_ipv4_to_str(gws[i], ips);
    ls_append_char(rep, 8192u, &pos, ' '); ls_append_str(rep, 8192u, &pos, ips);
   }
   ls_append_char(rep, 8192u, &pos, '\n');
  }
  if (ls_read_proc_file("/proc/net/arp", tmp, 4096u) > 0) {
   ls_append_str(rep, 8192u, &pos, "\n[3] /proc/net/arp:\n");
   ls_append_str(rep, 8192u, &pos, tmp);
  }
  /* 2. Check full Qualcomm qcom_cfg.ini (up to 16 KiB) for gEnableNanSupport / P2P */
  ls_append_str(rep, 8192u, &pos, "\n[4] qcom_cfg.ini (NAN/P2P lines):\n");
  int qlen = ls_read_proc_file("/lib/firmware/wlan/qcom_cfg.ini", tmp, 16384u);
  if (qlen <= 0) qlen = ls_read_proc_file("/usr/lib/firmware/wlan/qcom_cfg.ini", tmp, 16384u);
  if (qlen > 0) {
   const char *p = tmp;
   while (*p) {
    const char *e = p; while (*e && *e != '\n') e++;
    size_t l = (size_t)(e - p);
    if (l > 0u && p[0] != '#') {
     for (size_t i = 0; i + 3u <= l; i++) {
      if (ls_strnieq(p + i, "Nan", 3u) || ls_strnieq(p + i, "P2p", 3u) || ls_strnieq(p + i, "Mon", 3u)) {
       for (size_t k = 0; k < l && pos + 2u < 8192u; k++) ls_append_char(rep, 8192u, &pos, p[k]);
       ls_append_char(rep, 8192u, &pos, '\n');
       break;
      }
     }
    }
    p = *e ? e + 1 : e;
   }
  } else {
   ls_append_str(rep, 8192u, &pos, "  (not readable)\n");
  }
  g_api.free(tmp);
 }

 /* 3. nl80211 GET_WIPHY read-only capability query (using sendto -> kernel pid 0!) */
 uint32_t iftype_mask = 0;
 uint32_t qca_nan_cmd = 0, qca_ndp_cmd = 0, vendor_cnt = 0;
 int nl_ok = 0, nl_stage = 0, nl_err = 0;
 int nlfd = ls_socket(LS_AF_NETLINK, LS_SOCK_RAW, LS_NETLINK_GENERIC);
 if (nlfd < 0) {
  nl_stage = 1; nl_err = ls_errno();
 } else {
  struct nl_sa sa; ls_zero(&sa, sizeof(sa)); sa.family = LS_AF_NETLINK;
  ls_conn_set_timeout(nlfd, 1200);
  if (ls_bind(nlfd, &sa, (uint32_t)sizeof(sa)) != 0) {
   nl_stage = 2; nl_err = ls_errno();
  } else {
   uint16_t fid = 0;
   int frc = ls_nl_get_family_id(nlfd, "nl80211", &fid, &nl_err);
   if (frc != 0 || !fid) {
    nl_stage = 10 - frc;
   } else {
    nl_ok = 1;
    uint8_t req[20]; ls_zero(req, sizeof(req));
    struct nl_hdr *nh = (struct nl_hdr *)req;
    struct genl_hdr *gh = (struct genl_hdr *)(req + 16);
    nh->len = 20u; nh->type = fid; nh->flags = 0x301u /* REQUEST|DUMP */; nh->seq = 2u;
    gh->cmd = 1u /* NL80211_CMD_GET_WIPHY */; gh->version = 1u;
    struct nl_sa dst; ls_zero(&dst, sizeof(dst)); dst.family = LS_AF_NETLINK;
    if (ls_sendto(nlfd, req, 20u, 0, &dst, (uint32_t)sizeof(dst)) <= 0) {
     nl_stage = 3; nl_err = ls_errno();
    } else {
     uint8_t *rb = g_api.malloc(16384u);
     if (rb) {
      for (unsigned iter = 0; iter < 16u; iter++) {
       long r = ls_recv(nlfd, rb, 16384u, 0);
       if (r < 16) break;
       size_t moff = 0; int done = 0;
       while (moff + 16u <= (size_t)r) {
        struct nl_hdr *rh = (struct nl_hdr *)(rb + moff);
        if (rh->len < 16u || moff + rh->len > (size_t)r) break;
        if (rh->type == 3u /* NLMSG_DONE */ || rh->type == 2u /* NLMSG_ERROR */) { done = 1; break; }
        size_t aoff = moff + 20u;
        size_t mend = moff + rh->len;
        while (aoff + 4u <= mend) {
         struct nla_hdr *a = (struct nla_hdr *)(rb + aoff);
         if (a->len < 4u || aoff + a->len > mend) break;
         uint16_t atype = a->type & 0x3fffu;
         if (atype == 32u /* NL80211_ATTR_SUPPORTED_IFTYPES */) {
          size_t sub = aoff + 4u, sub_end = aoff + a->len;
          while (sub + 4u <= sub_end) {
           struct nla_hdr *sa2 = (struct nla_hdr *)(rb + sub);
           if (sa2->len < 4u || sub + sa2->len > sub_end) break;
           uint16_t ift = sa2->type & 0x3fffu;
           if (ift < 32u) iftype_mask |= (1u << ift);
           sub += (sa2->len + 3u) & ~3u;
          }
         } else if (atype == 205u /* NL80211_ATTR_VENDOR_COMMANDS */) {
          size_t sub = aoff + 4u, sub_end = aoff + a->len;
          while (sub + 4u <= sub_end) {
           struct nla_hdr *sa2 = (struct nla_hdr *)(rb + sub);
           if (sa2->len < 4u || sub + sa2->len > sub_end) break;
           if (sa2->len >= 12u) {
            uint32_t oui = ls_get32_le(rb + sub + 4u);
            uint32_t sc  = ls_get32_le(rb + sub + 8u);
            vendor_cnt++;
            if (oui == 0x001374u && sc == 12u) qca_nan_cmd = 1u;
            if (oui == 0x001374u && sc == 84u) qca_ndp_cmd = 1u;
           }
           sub += (sa2->len + 3u) & ~3u;
          }
         }
         aoff += (a->len + 3u) & ~3u;
        }
        moff += (rh->len + 3u) & ~3u;
       }
       if (done) break;
      }
      g_api.free(rb);
     }
    }
   }
  }
  (void)ls_close(nlfd);
 }
 ls_append_str(rep, 8192u, &pos, "\n[5] nl80211 WIPHY Probe:\n  nl80211_ok=");
 ls_append_u64(rep, 8192u, &pos, (uint64_t)nl_ok);
 ls_append_str(rep, 8192u, &pos, " stage=");
 ls_append_u64(rep, 8192u, &pos, (uint64_t)(nl_stage >= 0 ? nl_stage : 0));
 ls_append_str(rep, 8192u, &pos, " err=");
 ls_append_u64(rep, 8192u, &pos, (uint64_t)(nl_err >= 0 ? nl_err : 0));
 ls_append_str(rep, 8192u, &pos, " iftype_mask=0x");
 ls_append_hex32(rep, 8192u, &pos, iftype_mask);
 ls_append_str(rep, 8192u, &pos, " NAN(12)=");
 ls_append_u64(rep, 8192u, &pos, (iftype_mask >> 12) & 1u);
 ls_append_str(rep, 8192u, &pos, " MON(6)=");
 ls_append_u64(rep, 8192u, &pos, (iftype_mask >> 6) & 1u);
 ls_append_str(rep, 8192u, &pos, " P2P_DEV(10)=");
 ls_append_u64(rep, 8192u, &pos, (iftype_mask >> 10) & 1u);
 ls_append_str(rep, 8192u, &pos, "\n  vendor_cmds=");
 ls_append_u64(rep, 8192u, &pos, vendor_cnt);
 ls_append_str(rep, 8192u, &pos, " QCA_NAN(12)=");
 ls_append_u64(rep, 8192u, &pos, qca_nan_cmd);
 ls_append_str(rep, 8192u, &pos, " QCA_NDP(84)=");
 ls_append_u64(rep, 8192u, &pos, qca_ndp_cmd);
 ls_append_char(rep, 8192u, &pos, '\n');

 /* 4. Bluetooth HCI (BLE) read-only probe */
 int bt_ok = 0, bt_err = 0; uint32_t hci_flags = 0;
 int btfd = ls_socket(LS_AF_BLUETOOTH, LS_SOCK_RAW, LS_BTPROTO_HCI);
 if (btfd < 0) {
  bt_err = ls_errno();
 } else {
  if (g_api.ioctl) {
   struct { uint16_t dev_num, pad; struct { uint16_t dev_id, pad2; uint32_t dev_opt; } dev_req[4]; } dl;
   ls_zero(&dl, sizeof(dl)); dl.dev_num = 4u;
   if (g_api.ioctl(btfd, 0x800448d2UL /* HCIGETDEVLIST */, &dl) == 0 && dl.dev_num > 0) {
    bt_ok = (int)dl.dev_num;
    hci_flags = dl.dev_req[0].dev_opt;
   } else {
    bt_err = ls_errno();
   }
  }
  (void)ls_close(btfd);
 }
 ls_append_str(rep, 8192u, &pos, "\n[6] Bluetooth HCI (BLE) Probe:\n  hci_devs=");
 ls_append_u64(rep, 8192u, &pos, (uint64_t)bt_ok);
 ls_append_str(rep, 8192u, &pos, " err=");
 ls_append_u64(rep, 8192u, &pos, (uint64_t)(bt_err >= 0 ? bt_err : 0));
 ls_append_str(rep, 8192u, &pos, " hci0_flags=0x");
 ls_append_hex32(rep, 8192u, &pos, hci_flags);
 ls_append_str(rep, 8192u, &pos, "\n=== END PROBE ===\n");

 if (ndrv > 0u) ls_sd_write_file(drives[0], "R5AIRDROP.LOG", rep, pos);
 g_api.free(rep);

 char sum[96]; size_t sp = 0; sum[0] = 0;
 ls_append_str(sum, sizeof(sum), &sp, "探针已写R5AIRDROP.LOG: NL=");
 ls_append_u64(sum, sizeof(sum), &sp, (uint64_t)nl_ok);
 ls_append_str(sum, sizeof(sum), &sp, " NAN=");
 ls_append_u64(sum, sizeof(sum), &sp, (iftype_mask >> 12) & 1u);
 ls_append_str(sum, sizeof(sum), &sp, " QNAN=");
 ls_append_u64(sum, sizeof(sum), &sp, qca_nan_cmd);
 ls_append_str(sum, sizeof(sum), &sp, " BLE=");
 ls_append_u64(sum, sizeof(sum), &sp, (uint64_t)bt_ok);
 ls_set_status(sum);
}

/* ---------------- Camera SD Reader Callbacks & Worker Thread ---------------- */
struct ls_sd_ctx {
 const char *peer_alias;
 uint64_t    last_pct;
};
static int sd_open(void *ctx, const char *path, uint64_t *h) {
 (void)ctx; return r5_native_fsys_open(path, 1u, h);
}
static int sd_read(void *ctx, uint64_t h, void *buf, uint64_t len, uint64_t *got) {
 (void)ctx; return r5_native_fsys_read(h, buf, len, got);
}
static int sd_close(void *ctx, uint64_t h) {
 (void)ctx; return r5_native_fsys_close(h);
}
static int sd_alive(void *ctx) { (void)ctx; return r5_session_current(); }
static void sd_progress(void *ctx, unsigned idx, unsigned tot, uint64_t sent, uint64_t total) {
 struct ls_sd_ctx *sc = (struct ls_sd_ctx *)ctx;
 uint64_t pct = total ? (sent * 100u) / total : 100u;
 if (pct == sc->last_pct || (pct < 100u && pct < sc->last_pct + 10u)) return;
 sc->last_pct = pct;
 char msg[96]; size_t p = 0; msg[0] = 0;
 ls_append_str(msg, sizeof(msg), &p, "发送中 ");
 ls_append_u64(msg, sizeof(msg), &p, idx + 1u);
 ls_append_char(msg, sizeof(msg), &p, '/');
 ls_append_u64(msg, sizeof(msg), &p, tot);
 ls_append_char(msg, sizeof(msg), &p, ' ');
 ls_append_u64(msg, sizeof(msg), &p, pct);
 ls_append_str(msg, sizeof(msg), &p, "% -> ");
 ls_append_str(msg, sizeof(msg), &p, sc->peer_alias);
 ls_set_status(msg);
}

static unsigned ls_gather_candidates(uint32_t ips[R5_LS_MAX_CANDIDATES]) {
 unsigned n = 0;
 if (g_cached_peer.valid && g_cached_peer.ip_be)
  ls_push_unique_ip(ips, &n, R5_LS_MAX_CANDIDATES, g_cached_peer.ip_be);
 char *buf = g_api.malloc(4096u);
 if (buf) {
  if (ls_read_proc_file("/proc/net/route", buf, 4096u) > 0) {
   uint32_t gws[8]; unsigned ng = r5_ls_parse_proc_route(buf, gws, 8);
   for (unsigned i = 0; i < ng; i++) ls_push_unique_ip(ips, &n, R5_LS_MAX_CANDIDATES, gws[i]);
  }
  if (ls_read_proc_file("/proc/net/arp", buf, 4096u) > 0) {
   uint32_t arps[12]; unsigned na = r5_ls_parse_proc_arp(buf, arps, 12);
   for (unsigned i = 0; i < na; i++) ls_push_unique_ip(ips, &n, R5_LS_MAX_CANDIDATES, arps[i]);
  }
  g_api.free(buf);
 }
 return n;
}

static uint64_t ls_mono_ms(void) {
 if (!g_api.clock_gettime) return 0u;
 int64_t ts[2] = {0, 0};
 if (g_api.clock_gettime(1 /* CLOCK_MONOTONIC */, ts) != 0) return 0u;
 return (uint64_t)ts[0] * 1000u + (uint64_t)(ts[1] / 1000000);
}

static void ls_write_diag_log(char log_drv, uint32_t cmd, unsigned count,
                              const struct r5_ls_file_desc *files, unsigned nc,
                              const struct r5_ls_peer *peer, int rc, unsigned sent_cnt,
                              uint64_t elapsed_ms) {
 if (!log_drv) return;
 char log[384]; size_t lp = 0; log[0] = 0;
 ls_append_str(log, sizeof(log), &lp, "Ver4.44 cmd=");
 ls_append_u64(log, sizeof(log), &lp, cmd);
 ls_append_str(log, sizeof(log), &lp, " files=");
 ls_append_u64(log, sizeof(log), &lp, count);
 if (count > 0u && files) {
  ls_append_str(log, sizeof(log), &lp, " f0=");
  ls_append_str(log, sizeof(log), &lp, files[0].path);
  ls_append_str(log, sizeof(log), &lp, " sz=");
  ls_append_u64(log, sizeof(log), &lp, files[0].size);
 }
 ls_append_str(log, sizeof(log), &lp, " cands=");
 ls_append_u64(log, sizeof(log), &lp, nc);
 if (peer && peer->valid) {
  ls_append_str(log, sizeof(log), &lp, " peer=");
  ls_append_str(log, sizeof(log), &lp, peer->ip_str);
  ls_append_char(log, sizeof(log), &lp, ':');
  ls_append_u64(log, sizeof(log), &lp, peer->port);
  ls_append_str(log, sizeof(log), &lp, peer->https ? " https" : " http");
  ls_append_str(log, sizeof(log), &lp, " alias=");
  ls_append_str(log, sizeof(log), &lp, peer->alias);
 }
 ls_append_str(log, sizeof(log), &lp, " rc=");
 if (rc < 0) { ls_append_char(log, sizeof(log), &lp, '-'); ls_append_u64(log, sizeof(log), &lp, (uint64_t)(-rc)); }
 else ls_append_u64(log, sizeof(log), &lp, (uint64_t)rc);
 ls_append_str(log, sizeof(log), &lp, " sent=");
 ls_append_u64(log, sizeof(log), &lp, sent_cnt);
 if (elapsed_ms > 0u) {
  ls_append_str(log, sizeof(log), &lp, " ms=");
  ls_append_u64(log, sizeof(log), &lp, elapsed_ms);
 }
 ls_append_char(log, sizeof(log), &lp, '\n');
 ls_sd_write_file(log_drv, "R5LSEND.LOG", log, lp);
}

static void ls_execute_transfer(char log_drv, uint32_t cmd,
                                const struct r5_ls_file_desc *files, unsigned count) {
 if (!count) {
  ls_write_diag_log(log_drv, cmd, 0u, 0, 0u, 0, R5_LS_ERR_NO_FILE, 0u, 0u);
  ls_set_status(cmd == R5_LS_ROW_SEND_STAR_JPG
                ? "未找到1-5星标星照片(请先在回放给照片标星)"
                : (cmd == R5_LS_ROW_SEND_CUR_JPG || cmd == R5_LS_ROW_SEND_CUR_RAWJPG)
                ? "未找到当前回放文件(请先在回放选中照片)"
                : "存储卡未找到可发送的照片或视频");
  return;
 }
 uint8_t *chunk = g_api.malloc(LS_CHUNK_BYTES);
 if (!chunk) { ls_set_status("传输缓冲区分配失败"); return; }

 ls_set_status("正在搜索LocalSend设备(53317)...");
 uint32_t cands[R5_LS_MAX_CANDIDATES];
 unsigned nc = ls_gather_candidates(cands);
 struct r5_ls_peer peer;
 int rc = r5_ls_discover_peer(cands, nc, R5_LS_PORT_DEFAULT, 2800, &peer);
 if (rc != R5_LS_OK) {
  g_cached_peer.valid = 0;
  g_api.free(chunk);
  ls_write_diag_log(log_drv, cmd, count, files, nc, 0, rc, 0u, 0u);
  ls_set_status("未发现LocalSend设备(请确认同Wi-Fi/热点且App已开)");
  return;
 }
 g_cached_peer = peer;

 char msg[96]; size_t p = 0; msg[0] = 0;
 ls_append_str(msg, sizeof(msg), &p, "等待 ");
 ls_append_str(msg, sizeof(msg), &p, peer.alias);
 ls_append_str(msg, sizeof(msg), &p, " 确认接收(");
 ls_append_u64(msg, sizeof(msg), &p, count);
 ls_append_str(msg, sizeof(msg), &p, "个)...");
 ls_set_status(msg);

 struct ls_sd_ctx sctx = { peer.alias, 999u };
 /* ADRP+ADD dynamic callback table (zero ABS64 rodata relocs) */
 uintptr_t f0 = (uintptr_t)sd_open, f1 = (uintptr_t)sd_read, f2 = (uintptr_t)sd_close,
           f3 = (uintptr_t)sd_alive, f4 = (uintptr_t)sd_progress;
 __asm__ volatile("" : "+r"(f0), "+r"(f1), "+r"(f2), "+r"(f3), "+r"(f4));
 struct r5_ls_reader_ops ops = { &sctx, (void *)f0, (void *)f1, (void *)f2, (void *)f3, (void *)f4 };

 unsigned sent_cnt = 0;
 uint64_t t0 = ls_mono_ms();
 rc = r5_ls_send_batch(&peer, files, count, &ops, chunk, LS_CHUNK_BYTES, &sent_cnt);
 uint64_t t1 = ls_mono_ms();
 uint64_t dt = (t1 >= t0) ? (t1 - t0) : 0u;
 g_api.free(chunk);
 ls_write_diag_log(log_drv, cmd, count, files, nc, &peer, rc, sent_cnt, dt);

 if (rc == R5_LS_OK) {
  uint32_t tot = __atomic_add_fetch(&g_ok_total, sent_cnt ? sent_cnt : count, __ATOMIC_RELEASE);
  p = 0; msg[0] = 0;
  ls_append_str(msg, sizeof(msg), &p, "发送成功 ");
  ls_append_u64(msg, sizeof(msg), &p, sent_cnt ? sent_cnt : count);
  ls_append_str(msg, sizeof(msg), &p, "个 -> ");
  ls_append_str(msg, sizeof(msg), &p, peer.alias);
  ls_append_str(msg, sizeof(msg), &p, " (共");
  ls_append_u64(msg, sizeof(msg), &p, tot);
  ls_append_char(msg, sizeof(msg), &p, ')');
  ls_set_status(msg);
 } else if (rc == R5_LS_ERR_REJECTED) {
  ls_set_status("对方已拒绝接收");
 } else if (rc == R5_LS_ERR_PIN) {
  ls_set_status("对方已开启PIN码，请在LocalSend关闭PIN");
 } else if (rc == R5_LS_ERR_BUSY) {
  ls_set_status("对方LocalSend正忙，请稍后重试");
 } else if (rc == R5_LS_ERR_NO_FILE) {
  ls_set_status("读取存储卡文件失败");
 } else if (rc == R5_LS_ERR_CANCELED) {
  ls_set_status("传输已中断");
 } else {
  g_cached_peer.valid = 0;
  ls_set_status("传输失败：请检查Wi-Fi连接与LocalSend状态");
 }
}

static void *r5_localsend_thread_main(void *arg) {
 (void)arg;
 int (*sched)(int, int, const void *) = (void *)r5_stage411_dlsym(0, "sched_setscheduler");
 int prio = 0;
 if (sched) (void)sched(0, 0, &prio);
 if (ls_resolve_api()) return 0;

 for (;;) {
  uint32_t wseq = LOAD(&g_wake_seq);
  if (!r5_session_current()) {
   r5_futex_wait_word(&g_wake_seq, wseq, 2000u, (int (*)(const void *, void *))g_api.nanosleep);
   continue;
  }

  /* 1. Handle one-shot manual or Playback Fn command (rows 5..11) */
  uint32_t cmd = __atomic_exchange_n(&g_pending_cmd, 0u, __ATOMIC_ACQ_REL);
  if (cmd > R5_LS_MODE_MAX && cmd < R5_LOCALSEND_ROW_COUNT) {
   STORE(&g_busy, 1u);
   uint64_t *finfo = g_api.malloc(4096u);
   char drives[2];
   unsigned ndrv = ls_collect_drives(drives, finfo);
   if (cmd == R5_LS_ROW_AIRDROP_PROBE) {
    if (finfo) g_api.free(finfo);
    ls_run_airdrop_probe(drives, ndrv);
   } else if (!ndrv) {
    if (finfo) g_api.free(finfo);
    ls_set_status("未检测到就绪存储卡");
   } else if (!finfo) {
    ls_set_status("扫描内存分配失败");
   } else {
    struct r5_ls_file_desc *batch = (struct r5_ls_file_desc *)ls_malloc(R5_LS_MAX_BATCH * sizeof(*batch));
    if (!batch) {
     g_api.free(finfo);
     ls_set_status("批量队列内存分配失败");
    } else {
     unsigned n = 0;
     if (cmd == R5_LS_ROW_SEND_CUR_JPG || cmd == R5_LS_ROW_SEND_CUR_RAWJPG) {
      struct ls_pb_ref snap = g_pb_snap[LOAD(&g_pb_snap_idx) & 1u];
      n = ls_resolve_current_playback(drives, ndrv, &snap,
                                      cmd == R5_LS_ROW_SEND_CUR_RAWJPG, finfo, batch);
     } else if (cmd == R5_LS_ROW_SEND_STAR_JPG) {
      n = ls_find_starred_dcim_multi(drives, ndrv, finfo, batch);
     } else if (cmd == R5_LS_ROW_SEND_LAST1_JPG) {
      n = ls_find_newest_dcim_multi(drives, ndrv, "JPG", finfo, batch, 1u, 0);
     } else if (cmd == R5_LS_ROW_SEND_LAST5_JPG) {
      n = ls_find_newest_dcim_multi(drives, ndrv, "JPG", finfo, batch, 5u, 0);
     } else if (cmd == R5_LS_ROW_SEND_LAST1_MP4) {
      n = ls_find_newest_mp4_multi(drives, ndrv, finfo, batch);
     }
     g_api.free(finfo);
     ls_execute_transfer(drives[0], cmd, batch, n);
     ls_free(batch);
    }
   }
   STORE(&g_busy, 0u);
   __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
   continue;
  }

  /* 2. Drain auto-send queue (when mode == 边拍边传 JPG) */
  uint32_t rd = LOAD(&g_autoq_rd);
  uint32_t wr = LOAD(&g_autoq_wr);
  if (rd != wr) {
   struct ls_auto_item *it = &g_autoq[rd % LS_AUTOQ_CAP];
   if (LOAD(&it->ready)) {
    struct r5_ls_file_desc one; ls_zero(&one, sizeof(one));
    one.id[0] = 'f'; one.id[1] = '0'; one.id[2] = 0;
    ls_strlcpy(one.path, it->path, sizeof(one.path));
    ls_strlcpy(one.name, it->name, sizeof(one.name));
    ls_strlcpy(one.mime, "image/jpeg", sizeof(one.mime));
    one.size = it->size;
    STORE(&it->ready, 0u);
    STORE(&g_autoq_rd, rd + 1u);
    if (r5_localsend_auto_enabled()) {
     STORE(&g_busy, 1u);
     ls_execute_transfer(one.path[0], R5_LS_ROW_AUTO_JPG, &one, 1u);
     STORE(&g_busy, 0u);
    }
    continue;
   }
  }

  /* Deep futex idle sleep: zero CPU/SD/network cost when idle */
  r5_futex_wait_word(&g_wake_seq, wseq, 5000u, (int (*)(const void *, void *))g_api.nanosleep);
 }
 return 0;
}

static void ls_spawn_thread_if_needed(void) {
 uint32_t z = 0;
 if (!CAS(&g_thread_started, &z, 1u)) return;
 int (*attr_init)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_init");
 int (*attr_detach)(void *, int) = (void *)r5_stage411_dlsym(0, "pthread_attr_setdetachstate");
 int (*attr_stack)(void *, size_t) = (void *)r5_stage411_dlsym(0, "pthread_attr_setstacksize");
 int (*create)(uintptr_t *, const void *, void *(*)(void *), void *) = (void *)r5_stage411_dlsym(0, "pthread_create");
 int (*attr_destroy)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_destroy");
 if (!attr_init || !attr_detach || !attr_stack || !create || !attr_destroy) {
  STORE(&g_thread_started, 0u);
  return;
 }
 uint64_t attr[8]; ls_zero(attr, sizeof(attr));
 uintptr_t tid = 0;
 int rc = -1;
 if (!attr_init(attr)) {
  if (!attr_detach(attr, 1) && !attr_stack(attr, 262144u))
   rc = create(&tid, attr, r5_localsend_thread_main, 0);
  (void)attr_destroy(attr);
 }
 if (rc) STORE(&g_thread_started, 0u);
}

void r5_localsend_boot(void) {
 if (LOAD(&g_boot_done)) return;
 uint32_t m = 0;
 if (!ls_cfg_io(0, &m)) STORE(&g_mode, m);
 STORE(&g_boot_done, 1u);
 if (LOAD(&g_mode) == R5_LS_ROW_AUTO_JPG) ls_spawn_thread_if_needed();
 __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
}

#endif /* !R5_LOCALSEND_HOST_TEST */
