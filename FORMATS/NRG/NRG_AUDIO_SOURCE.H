#ifndef RCD_NRG_AUDIO_SOURCE_H
#define RCD_NRG_AUDIO_SOURCE_H
/* Shared Win9x/NT builder from the existing NRG RMAP v2.
 * Called only with a parsed or validated map. Preserve exact INDEX01
 * byte addresses and the legacy silence policy for pregap/postgap.
 * No disk I/O, parser duplication, or PCM/output code here. */
static int RcdBuildNrgMapAudioSource(const RCD_DISC_MAP_HEADER *head,
                                     const RCD_DISC_FILE_DESC *files,
                                     const RCD_DISC_TRACK_DESC *tracks,
                                     const RCD_DISC_NRG_OFFSET *offsets,
                                     DWORD start,DWORD end,
                                     RCD_CDDA_SOURCE *dst)
{
    DWORD i,j,fi,trackEnd,recordedEnd,gapEnd,bytes;
    int found=0;
    if(!head || !files || !tracks || !offsets || !dst ||
       head->Version!=RCD_DISC_MAP_VERSION_NRG ||
       head->ImageType!=RCD_IMAGE_TYPE_NRG ||
       !head->FileCount || head->FileCount>RCD_CDDA_SOURCE_MAX_FILES ||
       !head->TrackCount || head->TrackCount>RCD_DISC_MAP_MAX_TRACKS ||
       start>=end || end>head->LeadOutLba)return 0;
    ZeroMemory(dst,sizeof(*dst));
    dst->Kind=RCD_CDDA_SOURCE_KIND_NRG;
    dst->LeadOutLba=head->LeadOutLba;
    for(i=0;i<head->TrackCount;++i){
        const RCD_DISC_TRACK_DESC *t=&tracks[i];
        const RCD_DISC_FILE_DESC *f;
        trackEnd=i+1<head->TrackCount?tracks[i+1].DiscStartLba:head->LeadOutLba;
        if(t->FileIndex>=head->FileCount || trackEnd<=t->DiscStartLba ||
           trackEnd>head->LeadOutLba || t->Postgap>=trackEnd-t->DiscStartLba ||
           t->Pregap>t->DiscStartLba)return 0;
        recordedEnd=trackEnd-t->Postgap;
        if(t->Mode!=RCD_TRACK_MODE_AUDIO){
            if(start<recordedEnd && end>t->DiscStartLba)return 0;
            continue;
        }
        f=&files[t->FileIndex];
        bytes=offsets[i].Index1ByteLow;
        if((t->SectorSize!=2352UL && t->SectorSize!=2448UL) ||
           t->SectorSize!=f->SectorSize || f->SizeHigh ||
           !f->SizeLow || f->SizeLow>0x7FFFFFFFUL ||
           offsets[i].Index1ByteHigh || bytes>f->SizeLow ||
           recordedEnd-t->DiscStartLba>(f->SizeLow-bytes)/t->SectorSize ||
           !f->Path[0] || strlen(f->Path)>=RCD_CDDA_SOURCE_PATH)return 0;
        if(start>=t->DiscStartLba && start<recordedEnd)found=1;
        /* Same compact per-stride file list as the previous NRG builder. */
        for(j=0;j<dst->FileCount;++j)
            if(dst->Files[j].SectorSize==t->SectorSize &&
               !strcmp(dst->Files[j].Path,f->Path) &&
               dst->Files[j].Frames==f->SizeLow)break;
        fi=j;
        if(j==dst->FileCount){
            if(dst->FileCount>=RCD_CDDA_SOURCE_MAX_FILES)return 0;
            ++dst->FileCount;
            strcpy(dst->Files[fi].Path,f->Path);
            dst->Files[fi].Frames=f->SizeLow; /* bytes, not sectors */
            dst->Files[fi].SectorSize=t->SectorSize;
        }
        if(t->Pregap &&
           !RcdAudioAddRun(dst,t->DiscStartLba-t->Pregap,t->Pregap,
                           RCD_CDDA_SOURCE_GAP,0))return 0;
        if(!RcdAudioAddRun(dst,t->DiscStartLba,recordedEnd-t->DiscStartLba,
                           fi,bytes))return 0;
        /* Leave the following audio pregap to its own run. The final
         * postgap is silence too; never read Nero's metadata as PCM. */
        gapEnd=trackEnd;
        if(i+1<head->TrackCount && tracks[i+1].Pregap){
            if(tracks[i+1].Pregap>gapEnd)return 0;
            gapEnd-=tracks[i+1].Pregap;
        }
        if(gapEnd>recordedEnd &&
           !RcdAudioAddRun(dst,recordedEnd,gapEnd-recordedEnd,
                           RCD_CDDA_SOURCE_GAP,0))return 0;
    }
    return found && dst->RunCount!=0;
}
#endif
