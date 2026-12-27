#ifndef RCDMDX_MULTI_RUNTIME_H
#define RCDMDX_MULTI_RUNTIME_H

#include "MULTITRACK_MOUNT.H"

/* Both Win9x buses own the same bounded heap-based runtime. Avoids putting
 * up to 99 track descriptors or an active group table on a kernel stack. */
#define RCD_MDX_MULTI_RUNTIME_MAGIC 0x334d4452UL
typedef struct RCD_MDX_MULTI_RUNTIME_TAG {
    RCD_MDX_U32 Magic;
    RCD_MDX_MULTI_DISC *Disc;
    RCD_MDX_MULTI_READER Reader;
    RCD_MDX_AUDIO_MAP AudioMap; /* non-NULL Disc only for isolated v11 */
    RCD_MDX_GROUP *Groups;
    RCD_MDX_U8 *Table;
    RCD_MDX_U8 *Packed;
    RCD_MDX_U8 *Cache;
    RCD_MDX_U8 *Compressed;
    RCD_MDX_U32 *ErrorLbas; /* allocated only for protected MDX v4 */
    RCD_MDX_U32 ErrorCount;
    char AnsiPath[RCD_MDX_MULTI_MOUNT_PATH];
} RCD_MDX_MULTI_RUNTIME;

static VOID RcdMultiFreeRuntime(RCD_MDX_MULTI_RUNTIME *rt);
static RCD_MDX_MULTI_RUNTIME *RcdMultiNewRuntime(
    const RCD_MDX_MULTI_MOUNT *packet,RCD_MDX_U32 packetBytes,
    RCD_MDX_READ_AT readAt);
static int RcdMultiCheckAudio(RCD_MDX_MULTI_RUNTIME *rt,void *io);
static RCD_MDX_U32 RcdMultiLogicalStart(const RCD_MDX_MULTI_RUNTIME *rt,
                                       RCD_MDX_U32 track);
static int RcdMultiReadData(RCD_MDX_MULTI_RUNTIME *rt,
                            RCD_MDX_U32 lba,RCD_MDX_U8 *dest,void *io);
static int RcdMultiHasSub(const RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba);
static int RcdMultiReadSub(RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba,
                           RCD_MDX_U8 *sub96,void *io);
static int RcdMultiBadLba(const RCD_MDX_MULTI_RUNTIME *rt,RCD_MDX_U32 lba);

#endif
