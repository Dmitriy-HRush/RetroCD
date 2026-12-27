/* NT05b.2: shared fixed-format Sense Data encoder. No SRB or state policy.
 * Default zeroing is the original Win9x RtlZeroMemory; a miniport may
 * supply RCD_SENSE_ZERO(Buffer, Length) to keep its existing zero helper.
 * Requires the shared RcdPutBe32 declaration from SCSI_BYTES.H. */
#ifndef RCD_GD3_RCDFILLSENSEEX_H
#define RCD_GD3_RCDFILLSENSEEX_H
#define RCD_MMC_SENSE_BYTES 18UL
static VOID
RcdFillSenseEx(PUCHAR Buffer, ULONG Length, UCHAR Key, UCHAR Asc,
               UCHAR Ascq, BOOLEAN InformationValid, ULONG InformationLba)
{
    ULONG n;

    if (Buffer == NULL || Length == 0) {
        return;
    }

    n = (Length < RCD_MMC_SENSE_BYTES) ? Length : RCD_MMC_SENSE_BYTES;
#ifdef RCD_SENSE_ZERO
    RCD_SENSE_ZERO(Buffer, n);
#else
    RtlZeroMemory(Buffer, n);
#endif
    if (n > 0) Buffer[0] = 0x70;
    if (n > 2) Buffer[2] = Key;
    if (n > 7) Buffer[7] = 10;
    if (n > 12) Buffer[12] = Asc;
    if (n > 13) Buffer[13] = Ascq;
    /* Set VALID only when the complete information field is present. */
    if (InformationValid && n >= 7) {
        Buffer[0] = 0xF0;
        RcdPutBe32(Buffer + 3, InformationLba);
    }
}
#endif
