#ifndef RCD_BUS_CCD_PROFILE_H
#define RCD_BUS_CCD_PROFILE_H
/* The embedding driver supplies its existing window type, lock and
 * enabled predicate. HitLocked is called with that lock already held. */
static VOID RcdCcdProfileHitLocked(ULONG target, RCD_CCD_PROFILE_WINDOW slot,
                                    ULONG lba)
{
    ULONG index;
    ULONG bit;
    if (target >= RCD_DT_UNIT_COUNT ||
        !RCD_CCD_PROFILE_ENABLED(target) || !slot->ProfileTracked)
        return;
    ++gRcdCcdProfiles[target].Hits;
    index = lba - slot->StartLba;
    if (index < 32UL) {
        bit = 1UL << index;
        if ((slot->ProfileUsedMask & bit) == 0) {
            slot->ProfileUsedMask |= bit;
            ++gRcdCcdProfiles[target].WindowUsed;
        }
    }
}

static VOID RcdCcdProfileFallback(ULONG target)
{
    KIRQL irq;
    if (target >= RCD_DT_UNIT_COUNT)
        return;
    KeAcquireSpinLock(&RCD_CCD_PROFILE_LOCK, &irq);
    if (RCD_CCD_PROFILE_ENABLED(target))
        ++gRcdCcdProfiles[target].Fallbacks;
    KeReleaseSpinLock(&RCD_CCD_PROFILE_LOCK, irq);
}

static VOID RcdCcdProfileFileRead(ULONG target, ULONG bytes)
{
    KIRQL irq;
    if (target >= RCD_DT_UNIT_COUNT)
        return;
    KeAcquireSpinLock(&RCD_CCD_PROFILE_LOCK, &irq);
    if (RCD_CCD_PROFILE_ENABLED(target)) {
        ++gRcdCcdProfiles[target].FileReadCalls;
        gRcdCcdProfiles[target].FileReadBytes += bytes;
    }
    KeReleaseSpinLock(&RCD_CCD_PROFILE_LOCK, irq);
}

#endif
