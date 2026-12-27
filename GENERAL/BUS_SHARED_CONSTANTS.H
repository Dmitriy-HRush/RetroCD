/* Shared RetroCD Win95/Win98/ME bus constants.
 * Each literal was identical in the two 0.85 backends.
 * Do not change these without checking PDR and user-mode ABI consumers. */
#ifndef RCD_BUS_SHARED_CONSTANTS_H
#define RCD_BUS_SHARED_CONSTANTS_H

#define RCD_BUS_SIGNATURE 0x42534452UL  /* "RDSB" */
#define RCD_DT_COOKIE 0x0000015BUL
#define RCD_DT_UNIT_COUNT 8UL
#define RCD_KIND_FDO 1UL
#define RCD_KIND_PDO 2UL
#define RCD_KIND_CONTROL 3UL
#define RCD_DIAG_SIGNATURE 0x47444352UL  /* "RCDG" */
#define RCD_DIAG_VERSION 0x00006605UL
#define RCD_DIAG_DWORDS 17UL
#define RCD_PERSIST_SIGNATURE 0x31444352UL  /* "RCD1" */
#define RCD_PERSIST_VERSION 1UL
#define RCD_SECTOR_SIZE 2048UL
#define RCD_READ_CHUNK 0x00010000UL
#define RCD_CUE_BATCH_FRAMES 16UL
#define RCD_CUE_RAW_FRAME 2352UL

#endif
