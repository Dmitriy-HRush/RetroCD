#ifndef RCD_MDS_V2_CDDA_CORE_H
#define RCD_MDS_V2_CDDA_CORE_H

/* Build a CD-DA source for an MDS v2 multi-track map. Each track has an
 * absolute MDF byte offset in the DiscMap v6 suffix, so a file with mixed
 * 2144/2448 strides must not be interpreted as sequential CUE files.
 * The Audio Worker reuses its existing byte-addressed player read path. */
static int RcdBuildMdsV2AudioSource(const RCD_DISC_MAP_HEADER *head,
                                    const RCD_DISC_FILE_DESC *files,
                                    const RCD_DISC_TRACK_DESC *tracks,
                                    const RCD_DISC_NRG_OFFSET *offsets,
                                    DWORD start,DWORD end,
                                    RCD_CDDA_SOURCE *out)
{
    DWORD i,trackEnd,prevEnd=0;
    int startIsAudio=0;
    if (!head || !files || !tracks || !offsets || !out ||
        head->Version!=RCD_DISC_MAP_VERSION_MDS_V2_MULTI ||
        head->ImageType!=RCD_IMAGE_TYPE_CUE_BIN ||
        !head->TrackCount || head->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
        !head->FileCount || head->FileCount>RCD_CDDA_SOURCE_MAX_FILES ||
        start>=end || end>head->LeadOutLba) return 0;

    memset(out,0,sizeof(*out));
    out->Kind=RCD_CDDA_SOURCE_KIND_MDS_V2;
    out->FileCount=head->FileCount;
    out->LeadOutLba=head->LeadOutLba;
    for (i=0;i<head->FileCount;i++) {
        if (files[i].SizeHigh || files[i].SizeLow>0x7FFFFFFFUL ||
            strlen(files[i].Path)>=RCD_CDDA_SOURCE_PATH ||
            (files[i].SectorSize!=2048UL &&
             files[i].SectorSize!=2144UL &&
             files[i].SectorSize!=2352UL &&
             files[i].SectorSize!=2448UL)) return 0;
        strcpy(out->Files[i].Path,files[i].Path);
        out->Files[i].Frames=files[i].SizeLow; /* bytes for this source kind */
        out->Files[i].SectorSize=files[i].SectorSize;
    }
    for (i=0;i<head->TrackCount;i++) {
        const RCD_DISC_TRACK_DESC *t=&tracks[i];
        DWORD count,bytesOffset,fi;
        fi=t->FileIndex;
        trackEnd=(i+1<head->TrackCount) ?
                 tracks[i+1].DiscStartLba : head->LeadOutLba;
        if (fi>=head->FileCount || t->DiscStartLba!=prevEnd ||
            trackEnd<=t->DiscStartLba ||
            trackEnd>head->LeadOutLba ||
            t->SectorSize!=files[fi].SectorSize ||
            offsets[i].Index1ByteHigh) return 0;
        prevEnd=trackEnd;
        count=trackEnd-t->DiscStartLba;
        bytesOffset=offsets[i].Index1ByteLow;
        if (bytesOffset>files[fi].SizeLow ||
            count>(files[fi].SizeLow-bytesOffset)/t->SectorSize)
            return 0;
        if (t->Mode==RCD_TRACK_MODE_AUDIO) {
            if (t->SectorSize!=2352UL && t->SectorSize!=2448UL)
                return 0;
            if (!RcdAudioAddRun(out,t->DiscStartLba,count,fi,bytesOffset))
                return 0;
            if (start>=t->DiscStartLba && start<trackEnd)
                startIsAudio=1;
        } else if (t->Mode==RCD_TRACK_MODE_MODE1_2048 ||
                   t->Mode==RCD_TRACK_MODE_MODE1_2352 ||
                   t->Mode==RCD_TRACK_MODE_MODE2_2352) {
            if (start<trackEnd && end>t->DiscStartLba) return 0;
        } else return 0;
    }
    return startIsAudio && out->RunCount!=0;
}
#endif
