#ifndef RCD_AUDIO_SOURCE_RUN_H
#define RCD_AUDIO_SOURCE_RUN_H
/* Shared C89 run append helper; requires CDDA_PLAYER.H. */
static int RcdAudioAddRun(RCD_CDDA_SOURCE *src,DWORD begin,DWORD length,
                          DWORD fileIndex,DWORD fileSector)
{
    RCD_CDDA_SOURCE_RUN *r;
    if (!length) return 1;
    if (src->RunCount>=RCD_CDDA_SOURCE_MAX_RUNS ||
        begin>0xFFFFFFFFUL-length) return 0;
    r=&src->Runs[src->RunCount++];
    r->DiscBegin=begin;
    r->DiscEnd=begin+length;
    r->FileIndex=fileIndex;
    r->FileBegin=fileSector;
    return 1;
}
#endif
