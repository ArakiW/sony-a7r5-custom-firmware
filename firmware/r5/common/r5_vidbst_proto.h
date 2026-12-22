#ifndef R5_VIDBST_PROTO_H
#define R5_VIDBST_PROTO_H

#include <stdint.h>

/* Ver. 4.19 Video + Burst Control Protocol (AP <-> CP over 0xE7 IPC, and eMMC VIDBST.BIN) */
#define VIDB_MAGIC            0x42444956u /* "VIDB" little-endian */
#define VIDB_VERSION          1u

#define VIDB_IPC_TAG          0xe7u
#define VIDB_IPC_VER          1u
#define VIDB_OP_SET_CFG       1u          /* AP -> CP, 24 bytes */
#define VIDB_SET_CFG_LEN      24u

#define VIDB_F_RAW_BIT        (1u << 0)   /* Apply raw_bit_mode (0..2) */
#define VIDB_F_BURST_BOOST    (1u << 1)   /* Apply elec_burst_boost (0..1) */
#define VIDB_F_OPENGATE       (1u << 2)   /* Apply og_enable (0..2) */
#define VIDB_F_DSQ            (1u << 3)   /* Apply dsq_mode (0..8) */
#define VIDB_F_ALL            0x0fu

/* RAW Bit-Depth Mode (0x0643) */
#define VIDB_RAWBIT_AUTO      0u          /* Stock automatic 14-bit / 12-bit */
#define VIDB_RAWBIT_14BIT     1u          /* Force 14-bit ADC (0xa000 / 0xa030) */
#define VIDB_RAWBIT_12BIT     2u          /* Force 12-bit ADC (0xa100 / 0xa130) */
#define VIDB_RAWBIT_COUNT     3u

/* Electronic Burst Boost (0x0644) */
#define VIDB_BURST_STOCK      0u          /* Stock interval caps */
#define VIDB_BURST_ELEC_BOOST 1u          /* Lift Elec Hi+ APS-C & 12-bit caps (Mech locked <=10fps) */
#define VIDB_BURST_COUNT      2u

/* Native Video Aspect / Open Gate (0x0642) */
#define VIDB_OG_OFF           0u          /* Stock 16:9 4K (3840x2160) & 8K */
#define VIDB_OG_ON            1u          /* 3:2 Full-Frame Open Gate 3840x2560 (24/25/30p) */
#define VIDB_OG_W235          2u          /* 2.35:1 Native Widescreen 3840x1632 (24/25/30/50/60p) */
#define VIDB_OG_COUNT         3u

/* Anamorphic De-Squeeze Display (0x0645) */
#define VIDB_DSQ_OFF          0u          /* 3:2 / Off */
#define VIDB_DSQ_COUNT        9u          /* 0:Off/3:2, 1:2:1, 2:2.25:1, 3:2.4:1, 4:2.55:1, 5:1.33V, 6:1.5V, 7:1.6V, 8:1.7V */

/* Persistent eMMC file format (/usr/data/lut/VIDBST.BIN, 32 bytes) */
#define VIDB_FILE_SIZE        32u

struct r5_vidbst_file {
    uint32_t magic;            /* +0  VIDB_MAGIC */
    uint32_t version;          /* +4  VIDB_VERSION (1) */
    uint32_t crc32;            /* +8  FNV-1a checksum over [0..32) with crc32=0 */
    uint8_t  og_enable;        /* +12 0..1 */
    uint8_t  raw_bit_mode;     /* +13 0..2 */
    uint8_t  elec_burst_boost; /* +14 0..1 */
    uint8_t  dsq_mode;         /* +15 0..8 */
    uint8_t  reserved[16];     /* +16..31 zero */
};

_Static_assert(sizeof(struct r5_vidbst_file) == VIDB_FILE_SIZE, "r5_vidbst_file must be 32 bytes");

#endif
