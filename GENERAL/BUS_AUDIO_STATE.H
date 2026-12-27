/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_AUDIO_STATE_CORE_H
#define RCD_GENERAL_RCD_BUS_AUDIO_STATE_CORE_H
#include "AUDIO_MESSAGE_CORE.H"

static VOID RcdAudioResetTarget(ULONG Target)
{
    KIRQL irq;
    PRCD_AUDIO_MESSAGE m;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
    m = &gRcdAudioMailbox[Target];
    RcdAudioMessageReset(m);
    KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
}

/* D9 MMC Audio Control page 0Eh: persist per-target port controls.
 * The 100 ms user-mode poll observes VolumeSequence independently of
 * transport Sequence so changing a slider never restarts playback. */
static VOID RcdAudioSetPorts(ULONG Target, const UCHAR *Page)
{
    KIRQL irq;
    PRCD_AUDIO_MESSAGE m;
    KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
    m = &gRcdAudioMailbox[Target];
    RcdAudioMessagePorts(m,Page);
    KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
}

static VOID RcdAudioSnapshot(ULONG Target, PRCD_AUDIO_MESSAGE Out)
{
    KIRQL irq;
    KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
    *Out = gRcdAudioMailbox[Target];
    KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
    Out->Version = RCD_AUDIO_BRIDGE_VERSION;
    Out->Target = Target;
    Out->MediaPresent = gRcdUnits[Target].MediaPresent ? 1UL : 0UL;
}

#endif /* RCD_GENERAL_RCD_BUS_AUDIO_STATE_CORE_H */
