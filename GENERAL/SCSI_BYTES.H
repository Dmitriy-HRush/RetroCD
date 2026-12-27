/* NT05b.1: shared SCSI byte helpers. Requires only x86 DDK scalar types.
 * No SRB, state, allocation, I/O or OS-specific API dependencies.
 * Preserve the original Win9x unsigned arithmetic and binary MSF encoding. */
#ifndef RCD_GENERAL_SCSI_BYTES_H
#define RCD_GENERAL_SCSI_BYTES_H

static USHORT
RcdGetBe16(const UCHAR *P)
{
    return (USHORT)(((USHORT)P[0] << 8) | P[1]);
}

static ULONG
RcdGetBe32(const UCHAR *P)
{
    return ((ULONG)P[0] << 24) | ((ULONG)P[1] << 16) |
           ((ULONG)P[2] << 8) | P[3];
}

static VOID
RcdPutBe16(PUCHAR P, USHORT V)
{
    P[0] = (UCHAR)(V >> 8);
    P[1] = (UCHAR)V;
}

static VOID
RcdPutBe32(PUCHAR P, ULONG V)
{
    P[0] = (UCHAR)(V >> 24);
    P[1] = (UCHAR)(V >> 16);
    P[2] = (UCHAR)(V >> 8);
    P[3] = (UCHAR)V;
}

static VOID
RcdLbaToMsf(ULONG Lba, PUCHAR Address)
{
    ULONG frames;
    ULONG minutes;
    ULONG seconds;

    frames = Lba + 150;
    minutes = frames / (60 * 75);
    frames %= (60 * 75);
    seconds = frames / 75;
    frames %= 75;

    Address[0] = 0;
    Address[1] = (UCHAR)minutes;
    Address[2] = (UCHAR)seconds;
    Address[3] = (UCHAR)frames;
}

#endif /* RCD_GENERAL_SCSI_BYTES_H */
