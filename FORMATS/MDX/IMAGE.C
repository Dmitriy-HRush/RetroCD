#include "IMAGE.H"
#include "BYTES.H"
#include <string.h>

static int range_ok(RCD_MDX_U32 pos, RCD_MDX_U32 size,
                    RCD_MDX_U32 limit)
{
    return pos <= limit && size <= limit - pos;
}

int RcdMdxHasMagic(const RCD_MDX_U8 *bytes)
{
    static const RCD_MDX_U8 magic[16] = {
        'M', 'E', 'D', 'I', 'A', ' ', 'D', 'E',
        'S', 'C', 'R', 'I', 'P', 'T', 'O', 'R'
    };
    unsigned int i;

    if (!bytes)
        return 0;
    for (i = 0; i < 16; ++i) {
        if (bytes[i] != magic[i])
            return 0;
    }
    return 1;
}

int RcdMdxParsePlainDescriptor(const RCD_MDX_U8 *desc,
                              RCD_MDX_U32 length,
                              RCD_MDX_U32 imageBytes,
                              RCD_MDX_IMAGE *image)
{
    RCD_MDX_U32 session, tracks, blocks, i, off, footer, dataTrack;
    RCD_MDX_U32 count, size, payloadOffset, group, tableRel, base;

    if (sizeof(RCD_MDX_U32) != 4 || sizeof(RCD_MDX_U16) != 2 ||
        !desc || !image || !range_ok(0, 0x60, length) ||
        !RcdMdxHasMagic(desc) || desc[16] != 2)
        return RCD_MDX_BAD_FORMAT;
    if (RcdMdxLe16(desc + 0x14) != 1 || RcdMdxLe16(desc + 0x12) > 2)
        return RCD_MDX_UNSUPPORTED;
    session = RcdMdxLe32(desc + 0x50);
    if (!range_ok(session, 0x20, length))
        return RCD_MDX_BOUNDS;
    blocks = desc[session + 10];
    tracks = RcdMdxLe32(desc + session + 0x14);
    if (blocks == 0 || !range_ok(tracks, blocks * 0x50, length))
        return RCD_MDX_BOUNDS;
    dataTrack = 0;
    for (i = 0; i < blocks; ++i) {
        off = tracks + i * 0x50;
        if (desc[off + 4] >= 1 && desc[off + 4] <= 99) {
            if (dataTrack)
                return RCD_MDX_UNSUPPORTED;
            dataTrack = off;
        }
    }
    if (!dataTrack)
        return RCD_MDX_UNSUPPORTED;
    size = RcdMdxLe16(desc + dataTrack + 0x10);
    if (desc[dataTrack] == 2 && size == 2048 &&
        desc[dataTrack + 1] == 0)
        payloadOffset = 0;
    else if (desc[dataTrack] == 2 && size == 2144 &&
             desc[dataTrack + 1] == 8)
        /* MODE1/2048 followed by 96 bytes of subchannel data. */
        payloadOffset = 0;
    else if ((desc[dataTrack] & 7U) == 4U && size == 2336 &&
             desc[dataTrack + 1] == 0)
        payloadOffset = 8; /* XA subheader precedes Form 1 user data */
    else
        return RCD_MDX_UNSUPPORTED;
    if (RcdMdxLe32(desc + dataTrack + 0x2c) != 0)
        return RCD_MDX_UNSUPPORTED;
    base = RcdMdxLe32(desc + dataTrack + 0x28);
    footer = RcdMdxLe32(desc + dataTrack + 0x34);
    if (RcdMdxLe32(desc + dataTrack + 0x30) != 1 ||
        !range_ok(footer, 0x20, length))
        return RCD_MDX_BOUNDS;
    if (desc[footer + 4] & ~1U)
        return RCD_MDX_UNSUPPORTED;
    if (RcdMdxLe32(desc + footer + 0x14) != 0)
        return RCD_MDX_UNSUPPORTED;
    count = RcdMdxLe32(desc + footer + 0x10);
    if (!count || count > 0x7fffffffU / size)
        return RCD_MDX_UNSUPPORTED;
    if (base >= imageBytes)
        return RCD_MDX_BOUNDS;
    memset(image, 0, sizeof(*image));
    image->ImageBytes = imageBytes;
    image->BaseOffset = base;
    image->SectorBytes = 2048;
    image->RawSectorBytes = size;
    image->PayloadOffset = payloadOffset;
    image->SectorCount = count;
    image->GroupSectors = 1;
    image->GroupCount = count;
    if (desc[footer + 4] & 1) {
        /* A group contains complete physical frames, including SUB96.
         * Cooked MODE2/2336 stays on the multi-track path. */
        if (size != 2048U && size != 2144U)
            return RCD_MDX_UNSUPPORTED;
        group = RcdMdxLe32(desc + footer + 0x0c);
        if (!group || group > RCD_MDX_GROUP_BUFFER / size)
            return RCD_MDX_UNSUPPORTED;
        tableRel = RcdMdxLe32(desc + footer + 0x18);
        if (RcdMdxLe32(desc + footer + 0x1c) != 0 ||
            tableRel > imageBytes - base)
            return RCD_MDX_BOUNDS;
        image->GroupSectors = group;
        image->GroupCount = count / group + ((count % group) != 0);
        image->TableOffset = base + tableRel;
    } else if (!range_ok(base, count * size, imageBytes)) {
        return RCD_MDX_BOUNDS;
    }
    return RCD_MDX_OK;
}

int RcdMdxBuildIndex(RCD_MDX_IMAGE *image,
                     const RCD_MDX_U8 *table, RCD_MDX_U32 bytes,
                     RCD_MDX_GROUP *groups, RCD_MDX_U32 capacity)
{
    RCD_MDX_U32 i, value, position, n, physicalBytes;
    RCD_MDX_GROUP *entry;
    if (!image || !table || !groups || !image->TableOffset ||
        !image->SectorCount || !image->SectorBytes ||
        !image->RawSectorBytes ||
        image->PayloadOffset > image->RawSectorBytes ||
        image->SectorBytes > image->RawSectorBytes - image->PayloadOffset ||
        !image->GroupSectors ||
        image->GroupSectors > RCD_MDX_GROUP_BUFFER / image->RawSectorBytes ||
        image->GroupCount != image->SectorCount / image->GroupSectors +
                             (image->SectorCount % image->GroupSectors != 0) ||
        image->TableOffset <= image->BaseOffset ||
        image->TableOffset >= image->ImageBytes ||
        image->GroupCount > 0x7fffffffU / 2 ||
        bytes != image->GroupCount * 2 || capacity < image->GroupCount)
        return RCD_MDX_BAD_FORMAT;
    position = image->BaseOffset;
    for (i = 0; i < image->GroupCount; ++i) {
        value = RcdMdxLe16(table + i * 2);
        entry = &groups[i];
        entry->Position = position;
        entry->Fill = 0;
        entry->StoredBytes = 0;
        if (value & 0x8000U) {
            /* Only 0x80xx encodes a fill byte in this layout. */
            if (value & 0x7f00U)
                return RCD_MDX_UNSUPPORTED;
            entry->Method = RCD_MDX_RLE;
            entry->Fill = (RCD_MDX_U8)(value & 255);
            continue;
        }
        n = image->SectorCount - i * image->GroupSectors;
        if (n > image->GroupSectors)
            n = image->GroupSectors;
        /* Stored group offsets must include the interleaved SUB bytes. */
        physicalBytes = n * image->RawSectorBytes;
        entry->Method = value ? RCD_MDX_DEFLATE : RCD_MDX_STORED;
        entry->StoredBytes = (RCD_MDX_U16)(value ? value : physicalBytes);
        if (entry->StoredBytes == 0 ||
            !range_ok(position, entry->StoredBytes, image->TableOffset))
            return RCD_MDX_BOUNDS;
        position += entry->StoredBytes;
    }
    image->Groups = groups;
    image->CacheValid = 0;
    return RCD_MDX_OK;
}

void RcdMdxSetBuffers(RCD_MDX_IMAGE *image,
                      RCD_MDX_U8 *cache, RCD_MDX_U8 *compressed)
{
    if (image) {
        image->Cache = cache;
        image->Compressed = compressed;
        image->CacheValid = 0;
    }
}

int RcdMdxReadSector(RCD_MDX_IMAGE *image, RCD_MDX_U32 lba,
                     RCD_MDX_U8 *dest, void *opaque,
                     RCD_MDX_READ_AT readAt, RCD_MDX_INFLATE_RAW inflate)
{
    RCD_MDX_U32 group, sector, sectorsInGroup, length, position;
    const RCD_MDX_GROUP *e;
    if (!image || !dest || !readAt || lba >= image->SectorCount)
        return RCD_MDX_BOUNDS;
    if (!image->TableOffset) {
        position = image->BaseOffset +
                   lba * image->RawSectorBytes + image->PayloadOffset;
        return readAt(opaque, position, dest, image->SectorBytes)
             ? RCD_MDX_OK : RCD_MDX_IO;
    }
    if (!image->Groups || !image->Cache || !image->Compressed ||
        !image->GroupSectors || !image->RawSectorBytes ||
        image->GroupSectors > RCD_MDX_GROUP_BUFFER / image->RawSectorBytes ||
        image->PayloadOffset > image->RawSectorBytes ||
        image->SectorBytes > image->RawSectorBytes - image->PayloadOffset)
        return RCD_MDX_BAD_FORMAT;
    group = lba / image->GroupSectors;
    sector = lba % image->GroupSectors;
    if (group >= image->GroupCount) return RCD_MDX_BOUNDS;
    if (!image->CacheValid || image->CachedGroup != group) {
        /* Failed reads/inflate may modify the buffer. Never advertise
         * the previous cached group after attempting a different one. */
        image->CacheValid = 0;
        e = &image->Groups[group];
        sectorsInGroup = image->SectorCount - group * image->GroupSectors;
        if (sectorsInGroup > image->GroupSectors)
            sectorsInGroup = image->GroupSectors;
        length = sectorsInGroup * image->RawSectorBytes;
        if (e->Method == RCD_MDX_RLE) {
            memset(image->Cache, e->Fill, length);
        } else if (e->Method == RCD_MDX_STORED) {
            if (!readAt(opaque, e->Position, image->Cache, length))
                return RCD_MDX_IO;
        } else if (e->Method == RCD_MDX_DEFLATE) {
            if (!inflate || !readAt(opaque, e->Position,
                                    image->Compressed, e->StoredBytes))
                return RCD_MDX_IO;
            if (!inflate(image->Compressed, e->StoredBytes,
                         image->Cache, length))
                return RCD_MDX_INFLATE;
        } else {
            return RCD_MDX_BAD_FORMAT;
        }
        image->CacheValid = 1;
        image->CachedGroup = group;
    }
    memcpy(dest, image->Cache + sector * image->RawSectorBytes +
           image->PayloadOffset, image->SectorBytes);
    return RCD_MDX_OK;
}

int RcdMdxImageHasSub(const RCD_MDX_IMAGE *image)
{
    return image && (image->RawSectorBytes==2144U ||
           image->RawSectorBytes==2432U || image->RawSectorBytes==2448U);
}

int RcdMdxReadSub(RCD_MDX_IMAGE *image,RCD_MDX_U32 lba,
                  RCD_MDX_U8 *sub96,void *opaque,
                  RCD_MDX_READ_AT readAt,RCD_MDX_INFLATE_RAW inflate)
{
    RCD_MDX_U32 bytes,offset;
    int rc;
    if(!image || !sub96 || !readAt)return RCD_MDX_BAD_FORMAT;
    if(lba>=image->SectorCount)return RCD_MDX_BOUNDS;
    if(!RcdMdxImageHasSub(image))return RCD_MDX_UNSUPPORTED;
    /* Mount validators bound the stored frame. Also check the plain
     * byte range here, before using the original sector reader. */
    if(!image->TableOffset &&
       (image->BaseOffset>image->ImageBytes ||
        lba>=(image->ImageBytes-image->BaseOffset)/image->RawSectorBytes))
        return RCD_MDX_BOUNDS;
    bytes=image->SectorBytes;offset=image->PayloadOffset;
    image->SectorBytes=96U;
    image->PayloadOffset=image->RawSectorBytes-96U;
    rc=RcdMdxReadSector(image,lba,sub96,opaque,readAt,inflate);
    image->SectorBytes=bytes;image->PayloadOffset=offset;
    return rc;
}

/* No speculative read-ahead: only combine the sectors in this READ request.
 * In particular do not use this for compressed groups or interleaved
 * 2144/2336-byte MDX. The caller must opt out for StarForce/DPM reads.
 * Validate 32-bit file offsets and the actual backing-file boundary. */
int RcdMdxReadFlatBlocks(const RCD_MDX_IMAGE *image, RCD_MDX_U32 lba,
                         RCD_MDX_U32 blocks, RCD_MDX_U8 *dest,
                         void *opaque, RCD_MDX_READ_AT readAt)
{
    RCD_MDX_U32 fileOffset, bytes;
    if (!image || !dest || !readAt || blocks == 0)
        return RCD_MDX_BOUNDS;
    if (image->TableOffset != 0 || image->SectorBytes != 2048U ||
        image->RawSectorBytes != 2048U || image->PayloadOffset != 0)
        return RCD_MDX_UNSUPPORTED;
    if (blocks > RCD_MDX_FLAT_BATCH_SECTORS ||
        lba >= image->SectorCount ||
        blocks > image->SectorCount - lba ||
        lba > (0xFFFFFFFFU - image->BaseOffset) / 2048U)
        return RCD_MDX_BOUNDS;
    fileOffset = image->BaseOffset + lba * 2048U;
    bytes = blocks * 2048U;
    if (fileOffset > image->ImageBytes ||
        bytes > image->ImageBytes - fileOffset)
        return RCD_MDX_BOUNDS;
    return readAt(opaque, fileOffset, dest, bytes) ?
           RCD_MDX_OK : RCD_MDX_IO;
}

/* Bounded physical-range reader for ordinary MODE1/2144 MDX. The
 * trailing 96 bytes are not part of the cooked 2048-byte payload.
 * Do not look ahead beyond the caller's READ(10/12) range.
 * This helper performs no sector-error or DPM policy decisions. */
int RcdMdxReadStride2144Blocks(const RCD_MDX_IMAGE *image,
                               RCD_MDX_U32 lba, RCD_MDX_U32 blocks,
                               RCD_MDX_U8 *dest, RCD_MDX_U8 *scratch,
                               RCD_MDX_U32 scratchBytes,
                               void *opaque, RCD_MDX_READ_AT readAt)
{
    RCD_MDX_U32 offset, physicalBytes, i;
    if (!image || !dest || !scratch || !readAt || blocks == 0)
        return RCD_MDX_BOUNDS;
    if (image->TableOffset != 0 || image->SectorBytes != 2048U ||
        image->RawSectorBytes != 2144U || image->PayloadOffset != 0U)
        return RCD_MDX_UNSUPPORTED;
    if (blocks > RCD_MDX_STRIDE2144_BATCH_SECTORS ||
        scratchBytes < blocks * 2144U ||
        lba >= image->SectorCount ||
        blocks > image->SectorCount - lba ||
        lba > (0xffffffffU - image->BaseOffset) / 2144U)
        return RCD_MDX_BOUNDS;
    offset = image->BaseOffset + lba * 2144U;
    physicalBytes = blocks * 2144U;
    if (offset > image->ImageBytes ||
        physicalBytes > image->ImageBytes - offset)
        return RCD_MDX_BOUNDS;
    if (!readAt(opaque, offset, scratch, physicalBytes))
        return RCD_MDX_IO;
    for (i = 0; i < blocks; ++i)
        memcpy(dest + i * 2048U, scratch + i * 2144U, 2048U);
    return RCD_MDX_OK;
}
