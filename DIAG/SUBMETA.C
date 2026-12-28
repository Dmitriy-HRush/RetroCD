/* Offline PW96 diagnostic only, C89 / Win95-compatible CRT.
 * Existing MDS/CCD maps and MDX parser/index/reader are reused.
 * Never mount, alter a source file, or assume a Q packing. */
#include "../FORMATS/MDX/INFLATE.H"
#include "../SECTOR/SUB96.H"

static int RcdMdxMultiParseAudioDiagnostic(const RCD_MDX_U8 *desc,
                     RCD_MDX_U32 descBytes,RCD_MDX_U32 imageBytes,
                     RCD_MDX_U32 footerOffset,RCD_MDX_MULTI_DISC *disc);

/* Optional observer, used only by the recursive diagnostic. */
typedef struct RCD_SUBMETA_OBSERVER {
    unsigned Family;
    ULONG Candidates;
    void (*Result)(unsigned family,ULONG stride,int compressed,int layout,
                   ULONG read,ULONG errors,ULONG matches);
} RCD_SUBMETA_OBSERVER;
static RCD_SUBMETA_OBSERVER *gRcdSubMetaObserver;
static void RcdSubMetaCandidate(void)
{
    if(gRcdSubMetaObserver)++gRcdSubMetaObserver->Candidates;
}

typedef struct RCD_SUBMETA_SCORE {
    ULONG Crc, Position, TrackBinary, TrackBcd, IndexBcd, IndexBinary;
} RCD_SUBMETA_SCORE;
typedef struct RCD_SUBMETA_STATS {
    ULONG Tried, Read, Failed, Zero, Both;
    RCD_SUBMETA_SCORE S[2];
    int Shown[2];
} RCD_SUBMETA_STATS;
typedef struct RCD_SUBMETA_SOURCE {
    FILE *File;
    ULONG Base, Stride, First, Limit, Index01, Track, Size;
    RCD_MDX_IMAGE *Mdx; /* private copy with SUB-only payload */
    int Compressed;
} RCD_SUBMETA_SOURCE;

static void RcdSubMetaQ(const UCHAR *raw,int interleaved,UCHAR *q)
{
    if(!interleaved){memcpy(q,raw+12,12);return;}
    RcdSub96GetChannel(raw,1,q);
}
static int RcdSubMetaCrc(const UCHAR *q)
{
    return RcdSubQCrcValid(q);
}
static void RcdSubMetaHex(const UCHAR *p,unsigned n)
{
    unsigned i;
    for(i=0;i<n;++i)printf("%02X%s",(unsigned)p[i],i+1==n?"\n":" ");
}
static int RcdSubMetaScore(RCD_SUBMETA_STATS *st,const UCHAR *raw,
                           ULONG lba,ULONG track,int layout)
{
    UCHAR q[12];
    int m,s,f,n;
    RCD_SUBMETA_SCORE *v=&st->S[layout];
    RcdSubMetaQ(raw,layout,q);
    if(!RcdSubMetaCrc(q))return 0;
    ++v->Crc;
    if((q[0]&15)!=1)return 0;
    m=RcdSubBcd(q[7]);s=RcdSubBcd(q[8]);f=RcdSubBcd(q[9]);
    if(m<0 || s<0 || f<0 || s>=60 || f>=75 ||
       ((ULONG)m*60UL+(ULONG)s)*75UL+(ULONG)f!=lba+150UL)return 0;
    ++v->Position;
    if((ULONG)q[1]==track)++v->TrackBinary;
    n=RcdSubBcd(q[1]);if(n>=0 && (ULONG)n==track)++v->TrackBcd;
    if(RcdSubBcd(q[2])>=0)++v->IndexBcd;
    if(q[2]<=99)++v->IndexBinary;
    if(!st->Shown[layout]){
        printf("First %s matching Q at LBA %lu: ",
               layout?"INTERLEAVED":"DEINTERLEAVED",lba);
        RcdSubMetaHex(q,12);st->Shown[layout]=1;
    }
    return 1;
}
static void RcdSubMetaOne(RCD_SUBMETA_SOURCE *src,ULONG lba,RCD_SUBMETA_STATS *st)
{
    UCHAR raw[96];
    ULONG off,i;
    int a,b,ok;
    ++st->Tried;
    if(src->Mdx){
        ok=RcdMdxReadSector(src->Mdx,(RCD_MDX_U32)(lba-src->First),
                            raw,src->File,RcdMdxCliReadAt,RcdMdxInflateRaw)==RCD_MDX_OK;
    }else{
        off=src->Base+(lba-src->First)*src->Stride;
        ok=off<=src->Size && src->Size-off>=96 &&
            RcdMdxCliReadAt(src->File,(RCD_MDX_U32)off,raw,96);
    }
    if(!ok){++st->Failed;return;}
    if(!st->Read){printf("First PW96 LBA %lu: ",lba);RcdSubMetaHex(raw,96);}
    ++st->Read;
    for(i=0;i<96 && !raw[i];++i){}
    if(i==96)++st->Zero;
    a=RcdSubMetaScore(st,raw,lba,src->Track,0);
    b=RcdSubMetaScore(st,raw,lba,src->Track,1);
    if(a && b)++st->Both;
}
static void RcdSubMetaRange(RCD_SUBMETA_SOURCE *src,ULONG first,ULONG end,
                           RCD_SUBMETA_STATS *st)
{
    ULONG i;
    for(i=first;i<end;++i)RcdSubMetaOne(src,i,st);
}
static int RcdSubMetaScan(RCD_SUBMETA_SOURCE *src)
{
    RCD_SUBMETA_STATS st;
    ULONG p,end,mid,last,a,b;
    unsigned i;
    const char *layout;
    memset(&st,0,sizeof(st));
    if(src->First>=src->Limit || src->Index01<src->First ||
       src->Index01>=src->Limit)return 1;
    printf("\nTrack %lu: stored LBA %lu..%lu, INDEX01 %lu, stride %lu\n",
           src->Track,src->First,src->Limit-1,src->Index01,src->Stride);
    p=src->Index01;
    if(p>src->First)
        RcdSubMetaRange(src,p-src->First>16?p-16:src->First,p,&st);
    end=src->Limit-p>256?p+256:src->Limit;
    RcdSubMetaRange(src,p,end,&st);
    /* Disjoint windows at middle and end, including track boundary. */
    mid=p+(src->Limit-p)/2;
    if(mid>=end && src->Limit-mid>=32){
        RcdSubMetaRange(src,mid,mid+16,&st);end=mid+16;
    }
    last=src->Limit-end>16?src->Limit-16:end;
    RcdSubMetaRange(src,last,src->Limit,&st);
    printf("Frames attempted=%lu read=%lu errors=%lu all-zero=%lu both=%lu\n",
           st.Tried,st.Read,st.Failed,st.Zero,st.Both);
    for(i=0;i<2;++i){
        const RCD_SUBMETA_SCORE *v=&st.S[i];
        printf("%s: CRC=%lu, CRC+ADR1+absolute LBA=%lu, track binary=%lu BCD=%lu, index binary=%lu BCD=%lu\n",
               i?"INTERLEAVED":"DEINTERLEAVED",v->Crc,v->Position,
               v->TrackBinary,v->TrackBcd,v->IndexBinary,v->IndexBcd);
    }
    a=st.S[0].Position;b=st.S[1].Position;
    layout="INCONCLUSIVE";
    if(a>=3 && !b)layout="DEINTERLEAVED";
    if(b>=3 && !a)layout="INTERLEAVED";
    if(a && b)layout="AMBIGUOUS (both layouts match)";
    printf("Detected layout: %s\n",layout);
    if(gRcdSubMetaObserver){
        int kind=0;
        if(a>=3 && !b)kind=1;
        if(b>=3 && !a)kind=2;
        if(a && b)kind=3;
        gRcdSubMetaObserver->Result(gRcdSubMetaObserver->Family,
             src->Stride==96?2352UL:src->Stride,src->Compressed,kind,
             st.Read,st.Failed,a>b?a:b);
    }
    return st.Failed || (!a && !b) || (a && b) || (a<3 && b<3);
}

static int RcdSubMetaMdxTrack(FILE *fp,const RCD_MDX_IMAGE *source,
                            ULONG first,ULONG index01,ULONG track,ULONG packedBytes,
                            ULONG logicalEnd)
{
    RCD_MDX_IMAGE im=*source;
    RCD_SUBMETA_SOURCE src;
    RCD_MDX_GROUP *groups=NULL;
    UCHAR *table=NULL,*packed=NULL,*cache=NULL,*compressed=NULL;
    ULONG bytes;
    int rc=1,good;
    printf("\nMDX track %lu: physical stride=%u compressed=%s\n",
           track,im.RawSectorBytes,im.TableOffset?"yes":"no");
    if(im.RawSectorBytes!=2144U && im.RawSectorBytes!=2432U &&
       im.RawSectorBytes!=2448U){puts("No supported PW96 suffix.");return 0;}
    RcdSubMetaCandidate();
    /* Keep all original physical geometry. Select just the final 96 bytes
     * via a private image descriptor; the existing reader still inflates
     * complete physical groups. No changes to mounted/runtime readers. */
    if(im.TableOffset){
        if(!im.GroupCount || im.GroupCount>RCD_MDX_MOUNT_MAX_GROUPS)goto Done;
        bytes=im.GroupCount*2UL;
        groups=(RCD_MDX_GROUP*)malloc(im.GroupCount*sizeof(*groups));
        table=(UCHAR*)malloc(bytes);
        packed=(UCHAR*)malloc(65536UL);
        cache=(UCHAR*)malloc(RCD_MDX_GROUP_BUFFER);
        compressed=(UCHAR*)malloc(RCD_MDX_GROUP_BUFFER);
        if(!groups || !table || !packed || !cache || !compressed)goto Done;
        if(packedBytes){
            good=packedBytes<=65536UL &&
                 RcdMdxCliReadAt(fp,im.TableOffset,packed,(RCD_MDX_U32)packedBytes) &&
                 RcdMdxInflateZlib(packed,(RCD_MDX_U32)packedBytes,table,(RCD_MDX_U32)bytes);
        }else good=RcdMdxDecodeGroupTable(RcdMdxCliReadAt,fp,&im,table,
                         (RCD_MDX_U32)bytes,packed,65536U)==RCD_MDX_OK;
        if(!good || RcdMdxBuildIndex(&im,table,(RCD_MDX_U32)bytes,
                                    groups,im.GroupCount)!=RCD_MDX_OK)goto Done;
        RcdMdxSetBuffers(&im,cache,compressed);
    }
    im.PayloadOffset=im.RawSectorBytes-96U;im.SectorBytes=96U;
    memset(&src,0,sizeof(src));
    src.File=fp;src.Mdx=&im;src.Stride=im.RawSectorBytes;
    src.Compressed=im.TableOffset!=0;
    src.First=first;src.Index01=index01;src.Limit=first+im.SectorCount;src.Track=track;
    if(logicalEnd && src.Limit>logicalEnd){
        printf("Physical end %lu; logical end %lu; physical group geometry retained.\n",
               src.Limit,logicalEnd);
        src.Limit=logicalEnd;
    }
    rc=RcdSubMetaScan(&src);
Done:
    if(rc)printf("MDX track %lu: scan or index preparation incomplete.\n",track);
    free(groups);free(table);free(packed);free(cache);free(compressed);
    return rc;
}
static int RcdSubMetaMdx(const char *path)
{
    FILE *fp=NULL;
    UCHAR *desc=NULL,head[64];
    RCD_MDX_MULTI_DISC *disc=NULL;
    RCD_MDX_IMAGE im;
    RCD_MDX_U32 bytes,footer,i,descBytes=0;
    long len;
    int rc=1,found=0,parseRc,audioDiagnostic=0;
    fp=fopen(path,"rb");if(!fp){RcdPrintImageOpenFailure(path);goto Done;}
    desc=(UCHAR*)malloc(32768U);disc=(RCD_MDX_MULTI_DISC*)malloc(sizeof(*disc));
    if(!desc || !disc || fseek(fp,0,SEEK_END) || (len=ftell(fp))<64 ||
       !RcdMdxCliReadAt(fp,0,head,sizeof(head)) || !RcdMdxHasMagic(head))goto Done;
    printf("MDX header version: %u.%u\n",(unsigned)head[16],(unsigned)head[17]);
    if(gRcdSubMetaObserver)gRcdSubMetaObserver->Family=3;
    bytes=(RCD_MDX_U32)len;footer=(RCD_MDX_U32)head[48]|
        ((RCD_MDX_U32)head[49]<<8)|((RCD_MDX_U32)head[50]<<16)|((RCD_MDX_U32)head[51]<<24);
    if(RcdMdxDecodeDescriptor(RcdMdxCliReadAt,fp,bytes,desc,32768U,&descBytes)!=RCD_MDX_OK)
        goto Done;
    if(RcdMdxParsePlainDescriptor(desc,descBytes,bytes,&im)==RCD_MDX_OK){
        found=1;rc=RcdSubMetaMdxTrack(fp,&im,0,0,1,0,0);
    }else{
        parseRc=RcdMdxMultiParse(desc,descBytes,bytes,footer,disc);
        if(parseRc!=RCD_MDX_OK){
            printf("SUBMETA: strict multi-track parse=%d; trying audio-only diagnostic.\n",parseRc);
            parseRc=RcdMdxMultiParseAudioDiagnostic(desc,descBytes,bytes,footer,disc);
            if(parseRc!=RCD_MDX_OK){
                printf("SUBMETA: audio-only parse=%d.\n",parseRc);goto Done;
            }
            audioDiagnostic=1;
            puts("SUBMETA: audio-only diagnostic geometry accepted (not mount support).");
        }
        rc=0;found=1;
        for(i=0;i<disc->TrackCount;++i){
            const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
            if(RcdSubMetaMdxTrack(fp,&t->Image,t->DiscLba,t->Index01Lba,
                                  t->Number,t->TableBytes,
                                  audioDiagnostic?disc->LeadOutLba:0))rc=1;
        }
    }
Done:
    if(!found)puts("SUBMETA: cannot parse MDX descriptor or image.");
    free(desc);free(disc);if(fp)fclose(fp);
    return rc;
}

static int RcdSubMetaMapped(const char *path,int ccd)
{
    BYTE *packet=NULL;
    DWORD bytes=0;
    RCD_CUE_DISC *disc=NULL;
    RCD_CCD_METADATA meta;
    RCD06_MULTI_GEOMETRY *g=NULL;
    PRCD_DISC_CCD_EXTRA extra=NULL;
    const RCD_DISC_FILE_DESC *files;
    RCD_SUBMETA_SOURCE src;
    ULONG i,base,end,stride,physical;
    FILE *fp=NULL;
    int ok,rc=1;
    UCHAR mdsHead[18];
    memset(&meta,0,sizeof(meta));
    g=(RCD06_MULTI_GEOMETRY*)malloc(sizeof(*g));
    if(!g)goto Done;
    if(ccd){
        if(gRcdSubMetaObserver)gRcdSubMetaObserver->Family=0;
        disc=(RCD_CUE_DISC*)malloc(sizeof(*disc));
        if(!disc)goto Done;
        ok=RcdParseCcdEx(path,disc,&meta);
        if(ok)ok=RcdBuildCcdDiscMap(disc,&meta,0,&packet,&bytes);
        if(ok)ok=Rcd06CcdFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,g);
        if(ok)extra=RcdCcdExtraAt((PRCD_DISC_MAP_HEADER)packet,bytes);
        if(!ok || !extra)goto Done;
        if(!extra->SubPath[0]){puts("CCD has no SUB sidecar.");rc=0;goto Done;}
    }else{
        fp=fopen(path,"rb");
        if(fp){
            if(fread(mdsHead,1,sizeof(mdsHead),fp)==sizeof(mdsHead))
                printf("MDS header version: %u.%u\n",
                       (unsigned)mdsHead[16],(unsigned)mdsHead[17]);
            fclose(fp);fp=NULL;
        }
        if(!RcdBuildMdsDiscMap(path,0,&packet,&bytes) ||
           !Rcd06MdsFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,g)){
            puts("SUBMETA: unsupported MDS map geometry.");goto Done;
        }
    }
    if(!ccd && gRcdSubMetaObserver)
        gRcdSubMetaObserver->Family=RCD_DISC_IS_MDS_V2(((const RCD_DISC_MAP_HEADER*)packet)->Version)?2:1;
    files=(const RCD_DISC_FILE_DESC*)((const RCD_DISC_MAP_HEADER*)packet+1);
    printf("Map version=%lu, tracks=%lu, lead-out=%lu\n",
           ((const RCD_DISC_MAP_HEADER*)packet)->Version,g->TrackCount,g->LeadOutLba);
    rc=0;
    for(i=0;i<g->TrackCount;++i){
        const RCD_DISC_TRACK_DESC *t=&g->Tracks[i];
        const RCD06_FILE_GEOMETRY *f=&g->Files[t->FileIndex];
        memset(&src,0,sizeof(src));
        src.Track=t->Number;src.First=t->DiscStartLba;
        src.Index01=src.First;
        end=i+1<g->TrackCount?g->Tracks[i+1].DiscStartLba:g->LeadOutLba;
        stride=t->SectorSize;
        if(ccd){
            RcdSubMetaCandidate();
            src.Stride=96;src.Base=src.First*96UL;src.Size=extra->SubBytes;
            if(t->Index00!=RCD_DISC_TIME_NONE && t->Index00<t->Index01 &&
               t->Index01-t->Index00<=src.First){
                src.First-=t->Index01-t->Index00;src.Base=src.First*96UL;
            }
            if(i+1<g->TrackCount){
                const RCD_DISC_TRACK_DESC *next=&g->Tracks[i+1];
                if(next->Index00!=RCD_DISC_TIME_NONE && next->Index00<next->Index01)
                    end-=next->Index01-next->Index00;
            }
            fp=fopen(extra->SubPath,"rb");
        }else{
            if(stride!=2144 && stride!=2448){
                printf("Track %lu: stride %lu, no PW96 suffix.\n",src.Track,stride);continue;
            }
            RcdSubMetaCandidate();
            src.Stride=stride;src.Size=f->FileBytes;
            if(g->Layout==RCD06_LAYOUT_MDS_ABS){
                base=g->Offsets[i].Index1ByteLow;
                src.Index01+=t->Pregap;
            }else{
                base=t->Index01*stride;
                physical=f->FrameCount;
                if(i+1<g->TrackCount && g->Tracks[i+1].FileIndex==t->FileIndex){
                    const RCD_DISC_TRACK_DESC *next=&g->Tracks[i+1];
                    physical=next->Index00!=RCD_DISC_TIME_NONE?next->Index00:next->Index01;
                }
                if(physical<t->Index01){rc=1;continue;}
                if(end-src.First>physical-t->Index01)end=src.First+physical-t->Index01;
            }
            if(base>src.Size || src.Size-base<stride ||
               end<=src.First || end-src.First>(src.Size-base)/stride){rc=1;continue;}
            src.Base=base+stride-96UL;
            fp=fopen(files[t->FileIndex].Path,"rb");
        }
        if(!fp){puts("SUBMETA: cannot open backing file.");rc=1;continue;}
        src.File=fp;src.Limit=end;
        if(RcdSubMetaScan(&src))rc=1;
        fclose(fp);fp=NULL;
    }
Done:
    if(fp)fclose(fp);
    free(meta.Entries);free(disc);free(g);free(packet);
    return rc;
}
static int CmdSubMeta(const char *path)
{
    char full[MAX_PATH],mds[RCD_MAX_PATH];
    int fmt,rc;
    if(!RcdResolveImagePath(path,full,sizeof(full)))return 1;
    fmt=RcdDetectImageFormat(full);
    printf("SUBMETA v1: %s\n",full);
    if(fmt==RCD_IMAGE_FORMAT_MDF){
        if(!RcdMdfFindDescriptor(full,mds)){
            puts("SUBMETA: MDF requires matching MDS descriptor.");return 1;
        }
        strcpy(full,mds);fmt=RCD_IMAGE_FORMAT_MDS;
    }
    if(fmt==RCD_IMAGE_FORMAT_MDX)rc=RcdSubMetaMdx(full);
    else if(fmt==RCD_IMAGE_FORMAT_CCD || fmt==RCD_IMAGE_FORMAT_MDS)
        rc=RcdSubMetaMapped(full,fmt==RCD_IMAGE_FORMAT_CCD);
    else {puts("SUBMETA: use MDS/MDF, MDX or CCD.");return 1;}
    puts(rc?"SUBMETA: incomplete or inconclusive; inspect per-track results.":
            "SUBMETA: scan complete; inspect per-track results.");
    return rc;
}
