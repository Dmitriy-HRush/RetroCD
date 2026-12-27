/* RetroCD 0.80-dev23: sliding 4-KiB-aligned Win98 cooked-file transport.
 * Opt-in for ISO and mapped CUE/BIN, CCD, NRG, MDF/MDS on READ(10/12).
 * SCSI raw/CD-DA and compressed MDX stay on their original paths.
 * The DEV19 CcdBatch* fields and the stable 4-KiB fallback are preserved.
 *
 * All IFSMgr callback offsets/lengths are 4-KiB aligned, and the bounce
 * buffer is nonpaged and 4-KiB aligned as required by the Win98 interface.
 * Caller offsets for raw frames may be unaligned. On a cache miss, the
 * physical read begins at the nearest preceding 4-KiB boundary, not the
 * preceding 32-KiB boundary. It reads up to 32 KiB, with a planned final
 * partial block rounded up to 4 KiB. Cache hits use the actual byte range;
 * adjacent blocks may therefore start at different 4-KiB boundaries.
 * Any failure or insufficient short read permanently selects
 * the unchanged 4-KiB reader for this one deferred work request.
 * No sector validation, SCSI sense or error map is performed in this layer.
 */
#ifndef RETROCD_080_DEV23_BLOCK_BATCH_IO_H
#define RETROCD_080_DEV23_BLOCK_BATCH_IO_H

#define RCD_CCD_BATCH_BYTES (8UL * RCD_R0_PAGE_BYTES)

#ifndef RCD_CCD_FILE_READ98
#define RCD_CCD_FILE_READ98(Cache,Handle,Buffer,Bytes,Offset,Got) \
    gRcdFileRead((Handle),(Buffer),(Bytes),(Offset),(Got))
#endif
#ifndef RCD_CCD_COPY98
#define RCD_CCD_COPY98(Cache,Dest,Source,Bytes) \
    RtlCopyMemory((Dest),(Source),(Bytes))
#endif
#ifndef RCD_CCD_CPU_FALLBACK98
#define RCD_CCD_CPU_FALLBACK98(Cache) ((void)0)
#endif
#ifndef RCD_CCD_CPU_FILL98
#define RCD_CCD_CPU_FILL98(Cache,Got) ((void)0)
#endif
#ifndef RCD_CCD_CPU_HIT98
#define RCD_CCD_CPU_HIT98(Cache) ((void)0)
#endif

static NTSTATUS
RcdReadR0CcdBatched98(ULONG Handle, ULONG FileSize, ULONG Offset,
                      PUCHAR Dest, ULONG Length, ULONG PlannedEnd,
                      PRCD_R0_PAGE_CACHE Cache)
{
    ULONG cursor;
    ULONG pageOffset;
    ULONG withinPage;
    ULONG toCopy;
    ULONG got;
    ULONG requestBytes;
    ULONG bytesToEnd;
    BOOLEAN needRead;

    if (Cache == NULL || Dest == NULL || Handle == 0 ||
        Cache->Page == NULL || gRcdFileRead == NULL)
        return STATUS_INVALID_PARAMETER;
    if (Offset > FileSize || Length > FileSize - Offset)
        return STATUS_END_OF_FILE;
    if (PlannedEnd < Offset + Length || PlannedEnd > FileSize)
        PlannedEnd = FileSize;
    if (!Cache->CcdBatchAllowed || Cache->CcdBatchDisabled) {
        RCD_CCD_CPU_FALLBACK98(Cache);
        return RcdReadR0Aligned(Handle, FileSize, Offset,
                                Dest, Length, Cache);
    }

    if (Cache->CcdBatchPage == NULL) {
        Cache->CcdBatchAllocation = (PUCHAR)ExAllocatePool(
            NonPagedPool, RCD_CCD_BATCH_BYTES + RCD_R0_PAGE_BYTES - 1UL);
        if (Cache->CcdBatchAllocation == NULL) {
            Cache->CcdBatchDisabled = TRUE;
            RCD_CCD_CPU_FALLBACK98(Cache);
            return RcdReadR0Aligned(Handle, FileSize, Offset,
                                    Dest, Length, Cache);
        }
        Cache->CcdBatchPage = (PUCHAR)(
            ((ULONG)Cache->CcdBatchAllocation + RCD_R0_PAGE_BYTES - 1UL)
            & ~(RCD_R0_PAGE_BYTES - 1UL));
    }

    cursor = Offset;
    while (Length != 0) {
        needRead = !Cache->CcdBatchHasPage ||
                   Cache->CcdBatchHandle != Handle ||
                   cursor < Cache->CcdBatchOffset ||
                   cursor - Cache->CcdBatchOffset >= Cache->CcdBatchValidBytes;
        if (needRead && Cache->CcdBatchHasPage &&
            Cache->CcdBatchHandle == Handle &&
            Cache->CcdBatchValidBytes < Cache->CcdBatchReadBytes &&
            cursor >= Cache->CcdBatchOffset &&
            cursor - Cache->CcdBatchOffset >= Cache->CcdBatchValidBytes) {
            /* A previous large read returned short. Do not issue a new
             * overlapping large read for its missing tail: recover via
             * the established 4-KiB transport, as before DEV23. */
            Cache->CcdBatchDisabled = TRUE;
            Cache->CcdBatchHasPage = FALSE;
            RCD_CCD_CPU_FALLBACK98(Cache);
            return RcdReadR0Aligned(Handle, FileSize, cursor,
                                    Dest, Length, Cache);
        }
        if (needRead) {
            /* Moving 4-KiB start removes up to 28 KiB of irrelevant
             * prefix from each fresh 32-KiB raw-frame window. */
            pageOffset = cursor & ~(RCD_R0_PAGE_BYTES - 1UL);
            withinPage = cursor - pageOffset;
            toCopy = RCD_CCD_BATCH_BYTES - withinPage;
            if (toCopy > Length)
                toCopy = Length;
            bytesToEnd = PlannedEnd - pageOffset;
            requestBytes = bytesToEnd >= RCD_CCD_BATCH_BYTES ?
                           RCD_CCD_BATCH_BYTES :
                           ((bytesToEnd + RCD_R0_PAGE_BYTES - 1UL) &
                            ~(RCD_R0_PAGE_BYTES - 1UL));
            if (requestBytes == 0 ||
                requestBytes > RCD_CCD_BATCH_BYTES ||
                requestBytes < withinPage + toCopy) {
                Cache->CcdBatchDisabled = TRUE;
                Cache->CcdBatchHasPage = FALSE;
                RCD_CCD_CPU_FALLBACK98(Cache);
                return RcdReadR0Aligned(Handle, FileSize, cursor,
                                        Dest, Length, Cache);
            }
            got = 0;
#ifdef RCD_PAGE_IO_PROFILE
            RCD_PAGE_IO_PROFILE(Cache, requestBytes);
#endif
            if (RCD_CCD_FILE_READ98(Cache, Handle, Cache->CcdBatchPage,
                                    requestBytes, pageOffset, &got) == 0 ||
                got == 0 || got > requestBytes) {
                Cache->CcdBatchDisabled = TRUE;
                Cache->CcdBatchHasPage = FALSE;
                RCD_CCD_CPU_FALLBACK98(Cache);
                return RcdReadR0Aligned(Handle, FileSize, cursor,
                                        Dest, Length, Cache);
            }
            Cache->CcdBatchHandle = Handle;
            Cache->CcdBatchOffset = pageOffset;
            Cache->CcdBatchValidBytes = got;
            Cache->CcdBatchReadBytes = requestBytes;
            Cache->CcdBatchHasPage = TRUE;
            RCD_CCD_CPU_FILL98(Cache, got);
        } else {
            /* Sliding windows are not indexed by a 32-KiB mask: consume
             * the remaining valid portion before selecting a new page. */
            withinPage = cursor - Cache->CcdBatchOffset;
            toCopy = Cache->CcdBatchValidBytes - withinPage;
            if (toCopy > Length)
                toCopy = Length;
            RCD_CCD_CPU_HIT98(Cache);
        }
        if (withinPage > Cache->CcdBatchValidBytes ||
            toCopy > Cache->CcdBatchValidBytes - withinPage) {
            /* The caller's requested bytes are inside FileSize. A short
             * large read may reflect an IFSMgr size restriction; retry
             * only the unfilled tail through the stable D68 path. */
            Cache->CcdBatchDisabled = TRUE;
            Cache->CcdBatchHasPage = FALSE;
            RCD_CCD_CPU_FALLBACK98(Cache);
            return RcdReadR0Aligned(Handle, FileSize, cursor,
                                    Dest, Length, Cache);
        }
        RCD_CCD_COPY98(Cache, Dest, Cache->CcdBatchPage + withinPage,
                       toCopy);
        cursor += toCopy;
        Dest += toCopy;
        Length -= toCopy;
    }
    return STATUS_SUCCESS;
}
#endif
