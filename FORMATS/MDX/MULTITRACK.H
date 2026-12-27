#ifndef RCDMDX_MULTI_H
#define RCDMDX_MULTI_H

#include "IMAGE.H"

/* Experimental read-only multi-track MDX 2.x core. No OS calls, allocator,
 * or linker dependencies; caller owns bounded working buffers. Existing
 * RCD_MDX_IMAGE and v2 mount packet remain binary-identical. */
#define RCD_MDX_MULTI_MAX_TRACKS 99U
#define RCD_MDX_MULTI_NO_TRACK 0xffffffffU
#define RCD_MDX_MULTI_MAX_ERROR_LBAS 8192U

typedef struct RCD_MDX_MULTI_TRACK_TAG {
    RCD_MDX_U32 Number;
    RCD_MDX_U32 DiscLba;   /* first stored sector (not necessarily INDEX 01) */
    RCD_MDX_U32 Index01Lba; /* TOC track start; may follow stored pregap */
    RCD_MDX_U32 Audio;
    RCD_MDX_U32 TableBytes;   /* compressed zlib table, or zero */
    RCD_MDX_IMAGE Image;      /* one track-local random-access image */
} RCD_MDX_MULTI_TRACK;

typedef struct RCD_MDX_MULTI_DISC_TAG {
    RCD_MDX_U32 ImageBytes;
    RCD_MDX_U32 FooterOffset;
    RCD_MDX_U32 LeadOutLba;
    RCD_MDX_U32 TrackCount;
    RCD_MDX_MULTI_TRACK Tracks[RCD_MDX_MULTI_MAX_TRACKS];
} RCD_MDX_MULTI_DISC;

typedef int (*RCD_MDX_INFLATE_ZLIB)(const RCD_MDX_U8 *source,
                                    RCD_MDX_U32 sourceBytes,
                                    RCD_MDX_U8 *dest,
                                    RCD_MDX_U32 destBytes);

typedef struct RCD_MDX_MULTI_READER_TAG {
    const RCD_MDX_MULTI_DISC *Disc;
    RCD_MDX_U32 ActiveTrack;
    RCD_MDX_IMAGE Image;
    RCD_MDX_GROUP *Groups;
    RCD_MDX_U32 GroupCapacity;
    RCD_MDX_U8 *Table;
    RCD_MDX_U32 TableCapacity;
    RCD_MDX_U8 *PackedTable;
    RCD_MDX_U32 PackedCapacity;
    RCD_MDX_U8 *Cache;
    RCD_MDX_U8 *Compressed;
    void *Context;
    RCD_MDX_READ_AT ReadAt;
    RCD_MDX_INFLATE_RAW InflateRaw;
    RCD_MDX_INFLATE_ZLIB InflateZlib;
} RCD_MDX_MULTI_READER;

/* Separate logical-to-physical mapping for a validated pure Audio CD.
 * Candidate detection does NOT prove alignment. Caller must confirm the
 * nonzero shift independently (e.g. original Q) before using the map.
 * No mount ABI or existing descriptor/reader structure changes. */
typedef struct RCD_MDX_AUDIO_MAP_TAG {
    const RCD_MDX_MULTI_DISC *Disc;
    RCD_MDX_U32 LogicalEnd;
    RCD_MDX_U32 PhysicalEnd;
    RCD_MDX_U32 Shift;
} RCD_MDX_AUDIO_MAP;

int RcdMdxAudioMapCandidate(const RCD_MDX_MULTI_DISC *disc,
                            RCD_MDX_U32 *shift);
int RcdMdxAudioMapInit(const RCD_MDX_MULTI_DISC *disc,
                      RCD_MDX_U32 confirmedShift,RCD_MDX_AUDIO_MAP *map);
int RcdMdxAudioMapTrackStart(const RCD_MDX_AUDIO_MAP *map,
                             RCD_MDX_U32 track,RCD_MDX_U32 *logicalStart);
int RcdMdxAudioMapRead(const RCD_MDX_AUDIO_MAP *map,
                       RCD_MDX_MULTI_READER *reader,RCD_MDX_U32 logicalLba,
                       RCD_MDX_U8 *dest,RCD_MDX_U32 destCapacity,
                       RCD_MDX_U32 *written);

/* Explicit opt-in pure audio parser and Q alignment confirmation. */
int RcdMdxMultiParseAudio(const RCD_MDX_U8 *desc,RCD_MDX_U32 descBytes,
                          RCD_MDX_U32 imageBytes,RCD_MDX_U32 footerOffset,
                          RCD_MDX_MULTI_DISC *disc);
int RcdMdxAudioMapReadSub(const RCD_MDX_AUDIO_MAP *map,
                          RCD_MDX_MULTI_READER *reader,RCD_MDX_U32 logicalLba,
                          RCD_MDX_U8 *sub96);
int RcdMdxAudioMapProbe(RCD_MDX_MULTI_READER *reader,
                        RCD_MDX_AUDIO_MAP *confirmed,
                        RCD_MDX_U32 *validQ,RCD_MDX_U32 *ignoredQ);

/* Validate an optional sorted bad-sector extension in an MDX descriptor.
 * Offsets and counts refer to the caller-owned descriptor buffer. */
int RcdMdxMultiErrorMap(const RCD_MDX_U8 *desc, RCD_MDX_U32 descBytes,
                        const RCD_MDX_MULTI_DISC *disc,
                        RCD_MDX_U32 *errorOffset, RCD_MDX_U32 *errorCount);

int RcdMdxMultiParse(const RCD_MDX_U8 *desc, RCD_MDX_U32 descBytes,
                     RCD_MDX_U32 imageBytes, RCD_MDX_U32 footerOffset,
                     RCD_MDX_MULTI_DISC *disc);

int RcdMdxMultiAttach(RCD_MDX_MULTI_READER *reader,
                      const RCD_MDX_MULTI_DISC *disc,
                      RCD_MDX_GROUP *groups, RCD_MDX_U32 groupCapacity,
                      RCD_MDX_U8 *table, RCD_MDX_U32 tableCapacity,
                      RCD_MDX_U8 *packedTable, RCD_MDX_U32 packedCapacity,
                      RCD_MDX_U8 *cache, RCD_MDX_U8 *compressed,
                      void *context, RCD_MDX_READ_AT readAt,
                      RCD_MDX_INFLATE_RAW inflateRaw,
                      RCD_MDX_INFLATE_ZLIB inflateZlib);

int RcdMdxMultiFindTrack(const RCD_MDX_MULTI_DISC *disc,
                         RCD_MDX_U32 discLba, RCD_MDX_U32 *trackIndex);

/* Geometry-only SUB availability, using the confirmed audio map
 * only when supplied (NULL for normal DATA/Mixed Mode). */
int RcdMdxMultiHasSub(const RCD_MDX_MULTI_DISC *disc,
                      const RCD_MDX_AUDIO_MAP *map,RCD_MDX_U32 logicalLba);
int RcdMdxMultiReadSub(RCD_MDX_MULTI_READER *reader,
                       RCD_MDX_U32 discLba,RCD_MDX_U8 *sub96);

/* Output buffer must hold 2048 bytes for data, 2352 for audio.
 * A 150-frame hole between tracks is reported as unsupported; the caller
 * may map it to silence when servicing an audio run. */
int RcdMdxMultiReadSector(RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba, RCD_MDX_U8 *dest,
                          RCD_MDX_U32 destCapacity,
                          RCD_MDX_U32 *written);

#endif
