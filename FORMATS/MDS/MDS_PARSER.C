/* RetroCD 0.80 dev32: Alcohol 120% MDS v1 and MDS v2.1 pilot / MDF.
 * Included by RETROCD.C after the established CUE map helpers.
 * Only metadata is parsed here. MDF data is streamed by the unchanged
 * Windows 95/98 ring-0 backing-file readers, on demand.
 *
 * The offsets below describe the MDS v1 structures. MDS v2 is routed
 * through the authenticated MDX metadata decoder and a bounded parser.
 */

#define RCD_MDS_HEADER_BYTES       88UL
#define RCD_MDS_SESSION_BYTES      24UL
#define RCD_MDS_TRACK_BYTES        80UL
#define RCD_MDS_FOOTER_BYTES       16UL
#define RCD_MDS_MAX_SESSION_BLOCKS 102UL
#include "V2_DESCRIPTOR_LAYOUT.H"

typedef struct _RCD_MDS_TRACK_INFO {
    DWORD Number;
    DWORD Mode;
    DWORD SectorSize;
    DWORD PayloadOffset;
    DWORD PayloadSize;
    DWORD Flags;
    DWORD FileFrame;
    DWORD DiscStart;
    DWORD Length;
} RCD_MDS_TRACK_INFO;

#include "V1_EXTRA_BLOCKS.H"

/* Read only the NUL-terminated filename; never load the MDS metadata
 * file into RAM. ANSI and Windows UTF-16LE names are supported. */
static int RcdMdsFileName(FILE *fp, DWORD pos, int wide,
                          char *name, DWORD nameSize)
{
    BYTE pair[2];
    WCHAR nameWide[RCD_MAX_PATH];
    DWORD i;
    DWORD c;

    if (!nameSize || !pos)
        return 0;

    if (!wide) {
        for (i=0; i<nameSize-1; ++i) {
            if (!RcdMdsReadAt(fp, pos+i, pair, 1))
                return 0;
            name[i] = (char)pair[0];
            if (!name[i])
                return i != 0;
        }
        return 0;
    }

    for (i=0; i<RCD_MAX_PATH-1; ++i) {
        if (i > (0xFFFFFFFFUL-pos)/2UL ||
            !RcdMdsReadAt(fp, pos+i*2UL, pair, 2))
            return 0;
        c = RcdMdsU16(pair);
        nameWide[i] = (WCHAR)c;
        if (!c) {
            return i != 0 &&
                   WideCharToMultiByte(CP_ACP, 0, nameWide, -1,
                                       name, nameSize, NULL, NULL) != 0;
        }
    }
    return 0;
}

static int RcdMdsResolveBacking(const char *mdsPath,
                                 const char *declared,
                                 char *mdfPath)
{
    char imageName[RCD_MAX_PATH];
    char *ext;
    DWORD n;

    if (declared[0]=='*' && declared[1]=='.') {
        /* Alcohol's common "*.mdf" reference means same basename. */
        if (strchr(declared+2, '\\') || strchr(declared+2, '/') ||
            !declared[2]) return 0;
        strncpy(imageName, mdsPath, sizeof(imageName)-1);
        imageName[sizeof(imageName)-1] = 0;
        ext = strrchr(imageName, '.');
        if (!ext || strlen(imageName) - strlen(ext) +
                    strlen(declared+1) >= sizeof(imageName)) return 0;
        strcpy(ext, declared+1);
        n = GetFullPathNameA(imageName, RCD_MAX_PATH, mdfPath, NULL);
        return n && n < RCD_MAX_PATH;
    }

    return RcdCueResolveFile(mdsPath, declared, mdfPath, RCD_MAX_PATH);
}

static int RcdMdsMode(DWORD code, DWORD sector,
                      RCD_MDS_TRACK_INFO *dst)
{
    DWORD mainSector = (sector == RCD_TRACK_STRIDE_SUB96) ? 2352UL : sector;
    switch (code & 7UL) {
    case 1: /* Audio */
        if (mainSector!=2352UL) return 0;
        dst->Mode=RCD_TRACK_MODE_AUDIO;
        dst->Flags=RCD_TRACK_FLAG_AUDIO;
        dst->PayloadOffset=0;
        dst->PayloadSize=2352;
        return 1;
    case 2: /* Mode 1 */
        if (mainSector==2048UL) {
            dst->Mode=RCD_TRACK_MODE_MODE1_2048;
            dst->PayloadOffset=0;
        } else if (mainSector==2352UL) {
            dst->Mode=RCD_TRACK_MODE_MODE1_2352;
            dst->PayloadOffset=16;
        } else return 0;
        dst->Flags=RCD_TRACK_FLAG_DATA;
        dst->PayloadSize=2048;
        return 1;
    case 0: /* Mode 2 */
    case 3: /* Mode 2 */
    case 4: /* Mode 2 form 1 */
    case 5: /* Mode 2 form 2 (may not contain a CDFS volume) */
    case 7: /* Mode 2 */
        if (mainSector==2048UL && (code&7UL)==4UL) {
            dst->Mode=RCD_TRACK_MODE_MODE1_2048;
            dst->Flags=RCD_TRACK_FLAG_DATA;
            dst->PayloadOffset=0;
            dst->PayloadSize=2048;
            return 1;
        }
        if (mainSector!=2352UL) return 0;
        dst->Mode=RCD_TRACK_MODE_MODE2_2352;
        dst->Flags=RCD_TRACK_FLAG_DATA | RCD_TRACK_FLAG_VAR_PAYLOAD;
        dst->PayloadOffset=24;
        dst->PayloadSize=0;
        return 1;
    }
    return 0;
}

static int RcdMdsV2ReadAt(void *opaque, RCD_MDX_U32 pos,
                          RCD_MDX_U8 *dst, RCD_MDX_U32 bytes)
{
    return RcdMdsReadAt((FILE *)opaque,(DWORD)pos,(BYTE *)dst,(DWORD)bytes);
}

static int RcdMdsV2Name(const BYTE *desc, DWORD descBytes, DWORD offset,
                        char *name)
{
    WCHAR wide[RCD_MAX_PATH];
    DWORD i, ch;
    if (offset>=descBytes) return 0;
    for (i=0;i<RCD_MAX_PATH-1;i++) {
        if (offset>descBytes || descBytes-offset<2UL) return 0;
        ch=RcdMdsU16(desc+offset);
        wide[i]=(WCHAR)ch;
        offset+=2;
        if (!ch)
            return i!=0 && WideCharToMultiByte(CP_ACP,0,wide,-1,
                                                name,RCD_MAX_PATH,NULL,NULL)!=0;
    }
    return 0;
}

/* General bounded MDS v2 descriptor: one MDF may hold mixed cooked data
 * and CD-DA frames with distinct strides. Metadata, including the
 * backing filename, comes from decoded per-track footer pointers.
 * The legacy 2144-byte single-track ABI is retained for earlier images. */
static int RcdBuildMdsV2DiscMap(const char *mdsPath, DWORD target,
                                BYTE **packetOut, DWORD *bytesOut)
{
    FILE *fp;
    BYTE desc[16384];
    RCD_MDS_V2_LAYOUT layout;
    BYTE *packet;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_FILE_DESC *files;
    RCD_DISC_TRACK_DESC *tracks;
    RCD_DISC_NRG_OFFSET *offsets;
    RCD_CUE_FILE backing;
    char declared[RCD_MAX_PATH], compared[RCD_MAX_PATH];
    char resolved[RCD_MAX_PATH];
    DWORD imageBytes, descBytes, bytes, strides[3];
    DWORD fileCount, i, j, fi, legacy;
    DWORD physicalEnd, baseBytes, dpmBytes;
    RCD_MDX_DPM_VIEW dpm;
    int rc, dpmStatus;

    *packetOut=NULL;
    *bytesOut=0;
    fp=fopen(mdsPath,"rb");
    if (!fp) return 0;
    if (fseek(fp,0,SEEK_END)!=0 || ftell(fp)<0) {
        fclose(fp);
        return 0;
    }
    imageBytes=(DWORD)ftell(fp);
    rc=RcdMdsV2DecodeDescriptor(RcdMdsV2ReadAt,fp,imageBytes,
                                desc,sizeof(desc),&descBytes);
    fclose(fp);
    if (rc!=RCD_MDX_OK) {
        printf("MDS v2 descriptor decode failed (code %d).\n",rc);
        return 0;
    }

    if (!RcdMdsV2LayoutParse(desc,descBytes,&layout) ||
        layout.LeadOutLba<=16UL) goto Unsupported;
    dpmStatus=RcdMdxDpmExtract(desc,descBytes,layout.LeadOutLba,&dpm);
    if (dpmStatus<0) {
        puts("MDS v2: invalid DPM block; mount rejected.");
        return 0;
    }
    dpmBytes=dpmStatus ? RcdMdxDpmBytes(&dpm) : 0;
    if (!RcdMdsV2Name(desc,descBytes,layout.Tracks[0].NameOffset,
                      declared)) goto Unsupported;
    ZeroMemory(strides,sizeof(strides));
    fileCount=0;
    physicalEnd=0;
    for (i=0;i<layout.TrackCount;i++) {
        const RCD_MDS_V2_TRACK *t=&layout.Tracks[i];
        if (!RcdMdsV2Name(desc,descBytes,t->NameOffset,compared) ||
            strcmp(compared,declared)!=0) goto Unsupported;
        /* Version 6 already stores per-track absolute MDF byte offsets;
         * a MODE1/2144 data track can precede 2448-byte audio tracks.
         * Unlike legacy v5, it must not be limited to a single track. */
        if (t->ModeCode==0x02 && t->SectorBytes==2448UL)
            goto Unsupported;
        if (t->DataOffset+t->SectorCount*t->SectorBytes>physicalEnd)
            physicalEnd=t->DataOffset+t->SectorCount*t->SectorBytes;
        for (j=0;j<fileCount;j++)
            if (strides[j]==t->SectorBytes) break;
        if (j==fileCount) {
            if (fileCount>=3UL) goto Unsupported;
            strides[fileCount++]=t->SectorBytes;
        }
    }
    legacy=(layout.TrackCount==1UL &&
            layout.Tracks[0].SectorBytes==2144UL);
    if (!RcdMdsResolveBacking(mdsPath,declared,resolved)) goto Unsupported;
    ZeroMemory(&backing,sizeof(backing));
    strncpy(backing.FullPath,resolved,sizeof(backing.FullPath)-1);
    if (!RcdCueReadFileInfo(&backing)) {
        RcdPrintImageOpenFailure(resolved);
        return 0;
    }
    if (backing.SizeHigh!=0 || backing.SizeLow<physicalEnd ||
        (legacy && backing.SizeLow!=physicalEnd)) {
        printf("MDS v2 MDF size mismatch: at least %lu bytes required.\n",
               (unsigned long)physicalEnd);
        return 0;
    }

    baseBytes=sizeof(RCD_DISC_MAP_HEADER)+
              fileCount*sizeof(RCD_DISC_FILE_DESC)+
              layout.TrackCount*sizeof(RCD_DISC_TRACK_DESC)+
              (legacy?0:layout.TrackCount*sizeof(RCD_DISC_NRG_OFFSET));
    bytes=baseBytes+dpmBytes;
    packet=(BYTE *)malloc(bytes);
    if (!packet) return 0;
    ZeroMemory(packet,bytes);
    hdr=(RCD_DISC_MAP_HEADER *)packet;
    files=(RCD_DISC_FILE_DESC *)(packet+sizeof(*hdr));
    tracks=(RCD_DISC_TRACK_DESC *)((BYTE *)files+fileCount*sizeof(*files));
    offsets=(RCD_DISC_NRG_OFFSET *)((BYTE *)tracks+
                              layout.TrackCount*sizeof(*tracks));
    hdr->Signature=RCD_DISC_MAP_SIGNATURE;
    hdr->Version=legacy ?
            (dpmBytes ? RCD_DISC_MAP_VERSION_MDS_V2_DPM :
                        RCD_DISC_MAP_VERSION_MDS_V2) :
            (dpmBytes ? RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM :
                        RCD_DISC_MAP_VERSION_MDS_V2_MULTI);
    hdr->TotalBytes=bytes;
    hdr->Target=target;
    hdr->ImageType=RCD_IMAGE_TYPE_CUE_BIN;
    hdr->FileCount=fileCount;
    hdr->TrackCount=layout.TrackCount;
    hdr->LeadOutLba=layout.LeadOutLba;
    strncpy(hdr->CuePath,mdsPath,sizeof(hdr->CuePath)-1);
    for (i=0;i<fileCount;i++) {
        strncpy(files[i].Path,resolved,sizeof(files[i].Path)-1);
        strcpy(files[i].Type,"BINARY");
        files[i].SizeLow=backing.SizeLow;
        files[i].SizeHigh=backing.SizeHigh;
        files[i].SectorSize=strides[i];
        files[i].FrameCount=backing.SizeLow/strides[i];
    }
    for (i=0;i<layout.TrackCount;i++) {
        const RCD_MDS_V2_TRACK *src=&layout.Tracks[i];
        RCD_DISC_TRACK_DESC *dst=&tracks[i];
        fi=0;
        while (fi<fileCount && strides[fi]!=src->SectorBytes) fi++;
        if (fi==fileCount) {
            free(packet);
            goto Unsupported;
        }
        dst->Number=src->Number;
        dst->FileIndex=fi;
        dst->Mode=src->ModeCode==0xE9 ? RCD_TRACK_MODE_AUDIO :
                 (src->SectorBytes==2352UL ?
                     RCD_TRACK_MODE_MODE1_2352 : RCD_TRACK_MODE_MODE1_2048);
        dst->Flags=src->ModeCode==0xE9 ? RCD_TRACK_FLAG_AUDIO :
                                           RCD_TRACK_FLAG_DATA;
        if (src->SectorBytes==2144UL || src->SectorBytes==2448UL)
            dst->Flags|=RCD_TRACK_FLAG_SUBCHANNEL;
        dst->Index00=src->Index01Lba!=src->StoredLba ?
                     src->StoredLba : RCD_DISC_TIME_NONE;
        dst->Index01=0; /* Absolute file position is carried in v6 suffix. */
        dst->Pregap=src->Index01Lba-src->StoredLba;
        dst->DiscStartLba=src->StoredLba;
        dst->SectorSize=src->SectorBytes;
        dst->PayloadOffset=dst->Mode==RCD_TRACK_MODE_MODE1_2352 ? 16UL : 0UL;
        dst->PayloadSize=dst->Mode==RCD_TRACK_MODE_AUDIO ? 2352UL : 2048UL;
        if (!legacy) {
            offsets[i].Index1ByteLow=src->DataOffset;
            offsets[i].Index1ByteHigh=0;
        }
    }
    if (dpmBytes)
        RcdMdxDpmWrite(packet+baseBytes,&dpm);
    *packetOut=packet;
    *bytesOut=bytes;
    return 1;
Unsupported:
    puts("MDS v2: unsupported track, compression, or filename layout.");
    return 0;
}

/* Common uncompressed CD image layout: one session, one MDF, one physical
 * stride (2048, 2352 or 2448 with trailing 96-byte PW subchannel).
 * LBA discontinuities are represented as virtual
 * PREGAP sectors using the existing CUE map/AudioWorker ABI. */
static int RcdBuildMdsDiscMap(const char *mdsPath, DWORD target,
                              BYTE **packetOut, DWORD *bytesOut)
{
    FILE *fp;
    BYTE header[RCD_MDS_HEADER_BYTES];
    BYTE session[RCD_MDS_SESSION_BYTES];
    BYTE block[RCD_MDS_TRACK_BYTES];
    BYTE extra[8];
    BYTE footer[RCD_MDS_FOOTER_BYTES];
    RCD_MDS_TRACK_INFO tracksInfo[RCD_CUE_MAX_TRACKS];
    RCD_CUE_FILE backing;
    char declared[RCD_MAX_PATH];
    char resolved[RCD_MAX_PATH];
    DWORD sessionCount, sessionOffset, trackOffset, allBlocks;
    DWORD trackCount, i, n, length, totalFrames, baseSector;
    DWORD prevEnd, prevLogicalEnd, gap, cumulativeGap;
    DWORD sectorSize, rawOffset, rawOffsetHigh, extraOffset;
    DWORD footerOffset, footerCount, filenameOffset;
    DWORD bytes, baseBytes, start, index;
    DWORD errorCount, errorOffset;
    DWORD errorPrev, errorLba;
    DWORD dpmCount, dpmOffset, dpmStart, dpmResolution, dpmPrev, dpmValue;
    PRCD_DISC_MDS_DPM dpmExtra;
    BYTE *dpmRaw;
    BYTE *packet;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_FILE_DESC *files;
    RCD_DISC_TRACK_DESC *tracks;
    PRCD_DISC_MDS_ERRORS errorExtra;
    BYTE *errorRaw;

    *packetOut=NULL;
    *bytesOut=0;
    fp=fopen(mdsPath,"rb");
    if (!fp) {
        RcdPrintImageOpenFailure(mdsPath);
        return 0;
    }
    if (!RcdMdsReadAt(fp,0,header,sizeof(header)) ||
        memcmp(header,"MEDIA DESCRIPTOR",16)!=0) {
        printf("Invalid MDS descriptor signature: %s\n",mdsPath);
        goto Invalid;
    }
    if (header[16]==2) {
        fclose(fp);
        return RcdBuildMdsV2DiscMap(mdsPath,target,packetOut,bytesOut);
    }
    if (header[16]!=1) {
        printf("MDS format version %u.%u is not supported yet (only MDS v1).\n",
               (unsigned)header[16],(unsigned)header[17]);
        goto Invalid;
    }
    sessionCount=RcdMdsU16(header+20);
    sessionOffset=RcdMdsU32(header+80);
    if (sessionCount!=1 || !sessionOffset ||
        !RcdMdsReadAt(fp,sessionOffset,session,sizeof(session))) {
        printf("MDS: only a valid single-session CD is supported in this build.\n");
        goto Invalid;
    }
    if (RcdMdsU16(header+18)>2UL) {
        printf("MDS: DVD metadata is not supported yet.\n");
        goto Invalid;
    }
    allBlocks=session[10];
    trackOffset=RcdMdsU32(session+20);
    if (!allBlocks || allBlocks>RCD_MDS_MAX_SESSION_BLOCKS || !trackOffset) {
        printf("MDS: invalid session track table.\n");
        goto Invalid;
    }

    ZeroMemory(&backing,sizeof(backing));
    ZeroMemory(tracksInfo,sizeof(tracksInfo));
    resolved[0]=0;
    trackCount=0;
    baseSector=0;
    prevEnd=0;
    prevLogicalEnd=0;
    cumulativeGap=0;

    for (i=0; i<allBlocks; ++i) {
        RCD_MDS_TRACK_INFO *dst;
        if (i>(0xFFFFFFFFUL-trackOffset)/RCD_MDS_TRACK_BYTES ||
            !RcdMdsReadAt(fp,trackOffset+i*RCD_MDS_TRACK_BYTES,
                          block,sizeof(block))) {
            printf("MDS: corrupt track table.\n");
            goto Invalid;
        }
        n=block[4];
        if (n<1 || n>99) continue; /* A0, A1, A2 lead-in / lead-out. */
        if (trackCount>=RCD_CUE_MAX_TRACKS || n!=trackCount+1) {
            printf("MDS: unsupported non-sequential track numbers.\n");
            goto Invalid;
        }
        dst=&tracksInfo[trackCount];
        sectorSize=RcdMdsU16(block+16);
        if ((block[1]!=0 && !(block[1]==8 && sectorSize==2448UL)) ||
            (sectorSize==2448UL && block[1]!=8) ||
            !RcdMdsMode(block[0],sectorSize,dst)) {
            printf("MDS track %lu: unsupported sector/subchannel layout (%lu bytes, sub=0x%02X).\n",
                   (unsigned long)n,(unsigned long)sectorSize,(unsigned)block[1]);
            goto Invalid;
        }
        if (!baseSector) baseSector=sectorSize;
        if (sectorSize!=baseSector) {
            printf("MDS: mixed physical sector strides in one MDF are not supported.\n");
            goto Invalid;
        }
        extraOffset=RcdMdsU32(block+12);
        if (!extraOffset || !RcdMdsReadAt(fp,extraOffset,extra,sizeof(extra))) {
            printf("MDS track %lu: missing length metadata.\n",(unsigned long)n);
            goto Invalid;
        }
        length=RcdMdsU32(extra+4);
        rawOffset=RcdMdsU32(block+40);
        rawOffsetHigh=RcdMdsU32(block+44);
        if (!length || rawOffsetHigh || rawOffset%sectorSize) {
            printf("MDS track %lu: invalid/large data offset or length.\n",(unsigned long)n);
            goto Invalid;
        }
        index=rawOffset/sectorSize;
        if (index!=prevEnd || index>0xFFFFFFFFUL-length) {
            printf("MDS: noncontiguous MDF track data is not supported.\n");
            goto Invalid;
        }
        start=RcdMdsU32(block+36);
        if (start<index || start-index<cumulativeGap ||
            start>0xFFFFFFFFUL-length) {
            printf("MDS track %lu: unsupported disc LBA arrangement.\n",(unsigned long)n);
            goto Invalid;
        }
        gap=start-index-cumulativeGap;
        if (trackCount && start<prevLogicalEnd) {
            printf("MDS: overlapping logical tracks.\n");
            goto Invalid;
        }
        if (cumulativeGap>0xFFFFFFFFUL-gap) goto Invalid;
        cumulativeGap+=gap;

        footerCount=RcdMdsU32(block+48);
        footerOffset=RcdMdsU32(block+52);
        if (footerCount!=1 || !footerOffset ||
            !RcdMdsReadAt(fp,footerOffset,footer,sizeof(footer))) {
            printf("MDS: split MDF files are not supported yet.\n");
            goto Invalid;
        }
        filenameOffset=RcdMdsU32(footer);
        if (!RcdMdsFileName(fp,filenameOffset,
                            RcdMdsU32(footer+4)!=0,
                            declared,sizeof(declared)) ||
            !RcdMdsResolveBacking(mdsPath,declared,backing.FullPath)) {
            printf("MDS track %lu: invalid MDF filename.\n",(unsigned long)n);
            goto Invalid;
        }
        if (!trackCount) {
            strcpy(resolved,backing.FullPath);
            if (!RcdCueReadFileInfo(&backing)) {
                RcdPrintImageOpenFailure(resolved);
                goto Invalid;
            }
        } else if (_stricmp(resolved,backing.FullPath)!=0) {
            printf("MDS: multiple backing MDF files are not supported yet.\n");
            goto Invalid;
        }

        dst->Number=n;
        dst->SectorSize=sectorSize;
        if (sectorSize==2448UL)
            dst->Flags |= RCD_TRACK_FLAG_SUBCHANNEL;
        dst->FileFrame=index;
        dst->DiscStart=start;
        dst->Length=length;
        prevEnd=index+length;
        prevLogicalEnd=start+length;
        ++trackCount;
    }
    errorCount=RcdMdsErrorRecords(fp,header,&errorOffset);
    dpmCount=RcdMdsDpmRecords(fp,header,&dpmOffset,
                              &dpmStart,&dpmResolution);
    /* The current disc-map ABI has only one MDS extension suffix.
     * If Alcohol provides both, prefer DPM: SecuROM's physical-position
     * verification requires it, while the error map remains optional.
     * Error-only discs retain the existing MDS_ERR path. */
    if (dpmCount)
        errorCount=0;
    fclose(fp);
    fp=NULL;

    if (!trackCount || backing.SizeHigh!=0 || !baseSector ||
        (backing.SizeLow/baseSector)<prevEnd) {
        printf("MDS: MDF is empty, too large, or shorter than the track table.\n");
        return 0;
    }
    totalFrames=prevEnd;
    if (totalFrames>0xFFFFFFFFUL-cumulativeGap ||
        totalFrames+cumulativeGap!=prevLogicalEnd) {
        printf("MDS: invalid lead-out metadata.\n");
        return 0;
    }
    baseBytes=sizeof(RCD_DISC_MAP_HEADER)+sizeof(RCD_DISC_FILE_DESC)+
          trackCount*sizeof(RCD_DISC_TRACK_DESC);
    bytes=baseBytes;
    if (errorCount)
        bytes+=sizeof(RCD_DISC_MDS_ERRORS)+errorCount*sizeof(DWORD);
    if (dpmCount)
        bytes+=sizeof(RCD_DISC_MDS_DPM)+dpmCount*sizeof(DWORD);
    packet=(BYTE *)malloc(bytes);
    if (!packet) {
        printf("MDS: not enough memory for track table.\n");
        return 0;
    }
    ZeroMemory(packet,bytes);
    hdr=(RCD_DISC_MAP_HEADER *)packet;
    files=(RCD_DISC_FILE_DESC *)(packet+sizeof(*hdr));
    tracks=(RCD_DISC_TRACK_DESC *)((BYTE *)files+sizeof(*files));
    hdr->Signature=RCD_DISC_MAP_SIGNATURE;
    hdr->Version=RCD_DISC_MAP_VERSION;
    hdr->TotalBytes=bytes;
    hdr->Target=target;
    hdr->ImageType=RCD_IMAGE_TYPE_CUE_BIN;
    hdr->FileCount=1;
    hdr->TrackCount=trackCount;
    hdr->LeadOutLba=prevLogicalEnd;
    strncpy(hdr->CuePath,mdsPath,sizeof(hdr->CuePath)-1);
    strncpy(files->Path,resolved,sizeof(files->Path)-1);
    strcpy(files->Type,"BINARY");
    files->SizeLow=backing.SizeLow;
    files->SizeHigh=backing.SizeHigh;
    files->SectorSize=baseSector;
    files->FrameCount=totalFrames;
    files->DiscBaseLba=0;
    cumulativeGap=0;
    for (i=0; i<trackCount; ++i) {
        RCD_MDS_TRACK_INFO *src=&tracksInfo[i];
        RCD_DISC_TRACK_DESC *dst=&tracks[i];
        gap=src->DiscStart-src->FileFrame-cumulativeGap;
        cumulativeGap+=gap;
        dst->Number=src->Number;
        dst->FileIndex=0;
        dst->Mode=src->Mode;
        dst->Flags=src->Flags;
        dst->Index00=RCD_DISC_TIME_NONE;
        dst->Index01=src->FileFrame;
        dst->Pregap=gap;
        dst->DiscStartLba=src->DiscStart;
        dst->SectorSize=src->SectorSize;
        dst->PayloadOffset=src->PayloadOffset;
        dst->PayloadSize=src->PayloadSize;
    }
    if (errorCount) {
        /* The metadata is optional. Corrupt/unknown maps must never prevent
         * an otherwise valid disc from being mounted. */
        errorExtra=(PRCD_DISC_MDS_ERRORS)(packet+baseBytes);
        errorRaw=(BYTE *)errorExtra+sizeof(*errorExtra);
        fp=fopen(mdsPath,"rb");
        if (fp && RcdMdsReadAt(fp,errorOffset,errorRaw,errorCount*4UL)) {
            errorPrev=0;
            for (i=0;i<errorCount;++i) {
                errorLba=RcdMdsU32(errorRaw+i*4UL);
                if (errorLba>=hdr->LeadOutLba ||
                    (i && errorLba<=errorPrev)) break;
                ((DWORD *)errorRaw)[i]=errorLba;
                errorPrev=errorLba;
            }
            if (i==errorCount) {
                errorExtra->ErrorCount=errorCount;
                hdr->Version=RCD_DISC_MAP_VERSION_MDS_ERR;
            }
        }
        if (fp) fclose(fp);
        fp=NULL;
        if (hdr->Version!=RCD_DISC_MAP_VERSION_MDS_ERR) {
            /* The extra allocation stays private, only baseBytes cross
             * the IOCTL boundary; free(packet) still releases it all. */
            bytes=baseBytes;
            hdr->TotalBytes=baseBytes;
        }
    }
    if (dpmCount) {
        dpmExtra=(PRCD_DISC_MDS_DPM)(packet+baseBytes);
        dpmRaw=(BYTE *)dpmExtra+sizeof(*dpmExtra);
        fp=fopen(mdsPath,"rb");
        /* DPM samples may legitimately stop before the CD lead-out.
         * Do not reject measurements usable by a protected read merely
         * because the remaining trailing sectors lack measurements. */
        if (fp && dpmStart<hdr->LeadOutLba &&
            RcdMdsReadAt(fp,dpmOffset,dpmRaw,dpmCount*4UL)) {
            dpmPrev=0;
            for (i=0;i<dpmCount;++i) {
                dpmValue=RcdMdsU32(dpmRaw+i*4UL);
                if (dpmValue<=dpmPrev) break;
                ((DWORD *)dpmRaw)[i]=dpmValue;
                dpmPrev=dpmValue;
            }
            if (i==dpmCount &&
                dpmPrev<=0xFFFFFFFFUL-(dpmPrev-((DWORD *)dpmRaw)[dpmCount-2])) {
                dpmExtra->StartLba=dpmStart;
                dpmExtra->Resolution=dpmResolution;
                dpmExtra->EntryCount=dpmCount;
                dpmExtra->Reserved=0;
                hdr->Version=RCD_DISC_MAP_VERSION_MDS_DPM;
            }
        }
        if (fp) fclose(fp);
        fp=NULL;
        if (hdr->Version!=RCD_DISC_MAP_VERSION_MDS_DPM) {
            /* Unrecognised/damaged DPM is optional. Keep normal MDS path. */
            bytes=baseBytes;
            hdr->TotalBytes=baseBytes;
        }
    }
    *packetOut=packet;
    *bytesOut=bytes;
    return 1;

Invalid:
    if (fp) fclose(fp);
    return 0;
}
