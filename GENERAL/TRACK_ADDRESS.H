/* Shared INDEX 01-relative track byte address. The caller selects
 * the arithmetic width and validates the track and requested range.
 * Track and Lba must be side-effect-free expressions.
 * Preserve the original Win9x unsigned LBA subtraction and wide sum. */
#ifndef RCD_GENERAL_TRACK_ADDRESS_H
#define RCD_GENERAL_TRACK_ADDRESS_H
#define RCD_TRACK_INDEX01_BYTE_OFFSET(Track,Lba,OffsetType) \
    (((OffsetType)((Track)->Index01) + \
      (OffsetType)((Lba)-(Track)->DiscStartLba)) * \
      (OffsetType)((Track)->SectorSize))
/* Absolute byte address: same expression for MDS v2 and NRG. */
#define RCD_TRACK_ABSOLUTE_BYTE_OFFSET(Base,Track,Lba,OffsetType) \
    ((OffsetType)(Base)+(OffsetType)((Lba)-(Track)->DiscStartLba)* \
     (OffsetType)((Track)->SectorSize))
#endif
