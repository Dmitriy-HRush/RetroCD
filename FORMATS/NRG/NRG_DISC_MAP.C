/* RetroCD 0.78 - NRG user-mode map construction.
 * Included by RETROCD.C, after RCDDISC.H and the existing CUE helpers.
 */
#include "NRG_PARSER.C"

static int RcdBuildNrgDiscMap(const char *path, DWORD target,
                             BYTE **packetOut, DWORD *bytesOut)
{
    RCD_NRG_DISC *disc;
    BYTE *packet;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_FILE_DESC *files;
    RCD_DISC_TRACK_DESC *tracks;
    RCD_DISC_NRG_OFFSET *offsets;
    DWORD strides[3];
    DWORD fileCount,bytes,i,j,fi;
    int rc;

    *packetOut=NULL;
    *bytesOut=0;
    disc=(RCD_NRG_DISC *)malloc(sizeof(*disc));
    if (!disc) {
        puts("NRG: not enough memory for track metadata.");
        return 0;
    }
    rc=RcdNrgParseFile(path,disc);
    if (rc!=RCD_NRG_OK) {
        if(rc==RCD_NRG_IO_ERROR && !RcdCheckImagePath(path)){} 
        else printf("NRG: %s (code %d): %s\n",RcdNrgError(rc),rc,path);
        free(disc);
        return 0;
    }
    ZeroMemory(strides,sizeof(strides));
    fileCount=0;
    for (i=0;i<disc->TrackCount;i++) {
        DWORD stride=(DWORD)disc->Tracks[i].SectorBytes;
        for (j=0;j<fileCount;j++)
            if (strides[j]==stride) break;
        if (j==fileCount) {
            if (fileCount>=3) {
                free(disc);
                return 0;
            }
            strides[fileCount++]=stride;
        }
    }
    bytes=sizeof(RCD_DISC_MAP_HEADER)+
          fileCount*sizeof(RCD_DISC_FILE_DESC)+
          (DWORD)disc->TrackCount*sizeof(RCD_DISC_TRACK_DESC)+
          (DWORD)disc->TrackCount*sizeof(RCD_DISC_NRG_OFFSET);
    packet=(BYTE *)malloc(bytes);
    if (!packet) {
        free(disc);
        return 0;
    }
    ZeroMemory(packet,bytes);
    hdr=(RCD_DISC_MAP_HEADER *)packet;
    files=(RCD_DISC_FILE_DESC *)(packet+sizeof(*hdr));
    tracks=(RCD_DISC_TRACK_DESC *)((BYTE *)files+
           fileCount*sizeof(*files));
    offsets=(RCD_DISC_NRG_OFFSET *)((BYTE *)tracks+
            disc->TrackCount*sizeof(*tracks));
    hdr->Signature=RCD_DISC_MAP_SIGNATURE;
    hdr->Version=RCD_DISC_MAP_VERSION_NRG;
    hdr->TotalBytes=bytes;
    hdr->Target=target;
    hdr->ImageType=RCD_IMAGE_TYPE_NRG;
    hdr->FileCount=fileCount;
    hdr->TrackCount=disc->TrackCount;
    hdr->LeadOutLba=disc->LeadOutLba;
    strncpy(hdr->CuePath,path,sizeof(hdr->CuePath)-1);
    for (i=0;i<fileCount;i++) {
        strncpy(files[i].Path,path,sizeof(files[i].Path)-1);
        strcpy(files[i].Type,"BINARY");
        files[i].SizeLow=disc->PayloadBytes;
        files[i].SectorSize=strides[i];
        files[i].FrameCount=disc->PayloadBytes/strides[i];
    }
    for (i=0;i<disc->TrackCount;i++) {
        const RCD_NRG_TRACK *src=&disc->Tracks[i];
        RCD_DISC_TRACK_DESC *dst=&tracks[i];
        fi=0;
        while (fi<fileCount && strides[fi]!=src->SectorBytes) ++fi;
        if (fi==fileCount) {
            free(packet);free(disc);return 0;
        }
        dst->Number=src->Number;
        dst->FileIndex=fi;
        dst->Mode=src->Mode;
        dst->Flags=(src->Mode==RCD_NRG_TRACK_AUDIO) ?
                   RCD_TRACK_FLAG_AUDIO : RCD_TRACK_FLAG_DATA;
        if (src->Mode==RCD_NRG_TRACK_MODE2_2352)
            dst->Flags|=RCD_TRACK_FLAG_VAR_PAYLOAD;
        if (src->SectorBytes==2448)
            dst->Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
        dst->Index00=(src->HaveIndex0 && src->Index0Lba>=0) ?
                     (DWORD)src->Index0Lba : RCD_DISC_TIME_NONE;
        dst->Index01=0; /* Absolute physical position comes from the extension. */
        dst->Pregap=(src->HaveIndex0 && src->Index0Lba>=0) ?
                    (DWORD)(src->Index1Lba-(DWORD)src->Index0Lba) : 0;
        /* Logical trailing sectors beyond DAOX's recorded payload must
         * never be read using this track's physical byte stride. */
        dst->Postgap=((i+1UL<disc->TrackCount) ?
                       disc->Tracks[i+1].Index1Lba : disc->LeadOutLba) -
                      src->EndLba;
        dst->DiscStartLba=src->Index1Lba;
        dst->SectorSize=src->SectorBytes;
        dst->PayloadOffset=src->PayloadOffset;
        dst->PayloadSize=src->PayloadSize;
        offsets[i].Index1ByteLow=src->Index1Byte;
        offsets[i].Index1ByteHigh=0;
    }
    *packetOut=packet;
    *bytesOut=bytes;
    free(disc);
    return 1;
}
