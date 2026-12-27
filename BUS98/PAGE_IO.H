/* RetroCD D68 Win98: page-aligned IFSMgr backing-file transport.
 * Compiled verbatim by BUS98/RCDBUS.C and the portable native mock.
 * Dependencies: NTSTATUS, ULONG, PUCHAR, PRCD_R0_PAGE_CACHE,
 * RCD_R0_PAGE_BYTES, gRcdFileRead, RtlCopyMemory, STATUS_*.
 * Never call from an IOS IOP stack: the only caller is the deferred worker.
 */
#ifndef RETROCD_D68_PAGE_IO_H
#define RETROCD_D68_PAGE_IO_H

static NTSTATUS
RcdReadR0Aligned(ULONG Handle, ULONG FileSize, ULONG Offset,
                 PUCHAR Dest, ULONG Length, PRCD_R0_PAGE_CACHE Cache)
{
    ULONG cursor;
    ULONG pageOffset;
    ULONG withinPage;
    ULONG toCopy;
    ULONG got;

    if (Handle == 0 || Dest == NULL || Cache == NULL || Cache->Page == NULL ||
        gRcdFileRead == NULL)
        return STATUS_INVALID_PARAMETER;
    if (Offset > FileSize || Length > FileSize - Offset)
        return STATUS_END_OF_FILE;

    cursor = Offset;
    while (Length != 0) {
        pageOffset = cursor & ~(RCD_R0_PAGE_BYTES - 1UL);
        withinPage = cursor - pageOffset;
        if (!Cache->HasPage || Cache->FileHandle != Handle ||
            Cache->PageOffset != pageOffset) {
            got = 0;
#ifdef RCD_PAGE_IO_PROFILE
            RCD_PAGE_IO_PROFILE(Cache, RCD_R0_PAGE_BYTES);
#endif
            if (gRcdFileRead(Handle, Cache->Page, RCD_R0_PAGE_BYTES,
                             pageOffset, &got) == 0 ||
                got == 0 || got > RCD_R0_PAGE_BYTES)
                return STATUS_UNSUCCESSFUL;
            Cache->FileHandle = Handle;
            Cache->PageOffset = pageOffset;
            Cache->ValidBytes = got;
            Cache->HasPage = TRUE;
        }
        toCopy = RCD_R0_PAGE_BYTES - withinPage;
        if (toCopy > Length)
            toCopy = Length;
        if (withinPage > Cache->ValidBytes ||
            toCopy > Cache->ValidBytes - withinPage)
            return STATUS_END_OF_FILE;
        RtlCopyMemory(Dest, Cache->Page + withinPage, toCopy);
        cursor += toCopy;
        Dest += toCopy;
        Length -= toCopy;
    }
    return STATUS_SUCCESS;
}

#endif
