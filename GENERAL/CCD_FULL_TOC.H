#ifndef RCDCCD_TOC_CORE_H
#define RCDCCD_TOC_CORE_H
/* Compatibility wrapper for existing CCD callers and native tests. */
#include "FULL_TOC.H"
#define RcdCcdFullTocEncode RcdFullTocEncode

/* The shared disc-map streamer records CCD as CUE_BIN in the unit.
 * The original format is preserved separately in the map header.
 * Keep this guard in the same native-tested core as Full TOC encoding. */
static int
RcdCcdFullTocMapMatches(unsigned long MountedImageType,
                        const RCD_DISC_MAP_HEADER *Map,
                        unsigned long MapBytes)
{
    return MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
           Map != 0 && MapBytes >= sizeof(*Map) &&
           Map->Signature == RCD_DISC_MAP_SIGNATURE &&
           Map->Version == RCD_DISC_MAP_VERSION_CCD &&
           Map->ImageType == RCD_IMAGE_TYPE_CCD;
}

#endif
