/* NT08g.2: shared command bounds, using the existing x86 DDK scalars.
 * No I/O, allocation, state or transport status. Explicit zero allocation
 * means zero bytes; fixed-size commands pass their fixed response size. */
#ifndef RCD_GENERAL_SCSI_BOUNDS_H
#define RCD_GENERAL_SCSI_BOUNDS_H

static __inline ULONG
RcdScsiReplyLength(ULONG Size, ULONG HostLength, ULONG Allocation)
{
    ULONG n = Size < HostLength ? Size : HostLength;
    return n < Allocation ? n : Allocation;
}

/* Subtraction avoids wraparound even for READ(12) with a 32-bit count.
 * Zero-block READ(10/12) is handled by the caller before this predicate.
 * READ CD MSF still requires an in-range start for an empty interval. */
static __inline int
RcdScsiRangeFits(ULONG Lba, ULONG Blocks, ULONG Extent)
{
    return Lba < Extent && Blocks <= Extent - Lba;
}

static __inline int
RcdScsiInquiryValid(const UCHAR *Cdb, ULONG Length)
{
    return Length >= 6 && !(Cdb[1] & 3) && Cdb[2] == 0;
}

/* Only the existing whole-disc capacity query is supported. */
static __inline int
RcdScsiCapacity10Valid(const UCHAR *Cdb, ULONG Length)
{
    return Length >= 10 &&
           !(Cdb[2] | Cdb[3] | Cdb[4] | Cdb[5] | (Cdb[8] & 1));
}

/* Both backends expose the existing minimal CD-ROM profile response.
 * RT/starting-feature selection remains unchanged (no feature list). */
static __inline int
RcdScsiConfigurationValid(ULONG Length)
{
    return Length >= 10;
}
#endif
