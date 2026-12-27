#ifndef RCD_DPM_PROFILE_VALID_H
#define RCD_DPM_PROFILE_VALID_H
/* Shared pure mount-time validator; usable in user-mode and kernel. */
static BOOLEAN
RcdDpmProfileValid(PRCD_DPM_PROFILE dpm, ULONG bytes, ULONG leadOutLba)
{
    ULONG *samples, i, previous, slope;
    if (dpm == NULL || sizeof(ULONG) != 4 ||
        dpm->Reserved != 0 || dpm->Resolution == 0 ||
        dpm->Resolution > RCD_MDS_DPM_MAX_RESOLUTION ||
        dpm->EntryCount < 2 || dpm->EntryCount > RCD_MDS_DPM_MAX_ENTRIES ||
        dpm->StartLba >= leadOutLba ||
        bytes != sizeof(*dpm) + dpm->EntryCount * sizeof(ULONG))
        return FALSE;
    samples = (ULONG *)((PUCHAR)dpm + sizeof(*dpm));
    previous = 0;
    for (i = 0; i < dpm->EntryCount; ++i) {
        if (samples[i] <= previous)
            return FALSE;
        previous = samples[i];
    }
    slope = samples[dpm->EntryCount - 1] -
            samples[dpm->EntryCount - 2];
    if (previous > 0xFFFFFFFFUL - slope)
        return FALSE;
    return TRUE;
}

#endif
