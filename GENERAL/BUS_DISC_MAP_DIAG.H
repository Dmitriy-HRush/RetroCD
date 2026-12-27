/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_DISC_MAP_DIAG_CORE_H
#define RCD_GENERAL_RCD_BUS_DISC_MAP_DIAG_CORE_H

static NTSTATUS
RcdGetDiscMapDiag(ULONG Target, PRCD_DISC_MAP_DIAG Diag)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    ULONG target;
    ULONG i;

    if (Diag == NULL)
        return STATUS_INVALID_PARAMETER;

    target = RcdResolveTarget(Target);
    if (target == RCD_TARGET_DEFAULT)
        return STATUS_NO_SUCH_DEVICE;

    RtlZeroMemory(Diag, sizeof(*Diag));
    Diag->Version = RCD_DISC_MAP_VERSION;
    Diag->Target = target;

    if (gRcdUnits[target].MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI &&
        gRcdUnits[target].DiscMap!=NULL) {
        RCD_MDX_MULTI_RUNTIME *rt=
            (RCD_MDX_MULTI_RUNTIME *)gRcdUnits[target].DiscMap;
        if (rt->Magic!=RCD_MDX_MULTI_RUNTIME_MAGIC)
            return STATUS_INVALID_PARAMETER;
        Diag->Valid=1;
        Diag->ImageType=RCD_IMAGE_TYPE_MDX_MULTI;
        Diag->FileCount=1;
        Diag->TrackCount=rt->Disc->TrackCount;
        Diag->LeadOutLba=rt->Disc->LeadOutLba;
        RtlCopyMemory(Diag->CuePath,rt->AnsiPath,sizeof(Diag->CuePath));
        for (i=0;i<rt->Disc->TrackCount;++i) {
            const RCD_MDX_MULTI_TRACK *t=&rt->Disc->Tracks[i];
            Diag->Tracks[i].Number=t->Number;
            Diag->Tracks[i].Mode=t->Audio ?
                RCD_TRACK_MODE_AUDIO:RCD_TRACK_MODE_MODE1_2048;
            Diag->Tracks[i].Flags=t->Audio ?
                RCD_TRACK_FLAG_AUDIO:RCD_TRACK_FLAG_DATA;
            Diag->Tracks[i].DiscStartLba=rt->AudioMap.Disc?
                t->Index01Lba:t->DiscLba;
            if(rt->AudioMap.Disc){
                ULONG start=RcdMultiLogicalStart(rt,i);
                Diag->Tracks[i].Index00=start<t->Index01Lba?start:RCD_DISC_TIME_NONE;
                Diag->Tracks[i].Index01=t->Index01Lba;
                if(t->Image.RawSectorBytes==2448U)
                    Diag->Tracks[i].Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
            }
            Diag->Tracks[i].SectorSize=t->Audio?2352:2048;
            Diag->Tracks[i].PayloadSize=t->Audio?2352:2048;
        }
        return STATUS_SUCCESS;
    }

    if (gRcdUnits[target].DiscMap == NULL ||
        gRcdUnits[target].DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return STATUS_SUCCESS;

    hdr = (PRCD_DISC_MAP_HEADER)gRcdUnits[target].DiscMap;
    if (hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS)
        return STATUS_INVALID_PARAMETER;

    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             hdr->FileCount * sizeof(*files));

    Diag->Valid = 1;
    Diag->ImageType = hdr->ImageType;
    Diag->FileCount = hdr->FileCount;
    Diag->TrackCount = hdr->TrackCount;
    Diag->TotalBytes = gRcdUnits[target].DiscMapBytes;
    Diag->LeadOutLba = hdr->LeadOutLba;
    RtlCopyMemory(Diag->CuePath, hdr->CuePath, sizeof(Diag->CuePath));
    for (i = 0; i < hdr->TrackCount; i++)
        Diag->Tracks[i] = tracks[i];

    return STATUS_SUCCESS;
}

#endif /* RCD_GENERAL_RCD_BUS_DISC_MAP_DIAG_CORE_H */
