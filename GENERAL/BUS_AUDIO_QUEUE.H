/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_AUDIO_QUEUE_CORE_H
#define RCD_GENERAL_RCD_BUS_AUDIO_QUEUE_CORE_H
#include "AUDIO_MESSAGE_CORE.H"

static BOOLEAN RcdAudioEnqueue(ULONG Target, ULONG Command, ULONG Start, ULONG End)
{
    KIRQL irq;
    PRCD_AUDIO_MESSAGE m;
    BOOLEAN ok;
    KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
    ok = (gRcdAudioOwner != NULL) ? TRUE : FALSE;
    if (ok) {
        m = &gRcdAudioMailbox[Target];
        RcdAudioMessageCommand(m,Command,Start,End);
    }
    KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
    return ok;
}

static BOOLEAN RcdAudioIsArea(PRCD_UNIT_STATE Unit, ULONG Start, ULONG End)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    ULONG i, tEnd, fi;
    if (Unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI &&
        Unit->DiscMap!=NULL) {
        RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)Unit->DiscMap;
        const RCD_MDX_MULTI_DISC *disc;
        if (rt->Magic!=RCD_MDX_MULTI_RUNTIME_MAGIC || Start>=End)
            return FALSE;
        disc=rt->Disc;
        if (End>disc->LeadOutLba) return FALSE;
        /* v11 was validated as contiguous, entirely audio. */
        if(rt->AudioMap.Disc)return TRUE;
        for (i=0;i<disc->TrackCount;++i) {
            const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
            if (Start>=t->DiscLba && Start<t->DiscLba+t->Image.SectorCount) {
                ULONG j;
                if (!t->Audio) return FALSE;
                for (j=i+1;j<disc->TrackCount &&
                      disc->Tracks[j].DiscLba<End;++j)
                    if (!disc->Tracks[j].Audio) return FALSE;
                return TRUE;
            }
        }
        return FALSE;
    }
    if (Unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        Unit->DiscMap == NULL || Unit->DiscMapBytes < sizeof(*hdr)) return FALSE;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS ||
        hdr->LeadOutLba < End || Start >= End ||
        Unit->DiscMapBytes < sizeof(*hdr) +
          hdr->FileCount*sizeof(RCD_DISC_FILE_DESC) +
          hdr->TrackCount*sizeof(RCD_DISC_TRACK_DESC)) return FALSE;
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files + hdr->FileCount*sizeof(*files));
    /* D20B: kernel checks logical audio-track coverage only.  The old
     * D5 check DiscStartLba == Index01 and Pregap/Postgap == 0 rejected
     * valid CUEs before PLAY could reach the D20 Audio Worker.  D20
     * user-mode translates virtual-gap LBA to physical BIN offsets.
     * Validate structural bounds without requiring a gap-free BIN. */
    for (i=0; i<hdr->FileCount; ++i) {
        if (files[i].SizeHigh != 0 ||
            (files[i].SectorSize != 2048UL &&
             files[i].SectorSize != 2144UL &&
             files[i].SectorSize != 2352UL &&
             files[i].SectorSize != 2448UL)) return FALSE;
    }
    for (i=0; i<hdr->TrackCount; ++i) {
        fi=tracks[i].FileIndex;
        if (fi >= hdr->FileCount ||
            tracks[i].Index01 > files[fi].FrameCount ||
            tracks[i].DiscStartLba >= hdr->LeadOutLba ||
            (i && tracks[i].DiscStartLba <= tracks[i-1].DiscStartLba) ||
            ((tracks[i].Flags & RCD_TRACK_FLAG_AUDIO) &&
             files[fi].SectorSize != 2352UL &&
             files[fi].SectorSize != 2448UL)) return FALSE;
    }
    for (i=0; i<hdr->TrackCount; ++i) {
        tEnd = (i+1<hdr->TrackCount) ? tracks[i+1].DiscStartLba : hdr->LeadOutLba;
        if (Start >= tracks[i].DiscStartLba && Start < tEnd) {
            ULONG j;
            if (!(tracks[i].Flags & RCD_TRACK_FLAG_AUDIO)) return FALSE;
            for (j=i+1; j<hdr->TrackCount && tracks[j].DiscStartLba < End; j++)
                if (!(tracks[j].Flags & RCD_TRACK_FLAG_AUDIO)) return FALSE;
            return TRUE;
        }
    }
    return FALSE;
}

/* Enqueue eject without ever waiting/closing files from the SCSI callback.
 * The already-existing worker frees the item after processing it. */
static BOOLEAN RcdQueueScsiEject(ULONG Target)
{
    PRCD_WORK_ITEM item;
    if (Target >= RCD_DT_UNIT_COUNT || !gRcdWorkerStarted || gRcdWorkerStop)
        return FALSE;
#if defined(RCD_SCSI_EJECT_BUS98)
    /* The asynchronous SCSI opcode acknowledges *acceptance*, not
     * completed removal. Reserve the same transaction as manual -u/-m
     * before returning GOOD so another mount cannot overtake this eject. */
    if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0)
        return FALSE;
    if (gRcdPreventRemoval[Target] != 0) {
        InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
        return FALSE;
    }
#elif defined(RCD_SCSI_EJECT_BUS95)
    /* Win95 reserves its existing per-target media flag instead of
     * introducing the Win98 global media-control lock. */
    if (!RcdBeginScsiEject95(Target))
        return FALSE;
#endif
    item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*item));
    if (!item) {
#if defined(RCD_SCSI_EJECT_BUS98)
        InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
#elif defined(RCD_SCSI_EJECT_BUS95)
        RcdEndMediaUpdate(Target);
#endif
        return FALSE;
    }
    RtlZeroMemory(item, sizeof(*item));
    item->Type = RcdWorkScsiEject;
    item->Target = Target;
    item->WaitForCompletion = FALSE;
    RcdQueueWork(item);
    return TRUE;
}

#endif /* RCD_GENERAL_RCD_BUS_AUDIO_QUEUE_CORE_H */
