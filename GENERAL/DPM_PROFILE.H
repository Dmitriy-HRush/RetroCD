#ifndef RCD_GENERIC_DPM_PROFILE_H
#define RCD_GENERIC_DPM_PROFILE_H

/* Mount-time validation and runtime interpolation for MDS and MDX alike.
 * Included after GENERAL/RCDDISC.H; no OS API, allocation or floating point.
 * Profile bytes include 16-byte RCD_DPM_PROFILE header plus samples. */
#include "DPM_PROFILE_VALID.H"

/* Interpolate the measured cumulative angle in 1/256 revolutions.
 * One additional interval may be extrapolated past the final sample. */
static BOOLEAN
RcdDpmProfileAngle256(PRCD_DPM_PROFILE dpm, ULONG address,
                      PULONG angle256, PULONG slope256)
{
    ULONG rel, idx, pos, low, high, *samples;
    if (dpm == NULL || address < dpm->StartLba)
        return FALSE;
    rel = address - dpm->StartLba;
    if (((ULONGLONG)rel) >=
        ((ULONGLONG)dpm->EntryCount + 1UL) * dpm->Resolution)
        return FALSE;
    idx = rel / dpm->Resolution;
    pos = rel % dpm->Resolution;
    samples = (ULONG *)((PUCHAR)dpm + sizeof(*dpm));
    if (idx == 0) {
        low = 0;
        high = samples[0];
    } else if (idx < dpm->EntryCount) {
        low = samples[idx - 1];
        high = samples[idx];
    } else {
        low = samples[idx - 1];
        high = low + (samples[idx - 1] - samples[idx - 2]);
    }
    *slope256 = high - low;
    *angle256 = low + (ULONG)
        ((((ULONGLONG)(high - low)) * pos) / dpm->Resolution);
    return TRUE;
}

/* Allocate only on successful protected-media MOUNT, not on READ.
 * Kept separate from DiscMap/MDX runtime ownership. */
static PRCD_DPM_PROFILE
RcdDpmProfileCopy(const UCHAR *wire, ULONG bytes, ULONG leadOutLba)
{
    PRCD_DPM_PROFILE copy;
    if (bytes < sizeof(RCD_DPM_PROFILE) ||
        !RcdDpmProfileValid((PRCD_DPM_PROFILE)wire, bytes, leadOutLba))
        return NULL;
    copy = (PRCD_DPM_PROFILE)ExAllocatePool(NonPagedPool, bytes);
    if (copy != NULL)
        RtlCopyMemory(copy, wire, bytes);
    return copy;
}
#endif
