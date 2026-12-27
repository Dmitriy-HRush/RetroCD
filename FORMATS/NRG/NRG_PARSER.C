/* RetroCD 0.78 - independent C89 NRG metadata parser.
 * Designed for legacy 32-bit Windows and testable on a modern host.
 * Reads bounded metadata only; sector contents remain on disk.
 */
#include "NRG_PARSER.H"
#include <stdio.h>
#include <string.h>

#include "NRG_FOOTER.H"
#define RCD_NRG_MAX_CHUNKS 4096UL
#define RCD_NRG_MAX_CHUNK_BUF 8192U

static unsigned long NrgBe16(const unsigned char *p)
{
    return ((unsigned long)p[0]<<8) | (unsigned long)p[1];
}
static unsigned long NrgBe32(const unsigned char *p)
{
    return ((unsigned long)p[0]<<24) | ((unsigned long)p[1]<<16) |
           ((unsigned long)p[2]<<8) | (unsigned long)p[3];
}
static long NrgBeSigned32(const unsigned char *p)
{
    unsigned long n=NrgBe32(p);
    if (n>=0x80000000UL)
        return -(long)(0xFFFFFFFFUL-n)-1L;
    return (long)n;
}
static int NrgBe64Limited(const unsigned char *p, unsigned long *out)
{
    if (p[0] || p[1] || p[2] || p[3]) return 0;
    *out=NrgBe32(p+4);
    return *out<=0x7FFFFFFFUL;
}
static int NrgRead(FILE *fp, unsigned long pos, unsigned char *p,
                   unsigned long n, unsigned long imageBytes)
{
    if (pos>imageBytes || n>imageBytes-pos ||
        pos>0x7FFFFFFFUL || n>0x7FFFFFFFUL-pos)
        return 0;
    if (fseek(fp,(long)pos,SEEK_SET)!=0)
        return 0;
    return fread(p,1,(size_t)n,fp)==(size_t)n;
}
static unsigned long NrgBcd(unsigned char n)
{
    if ((n&15U)>9U || (n>>4)>9U) return 0;
    return (unsigned long)(n>>4)*10UL+(unsigned long)(n&15U);
}
static long NrgCueLba(const unsigned char *p, int cuex, int *valid)
{
    unsigned long m,s,f;
    if (cuex) return NrgBeSigned32(p);
    m=NrgBcd(p[1]);s=NrgBcd(p[2]);f=NrgBcd(p[3]);
    if (p[0] || s>=60UL || f>=75UL) {
        *valid=0;
        return 0;
    }
    return (long)((m*60UL+s)*75UL+f)-150L;
}
static int NrgMode(unsigned long n, unsigned long stride,
                   RCD_NRG_TRACK *t)
{
    t->PayloadSize=2048;
    t->PayloadOffset=0;
    switch (n) {
    case 0x0000: /* Cooked Mode 1. */
    case 0x0300: /* Cooked Mode 2 Form 1 data. */
        if (stride!=2048) return 0;
        t->Mode=RCD_NRG_TRACK_MODE1_2048;
        break;
    case 0x0500: /* Raw Mode 1. */
    case 0x0F00: /* Raw Mode 1 with PW96. */
        if (stride!=(n==0x0500 ? 2352UL : 2448UL)) return 0;
        t->Mode=RCD_NRG_TRACK_MODE1_2352;
        t->PayloadOffset=16;
        break;
    case 0x0600: /* Raw Mode 2 XA. */
    case 0x1100: /* Raw Mode 2 XA with PW96. */
        if (stride!=(n==0x0600 ? 2352UL : 2448UL)) return 0;
        t->Mode=RCD_NRG_TRACK_MODE2_2352;
        t->PayloadOffset=24;
        t->PayloadSize=0; /* XA Form 1/2 is sector-dependent. */
        break;
    case 0x0700: /* Raw CDDA PCM. */
    case 0x1000: /* CDDA with PW96. */
        if (stride!=(n==0x0700 ? 2352UL : 2448UL)) return 0;
        t->Mode=RCD_NRG_TRACK_AUDIO;
        t->PayloadSize=2352;
        break;
    default:
        return 0;
    }
    t->SectorBytes=stride;
    return 1;
}

static int NrgParseCues(const unsigned char *data, unsigned long length,
                        int cuex, RCD_NRG_DISC *disc)
{
    unsigned long i,n,track,index;
    unsigned char flags[RCD_NRG_MAX_TRACKS];
    int valid;
    long lba;
    if (!length || (length&7UL) ||
        length>(RCD_NRG_MAX_TRACKS*2UL+4UL)*8UL)
        return 0;
    memset(flags,0,sizeof(flags));
    n=length/8UL;
    valid=1;
    disc->LeadOutLba=0;
    for (i=0;i<n;i++) {
        const unsigned char *p=data+i*8UL;
        if (p[3]!=0 || (p[0]&15U)!=1U) return 0;
        lba=NrgCueLba(p+4,cuex,&valid);
        if (!valid) return 0;
        if (p[1]==0xAA) {
            if (p[2]!=1 || lba<=0 || disc->LeadOutLba) return 0;
            disc->LeadOutLba=(unsigned long)lba;
            continue;
        }
        if (p[1]==0) continue; /* Lead-in marker. */
        track=NrgBcd(p[1]);
        index=NrgBcd(p[2]);
        if (!track || track>RCD_NRG_MAX_TRACKS || index>1UL)
            return 0;
        if ((flags[track-1]&(index?2U:1U))!=0) return 0;
        flags[track-1]|=(unsigned char)(index?2U:1U);
        disc->Tracks[track-1].Number=track;
        disc->Tracks[track-1].Control=(unsigned long)p[0]>>4;
        if (index) {
            if (lba<0) return 0;
            disc->Tracks[track-1].Index1Lba=(unsigned long)lba;
        } else {
            disc->Tracks[track-1].Index0Lba=lba;
            disc->Tracks[track-1].HaveIndex0=1;
        }
        if (track>disc->TrackCount) disc->TrackCount=track;
    }
    if (!disc->LeadOutLba || !disc->TrackCount) return 0;
    for (i=0;i<disc->TrackCount;i++) {
        if (!(flags[i]&2U) || disc->Tracks[i].Number!=i+1UL)
            return 0;
    }
    return 1;
}

static int NrgParseDao(const unsigned char *data, unsigned long bytes,
                       int daox, RCD_NRG_DISC *disc)
{
    unsigned long i,n,stride,mode,offset0,offset1,end;
    unsigned long size=daox?42UL:30UL;
    if (bytes<22UL || (bytes-22UL)%size ||
        bytes>22UL+RCD_NRG_MAX_TRACKS*size ||
        NrgBe32(data)!=bytes)
        return 0;
    n=(bytes-22UL)/size;
    /* DAOX/DAOI last-track byte is a binary track number in Nero images
     * with 10+ tracks (e.g. 0x19 means track 25).  Older producers may
     * write BCD instead, so accept either encoding when the record count
     * and the independently parsed CUE track count both agree. */
    if (!n || n>RCD_NRG_MAX_TRACKS || data[20]!=1 ||
        ((unsigned long)data[21]!=n && NrgBcd(data[21])!=n) ||
        disc->TrackCount!=n)
        return 0;
    for (i=0;i<n;i++) {
        const unsigned char *p=data+22UL+i*size;
        RCD_NRG_TRACK *t=&disc->Tracks[i];
        stride=NrgBe16(p+12);
        mode=NrgBe16(p+14);
        if (!NrgMode(mode,stride,t)) return 0;
        if (daox) {
            if (!NrgBe64Limited(p+18,&offset0) ||
                !NrgBe64Limited(p+26,&offset1) ||
                !NrgBe64Limited(p+34,&end))
                return 0;
        } else {
            offset0=NrgBe32(p+18);
            offset1=NrgBe32(p+22);
            end=NrgBe32(p+26);
        }
        if (offset1<offset0 || end<=offset1 ||
            end>disc->PayloadBytes || (offset1-offset0)%stride ||
            (end-offset1)%stride)
            return 0;
        t->Index0Byte=offset0;
        t->Index1Byte=offset1;
        t->EndByte=end;
    }
    return 1;
}

int RcdNrgParseFile(const char *path, RCD_NRG_DISC *out)
{
    FILE *fp;
    long fileSize;
    unsigned long footerBytes,dirOffset,footerOffset,position,chunks;
    unsigned long length,i;
    unsigned char footer[12],head[8],payload[RCD_NRG_MAX_CHUNK_BUF];
    int cueFound,daoFound,ended,rc,footerResult;
    unsigned long format;
    if (!path || !out) return RCD_NRG_BAD_FORMAT;
    memset(out,0,sizeof(*out));
    fp=fopen(path,"rb");
    if (!fp) return RCD_NRG_IO_ERROR;
    rc=RCD_NRG_BAD_FORMAT;
    if (fseek(fp,0,SEEK_END)!=0) {rc=RCD_NRG_IO_ERROR;goto Finish;}
    fileSize=ftell(fp);
    if (fileSize<12L || fileSize>0x7FFFFFFFL) {
        rc=RCD_NRG_UNSUPPORTED;goto Finish;
    }
    out->ImageBytes=(unsigned long)fileSize;
    if (!NrgRead(fp,out->ImageBytes-12UL,footer,12UL,out->ImageBytes)) {
        rc=RCD_NRG_IO_ERROR;goto Finish;
    }
    footerResult=RcdNrgFooter(footer,out->ImageBytes,&format,&dirOffset,&footerBytes);
    if(footerResult<0){rc=RCD_NRG_UNSUPPORTED;goto Finish;}
    if(!footerResult)goto Finish;
    footerOffset=out->ImageBytes-footerBytes;
    out->PayloadBytes=dirOffset;
    out->Format=(unsigned long)format;
    cueFound=0;daoFound=0;ended=0;chunks=0;
    position=dirOffset;
    while (position+8UL<=footerOffset && chunks<RCD_NRG_MAX_CHUNKS) {
        if (!NrgRead(fp,position,head,8UL,out->ImageBytes)) {
            rc=RCD_NRG_IO_ERROR;goto Finish;
        }
        length=NrgBe32(head+4);
        if (length>footerOffset-position-8UL) goto Finish;
        if (memcmp(head,"END!",4)==0) {
            if (length) goto Finish;
            ended=1;
            position+=8UL;
            break;
        }
        if (memcmp(head,format==2?"CUEX":"CUES",4)==0 ||
            memcmp(head,format==2?"DAOX":"DAOI",4)==0) {
            if (length>RCD_NRG_MAX_CHUNK_BUF ||
                !NrgRead(fp,position+8UL,payload,length,out->ImageBytes))
                goto Finish;
            if (head[0]=='C' && head[1]=='U') {
                if (cueFound ||
                    !NrgParseCues(payload,length,format==2,out))
                    goto Finish;
                cueFound=1;
            } else {
                /* DAO can precede CUE in some images; parse it after CUE. */
                if (daoFound) goto Finish;
                daoFound=1;
            }
        }
        position+=8UL+length;
        ++chunks;
    }
    if (!cueFound || !daoFound || !ended || position!=footerOffset)
        goto Finish;
    /* A second pass lets us accept DAO and CUE blocks in either order. */
    position=dirOffset;
    while (position+8UL<=footerOffset) {
        if (!NrgRead(fp,position,head,8UL,out->ImageBytes)) {
            rc=RCD_NRG_IO_ERROR;goto Finish;
        }
        length=NrgBe32(head+4);
        if (memcmp(head,format==2?"DAOX":"DAOI",4)==0) {
            if (length>RCD_NRG_MAX_CHUNK_BUF ||
                !NrgRead(fp,position+8UL,payload,length,out->ImageBytes) ||
                !NrgParseDao(payload,length,format==2,out))
                goto Finish;
            break;
        }
        if (memcmp(head,"END!",4)==0) goto Finish;
        position+=8UL+length;
    }
    if (out->Tracks[0].Index1Lba!=0 || out->Tracks[0].Mode==RCD_NRG_TRACK_AUDIO)
        goto Finish; /* This CD mounter requires a data track first. */
    for (i=0;i<out->TrackCount;i++) {
        RCD_NRG_TRACK *t=&out->Tracks[i];
        unsigned long expectedEnd,frames;
        if (i && t->Index1Lba<=out->Tracks[i-1].Index1Lba)
            goto Finish;
        if (t->HaveIndex0) {
            if ((long)t->Index1Lba<t->Index0Lba) goto Finish;
            frames=(unsigned long)((long)t->Index1Lba-t->Index0Lba);
            /* CUEX can describe an unstored pregap. DAOX supplies only
             * the physically recorded INDEX 00 bytes (if any). */
            if ((t->Index1Byte-t->Index0Byte)/t->SectorBytes>frames)
                goto Finish;
        } else if (t->Index1Byte!=t->Index0Byte)
            goto Finish;
        expectedEnd=(i+1UL<out->TrackCount) ?
                      (out->Tracks[i+1].HaveIndex0 ?
                        (unsigned long)out->Tracks[i+1].Index0Lba :
                        out->Tracks[i+1].Index1Lba) :
                      out->LeadOutLba;
        if (expectedEnd<t->Index1Lba)
            goto Finish;
        frames=(t->EndByte-t->Index1Byte)/t->SectorBytes;
        if (frames>expectedEnd-t->Index1Lba)
            goto Finish;
        /* EndLba is the end of recorded track payload, not the virtual
         * next-track boundary. Never read an inter-track gap as PCM. */
        t->EndLba=t->Index1Lba+frames;
        if (i+1UL<out->TrackCount) {
            const RCD_NRG_TRACK *next=&out->Tracks[i+1];
            unsigned long gapBytes;
            unsigned long gapFrames=expectedEnd-t->EndLba;
            if (next->Index0Byte<t->EndByte)
                goto Finish;
            gapBytes=next->Index0Byte-t->EndByte;
            /* Nero can store zero-filled postgaps in mixed 2048/2352
             * strides. Bound their size by the corresponding logical
             * gap; also allow virtual (unrecorded) gap frames. */
            if ((gapBytes+2447UL)/2448UL>gapFrames)
                goto Finish;
        }
    }
    if (out->Tracks[out->TrackCount-1].EndByte!=out->PayloadBytes)
        goto Finish;
    rc=RCD_NRG_OK;
Finish:
    fclose(fp);
    if (rc!=RCD_NRG_OK) memset(out,0,sizeof(*out));
    return rc;
}

const char *RcdNrgError(int code)
{
    switch (code) {
    case RCD_NRG_OK: return "OK";
    case RCD_NRG_BAD_FORMAT: return "invalid or unsupported NRG layout";
    case RCD_NRG_UNSUPPORTED: return "NRG offset exceeds Win9x 2-GiB limit";
    case RCD_NRG_IO_ERROR: return "cannot read NRG image";
    }
    return "unknown NRG error";
}

/* DEV33: format discovery only. Nero/DT NRG variants have different
 * metadata chunks; a generic BAD_FORMAT code loses the information we
 * need to extend the parser safely. Only bounded headers are read. */
int RcdNrgMeta(const char *path)
{
    FILE *fp;
    long fileSize;
    unsigned char footer[12],head[8],prefix[64];
    unsigned long dirOffset,footerOffset,position,length,available,i,j;
    unsigned long count;
    int parseResult;
    RCD_NRG_DISC disc;

    if (!path) return 1;
    fp=fopen(path,"rb");
    if (!fp) {
        puts("NRGMETA: cannot open NRG file.");
        return 1;
    }
    if (fseek(fp,0,SEEK_END)!=0 || (fileSize=ftell(fp))<12L ||
        fileSize>0x7FFFFFFFL) {
        puts("NRGMETA: image too large or unreadable.");
        fclose(fp);
        return 1;
    }
    if (!NrgRead(fp,(unsigned long)fileSize-12UL,footer,12UL,
                 (unsigned long)fileSize)) {
        fclose(fp);
        return 1;
    }
    printf("NRGMETA: file-bytes=%lu; last12=",(unsigned long)fileSize);
    for (i=0;i<12;i++) printf("%02X",(unsigned)footer[i]);
    putchar('\n');
    if (memcmp(footer,"NER5",4)==0) {
        footerOffset=(unsigned long)fileSize-12UL;
        if (!NrgBe64Limited(footer+4,&dirOffset)) {
            puts("NRGMETA: NER5 metadata offset exceeds 2-GiB limit.");
            fclose(fp);
            return 1;
        }
        puts("NRGMETA: footer format NER5 (64-bit).");
    } else if (memcmp(footer+4,"NERO",4)==0) {
        footerOffset=(unsigned long)fileSize-8UL;
        dirOffset=NrgBe32(footer+8);
        puts("NRGMETA: footer format NERO (32-bit).");
    } else {
        puts("NRGMETA: unknown footer signature.");
        fclose(fp);
        return 1;
    }
    printf("NRGMETA: directory=0x%08lX length=%lu\n",
           dirOffset,dirOffset<footerOffset ?
           footerOffset-dirOffset : 0UL);
    if (dirOffset>=footerOffset ||
        footerOffset-dirOffset>RCD_NRG_MAX_DIRECTORY) {
        puts("NRGMETA: invalid directory bounds.");
        fclose(fp);
        return 1;
    }
    position=dirOffset;
    for (count=0;count<256UL && position+8UL<=footerOffset;count++) {
        if (!NrgRead(fp,position,head,8UL,(unsigned long)fileSize))
            break;
        length=NrgBe32(head+4);
        printf("NRGMETA: #%lu at=%08lX tag=%c%c%c%c len=%lu",
              count,position,(head[0]>=32 && head[0]<=126)?head[0]:'.',
              (head[1]>=32 && head[1]<=126)?head[1]:'.',
              (head[2]>=32 && head[2]<=126)?head[2]:'.',
              (head[3]>=32 && head[3]<=126)?head[3]:'.',length);
        if (length>footerOffset-position-8UL) {
            puts(" BOUNDS_ERROR");
            break;
        }
        available=length<sizeof(prefix) ? length : sizeof(prefix);
        if ((memcmp(head,"CUEX",4)==0 ||
             memcmp(head,"CUES",4)==0 ||
             memcmp(head,"DAOX",4)==0 ||
             memcmp(head,"DAOI",4)==0) && available!=0 &&
            NrgRead(fp,position+8UL,prefix,available,
                    (unsigned long)fileSize)) {
            printf(" head=");
            for (j=0;j<available;j++)
                printf("%02X",(unsigned)prefix[j]);
        }
        putchar('\n');
        position+=8UL+length;
        if (memcmp(head,"END!",4)==0) break;
    }
    fclose(fp);
    parseResult=RcdNrgParseFile(path,&disc);
    printf("NRGMETA: parser-code=%d (%s), tracks=%lu\n",
           parseResult,RcdNrgError(parseResult),
           parseResult==RCD_NRG_OK?disc.TrackCount:0UL);
    return 0;
}
