#ifndef RCDMDX_CORE_H
#define RCDMDX_CORE_H

/* RetroCD 0.75: independent MDX random-access index/sector mapper.
 * No OS calls, cryptographic library, decompressor, or heap allocation.
 * All sizes/offsets in this first version are limited to 32 bits.
 * The embedding layer supplies file I/O and raw-DEFLATE implementation.
 * C89; unsigned int is assumed to be 32 bits on our x86 toolchains.
 */

typedef unsigned char RCD_MDX_U8;
typedef unsigned short RCD_MDX_U16;
typedef unsigned int RCD_MDX_U32;

#define RCD_MDX_OK           0
#define RCD_MDX_BAD_FORMAT   1
#define RCD_MDX_BOUNDS       2
#define RCD_MDX_UNSUPPORTED  3
#define RCD_MDX_IO          4
#define RCD_MDX_INFLATE     5
#define RCD_MDX_MAPPED_ERROR 6 /* explicitly unreadable LBA in MDX v2.x */

#define RCD_MDX_STORED   0
#define RCD_MDX_RLE      1
#define RCD_MDX_DEFLATE  2

#define RCD_MDX_GROUP_BUFFER 32768U
/* Never exceed the existing Win95 64-KiB ring-0 file-read limit. */
#define RCD_MDX_FLAT_BATCH_SECTORS 32U
/* Bounded transient scratch: eight physical MODE1/2144 frames (17,152 B).
 * Exclude DPM, compressed and multi-track MDX at each worker caller. */
#define RCD_MDX_STRIDE2144_BATCH_SECTORS 8U
#define RCD_MDX_STRIDE2144_SCRATCH_BYTES \
    (RCD_MDX_STRIDE2144_BATCH_SECTORS * 2144U)

typedef struct RCD_MDX_GROUP_TAG {
    RCD_MDX_U32 Position;
    RCD_MDX_U16 StoredBytes;
    RCD_MDX_U8 Method;
    RCD_MDX_U8 Fill;
} RCD_MDX_GROUP;

typedef struct RCD_MDX_IMAGE_TAG {
    RCD_MDX_U32 ImageBytes;
    RCD_MDX_U32 BaseOffset;
    RCD_MDX_U32 SectorCount;
    RCD_MDX_U32 SectorBytes;     /* logical payload bytes: always 2048 */
    RCD_MDX_U32 RawSectorBytes;  /* physical stride including optional PW96 */
    RCD_MDX_U32 PayloadOffset;   /* 0 for Mode1, 8 for cooked Mode2 Form1 */
    RCD_MDX_U32 GroupSectors;
    RCD_MDX_U32 GroupCount;
    RCD_MDX_U32 TableOffset;
    RCD_MDX_U32 CachedGroup;
    RCD_MDX_GROUP *Groups;
    RCD_MDX_U8 *Cache;
    RCD_MDX_U8 *Compressed;
    int CacheValid;
} RCD_MDX_IMAGE;

typedef int (*RCD_MDX_READ_AT)(void *opaque, RCD_MDX_U32 position,
                               RCD_MDX_U8 *buffer, RCD_MDX_U32 bytes);
typedef int (*RCD_MDX_INFLATE_RAW)(const RCD_MDX_U8 *source,
                                    RCD_MDX_U32 sourceBytes,
                                    RCD_MDX_U8 *dest,
                                    RCD_MDX_U32 destBytes);

/* Exact 16-byte MDX signature comparison, without a CRT memcmp import.
 * BUS98/RCDBUS.C and the plain-descriptor parser use the same check. */
int RcdMdxHasMagic(const RCD_MDX_U8 *bytes);

/* Plain descriptor is [18-byte MDX prefix] + inflated tail. */
int RcdMdxParsePlainDescriptor(const RCD_MDX_U8 *desc,
                               RCD_MDX_U32 descBytes,
                               RCD_MDX_U32 imageBytes,
                               RCD_MDX_IMAGE *image);

/* table: zlib-decompressed little-endian 16-bit entries. */
int RcdMdxBuildIndex(RCD_MDX_IMAGE *image,
                     const RCD_MDX_U8 *table, RCD_MDX_U32 tableBytes,
                     RCD_MDX_GROUP *groups, RCD_MDX_U32 capacity);

/* Work buffers are caller-owned and may be reused per target.
 * Cache stores complete physical frames (including any SUB96); both
 * buffers must have RCD_MDX_GROUP_BUFFER bytes. Reads return payload only. */
void RcdMdxSetBuffers(RCD_MDX_IMAGE *image,
                      RCD_MDX_U8 *cache, RCD_MDX_U8 *compressed);
int RcdMdxReadSector(RCD_MDX_IMAGE *image, RCD_MDX_U32 lba,
                     RCD_MDX_U8 *dest, void *opaque,
                     RCD_MDX_READ_AT readAt, RCD_MDX_INFLATE_RAW inflate);

/* Original interleaved PW96 suffix of an accepted physical frame.
 * No I/O for availability; caller serializes access to the image cache.
 * RcdMdxReadSub restores the original logical payload view. */
int RcdMdxImageHasSub(const RCD_MDX_IMAGE *image);
int RcdMdxReadSub(RCD_MDX_IMAGE *image,RCD_MDX_U32 lba,
                  RCD_MDX_U8 *sub96,void *opaque,
                  RCD_MDX_READ_AT readAt,RCD_MDX_INFLATE_RAW inflate);

/* Optional READ(10/12) worker fast path for a contiguous, uncompressed
 * MODE1/2048 data range. Caller handles DPM policy, sector-error checks,
 * and retrying the unchanged single-sector path on any failure. */
int RcdMdxReadFlatBlocks(const RCD_MDX_IMAGE *image, RCD_MDX_U32 lba,
                         RCD_MDX_U32 blocks, RCD_MDX_U8 *dest,
                         void *opaque, RCD_MDX_READ_AT readAt);

/* Copies only the 2048-byte payload from contiguous 2144-byte frames.
 * Caller owns Scratch, applies existing per-sector error validation and
 * may fall back to RcdMdxReadSector() on a transport error. */
int RcdMdxReadStride2144Blocks(const RCD_MDX_IMAGE *image,
                               RCD_MDX_U32 lba, RCD_MDX_U32 blocks,
                               RCD_MDX_U8 *dest, RCD_MDX_U8 *scratch,
                               RCD_MDX_U32 scratchBytes,
                               void *opaque, RCD_MDX_READ_AT readAt);

#endif
