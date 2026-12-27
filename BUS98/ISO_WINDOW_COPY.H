/* RetroCD 0.84 Win98: batch copies from an already published ISO window.
 * Called only by the deferred, file-gated cooked ISO reader. The window lock
 * protects its nonpaged storage against eviction and media invalidation.
 * No backing-file I/O, allocation or SRB/IOS access is performed here.
 * Bounded to 16 KiB per spinlock acquisition for slow Win9x machines.
 */
#ifndef RETROCD_ISO_WINDOW_COPY_H
#define RETROCD_ISO_WINDOW_COPY_H

#define RCD_98_ISO_COPY_MAX_BLOCKS 8UL

static ULONG
RcdWindowCopyCachedIso98(ULONG Target, ULONG Lba, ULONG Blocks,
                         PUCHAR Dest)
{
    PRCD_98_READ_WINDOW slot;
    KIRQL oldIrql;
    ULONG i;
    ULONG within;
    ULONG copied;

    if (Target >= RCD_DT_UNIT_COUNT || Blocks == 0 || Dest == NULL)
        return 0;

    copied = 0;
    KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
        slot = &gRcd98Windows[i];
        if (!slot->Ready || slot->Filling || slot->Data == NULL ||
            slot->Target != Target || Lba < slot->StartLba)
            continue;
        within = Lba - slot->StartLba;
        if (within >= slot->Blocks)
            continue;
        copied = slot->Blocks - within;
        if (copied > Blocks)
            copied = Blocks;
        if (copied > RCD_98_ISO_COPY_MAX_BLOCKS)
            copied = RCD_98_ISO_COPY_MAX_BLOCKS;
        RtlCopyMemory(Dest, slot->Data + within * RCD_SECTOR_SIZE,
                      copied * RCD_SECTOR_SIZE);
        slot->LastUse = ++gRcd98WindowClock;
        break;
    }
    KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
    return copied;
}

#endif
