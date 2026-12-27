/* NT05b.3: byte-only CD-ROM reply builders; no CDB/SRB policy.
 * Requires SCSI_BYTES.H. All buffers are caller-owned.
 * Inquiry arguments must be fixed-width string literals (8/16/4 bytes).
 * TOC buffer is at least 20 bytes, with caller-selected descriptors. */
#ifndef RCD_GENERAL_SCSI_REPLIES_H
#define RCD_GENERAL_SCSI_REPLIES_H

#define RCD_CD_INQUIRY_BYTES(vendor, product, revision) \
    "\x05\x80\x02\x02\x1F\x00\x00\x00" vendor product revision

/* Minimal GET CONFIGURATION reply inherited from Win9x: CD-ROM
 * profile, no feature descriptors, independent of media presence. */
static ULONG
RcdBuildCdConfiguration(PUCHAR Buffer)
{
    RcdPutBe32(Buffer, 4);
    RcdPutBe16(Buffer + 4, 0);
    RcdPutBe16(Buffer + 6, 0x0008);
    return 8;
}

static VOID
RcdBuildCapacity10(PUCHAR Buffer, ULONG Sectors, ULONG BlockBytes)
{
    /* Caller checks media and nonzero sector count. */
    RcdPutBe32(Buffer, Sectors - 1);
    RcdPutBe32(Buffer + 4, BlockBytes);
}

static VOID
RcdBuildTocDescriptor(PUCHAR Buffer, UCHAR Control, UCHAR Track, ULONG Lba, BOOLEAN Msf)
{
    Buffer[0] = 0;
    Buffer[1] = Control;
    Buffer[2] = Track;
    Buffer[3] = 0;
    if (Msf)
        RcdLbaToMsf(Lba, Buffer + 4);
    else
        RcdPutBe32(Buffer + 4, Lba);
}

static VOID
RcdBuildDataTocDescriptor(PUCHAR Buffer,UCHAR Track,ULONG Lba,BOOLEAN Msf)
{
    RcdBuildTocDescriptor(Buffer,0x14,Track,Lba,Msf);
}

static ULONG
RcdBuildSingleTrackToc(PUCHAR Buffer, ULONG LeadOut, BOOLEAN Msf,
                       BOOLEAN IncludeTrack, BOOLEAN IncludeLeadOut)
{
    ULONG size = 4;
    Buffer[2] = 1;
    Buffer[3] = 1;
    if (IncludeTrack) {
        RcdBuildDataTocDescriptor(Buffer + size, 1, 0, Msf);
        size += 8;
    }
    if (IncludeLeadOut) {
        RcdBuildDataTocDescriptor(Buffer + size, 0xAA, LeadOut, Msf);
        size += 8;
    }
    RcdPutBe16(Buffer, (USHORT)(size - 2));
    return size;
}

#endif
