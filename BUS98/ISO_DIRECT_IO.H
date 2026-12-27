/* RetroCD 0.80-dev22: Win98 ISO direct-to-window page-aligned transport.
 * The caller owns an exclusively Filling read-ahead window. On any error
 * the caller refills the same unpublished window via DEV20's 32-KiB path.
 * This helper never changes the file cache mode or SCSI error policy.
 */
#ifndef RETROCD_080_DEV22_ISO_DIRECT_IO_H
#define RETROCD_080_DEV22_ISO_DIRECT_IO_H

static NTSTATUS
RcdReadR0IsoDirect98(ULONG Handle, ULONG FileSize, ULONG Offset,
                     PUCHAR Dest, ULONG Length, PRCD_R0_PAGE_CACHE Cache)
{
    ULONG copied;
    ULONG chunk;
    ULONG got;

    if (Cache == NULL || Dest == NULL || Handle == 0 ||
        gRcdFileRead == NULL ||
        (((ULONG)Dest | Offset | Length) & (RCD_R0_PAGE_BYTES - 1UL)) != 0 ||
        Offset > FileSize || Length > FileSize - Offset || Length == 0)
        return STATUS_INVALID_PARAMETER;

    copied = 0;
    while (copied < Length) {
        chunk = Length - copied;
        if (chunk > RCD_CCD_BATCH_BYTES)
            chunk = RCD_CCD_BATCH_BYTES;
        got = 0;
#ifdef RCD_PAGE_IO_PROFILE
        RCD_PAGE_IO_PROFILE(Cache, chunk);
#endif
        if (!RCD_CCD_FILE_READ98(Cache, Handle, Dest + copied,
                                 chunk, Offset + copied, &got) ||
            got != chunk)
            return STATUS_UNSUCCESSFUL;
        copied += chunk;
    }
    return STATUS_SUCCESS;
}
#endif
