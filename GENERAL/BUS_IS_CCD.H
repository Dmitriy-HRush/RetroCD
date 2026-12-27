/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_IS_CCD_CORE_H
#define RCD_GENERAL_RCD_BUS_IS_CCD_CORE_H

static BOOLEAN
RcdIsMountedCcd(PRCD_UNIT_STATE Unit)
{
    if (Unit == NULL)
        return FALSE;
    return RcdCcdFullTocMapMatches(Unit->MountedImageType,
                (const RCD_DISC_MAP_HEADER *)Unit->DiscMap,
                Unit->DiscMapBytes) ? TRUE : FALSE;
}

#endif /* RCD_GENERAL_RCD_BUS_IS_CCD_CORE_H */
