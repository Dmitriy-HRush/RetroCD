/* Offline PCM and Q alignment comparison for pure Audio CD MDX.
 * Included after SUBMETA.C and SUBSCAN.C. No mount, writes only report.
 * Uses existing multi-track reader with a private full-frame payload view. */
#include "MDXCMP_MATCH.H"

#define RCD_MDXCMP_WINDOW 16U
#define RCD_MDXCMP_REF_FRAMES (2U*RCD_MDXCMP_RADIUS+RCD_MDXCMP_WINDOW)
#define RCD_MDXCMP_GROUPS 16384U

typedef struct RCD_MDXCMP_STATS {
    ULONG Tried,Read,MdxError,ImgError,Zero,Ambiguous,NoMatch,Unique;
    ULONG QGood,QBad,QNoSub,QOther,QOutside,Paired,Same, Different;
    ULONG Audio[RCD_MDXCMP_BINS],Q[RCD_MDXCMP_BINS];
    long QMin,QMax;
} RCD_MDXCMP_STATS;

static void RcdMdxCmpQ(const UCHAR *raw,ULONG lba,RCD_MDXCMP_STATS *st,
                       int audioUnique,int audioDelta)
{
    UCHAR q[12];
    int m,s,f;
    long d;
    RcdSubMetaQ(raw,1,q);
    if(!RcdSubMetaCrc(q)){++st->QBad;return;}
    if((q[0]&15)!=1){++st->QOther;return;}
    m=RcdSubBcd(q[7]);s=RcdSubBcd(q[8]);f=RcdSubBcd(q[9]);
    if(m<0 || s<0 || f<0 || s>=60 || f>=75){++st->QBad;return;}
    d=((long)m*60L+s)*75L+f-150L-(long)lba;
    if(!st->QGood || d<st->QMin)st->QMin=d;
    if(!st->QGood || d>st->QMax)st->QMax=d;
    ++st->QGood;
    if(d < -RCD_MDXCMP_RADIUS || d > RCD_MDXCMP_RADIUS)++st->QOutside;
    else ++st->Q[d+RCD_MDXCMP_RADIUS];
    if(audioUnique){
        ++st->Paired;
        if(d==audioDelta)++st->Same;else ++st->Different;
    }
}
static void RcdMdxCmpPrint(const char *label,const RCD_MDXCMP_STATS *s)
{
    int i;
    printf("%s: attempted=%lu read=%lu MDX-errors=%lu IMG-errors=%lu\n",
           label,s->Tried,s->Read,s->MdxError,s->ImgError);
    printf("  PCM: unique=%lu zero=%lu ambiguous=%lu no-match=%lu\n",
           s->Unique,s->Zero,s->Ambiguous,s->NoMatch);
    printf("  PCM delta histogram:");
    for(i=0;i<RCD_MDXCMP_BINS;++i)if(s->Audio[i])
        printf(" %+d:%lu",i-RCD_MDXCMP_RADIUS,s->Audio[i]);
    if(!s->Unique)printf(" none");
    puts("");
    printf("  Q: valid ADR1=%lu invalid CRC/MSF=%lu other ADR=%lu no SUB=%lu\n",
           s->QGood,s->QBad,s->QOther,s->QNoSub);
    printf("  Q delta histogram:");
    for(i=0;i<RCD_MDXCMP_BINS;++i)if(s->Q[i])
        printf(" %+d:%lu",i-RCD_MDXCMP_RADIUS,s->Q[i]);
    if(!s->QGood)printf(" none");
    if(s->QOutside)printf(" outside-window:%lu",s->QOutside);
    if(s->QGood)printf(" range=%+ld..%+ld",s->QMin,s->QMax);
    puts("");
    printf("  Joint unique PCM + valid Q: %lu; same delta=%lu different=%lu\n",
           s->Paired,s->Same,s->Different);
}
static void RcdMdxCmpAdd(RCD_MDXCMP_STATS *a,const RCD_MDXCMP_STATS *b)
{
    unsigned i;
    if(b->QGood && (!a->QGood || b->QMin<a->QMin))a->QMin=b->QMin;
    if(b->QGood && (!a->QGood || b->QMax>a->QMax))a->QMax=b->QMax;
    a->Tried+=b->Tried;a->Read+=b->Read;
    a->MdxError+=b->MdxError;a->ImgError+=b->ImgError;
    a->Zero+=b->Zero;a->Ambiguous+=b->Ambiguous;
    a->NoMatch+=b->NoMatch;a->Unique+=b->Unique;
    a->QGood+=b->QGood;a->QBad+=b->QBad;a->QOther+=b->QOther;
    a->QNoSub+=b->QNoSub;a->QOutside+=b->QOutside;
    a->Paired+=b->Paired;a->Same+=b->Same;a->Different+=b->Different;
    for(i=0;i<RCD_MDXCMP_BINS;++i){
        a->Audio[i]+=b->Audio[i];a->Q[i]+=b->Q[i];
    }
}
static void RcdMdxCmpWindow(RCD_MDX_MULTI_READER *reader,FILE *img,
                           ULONG imgSectors,UCHAR *ref,ULONG first,ULONG end,
                           const char *label,RCD_MDXCMP_STATS *total)
{
    RCD_MDXCMP_STATS st;
    UCHAR raw[2448];
    RCD_MDX_U32 written;
    ULONG lo,hi,n,lba;
    int usable,kind,d,code;
    if(first>=end)return;
    memset(&st,0,sizeof(st));
    lo=first>RCD_MDXCMP_RADIUS?first-RCD_MDXCMP_RADIUS:0;
    hi=end+RCD_MDXCMP_RADIUS;
    if(hi>imgSectors)hi=imgSectors;
    n=hi>lo?hi-lo:0;
    usable=n && n<=RCD_MDXCMP_REF_FRAMES &&
        RcdMdxCliReadAt(img,(RCD_MDX_U32)(lo*RCD_MDXCMP_AUDIO_BYTES),
                       ref,(RCD_MDX_U32)(n*RCD_MDXCMP_AUDIO_BYTES));
    printf("WINDOW %s: MDX LBA %lu..%lu; IMG reference start=%lu count=%lu\n",
           label,first,end-1,lo,n);
    for(lba=first;lba<end;++lba){
        ++st.Tried;
        code=RcdMdxMultiReadSector(reader,(RCD_MDX_U32)lba,raw,sizeof(raw),&written);
        if(code!=RCD_MDX_OK || (written!=2352U && written!=2448U)){
            ++st.MdxError;
            printf("  MDX read failed at %lu: code=%d bytes=%u\n",lba,code,written);
            continue;
        }
        ++st.Read;d=0;kind=RCD_MDXCMP_NONE;
        if(!usable)++st.ImgError;
        else{
            kind=RcdMdxCmpMatch(raw,ref,(unsigned)lo,(unsigned)n,(unsigned)lba,&d);
            if(kind==RCD_MDXCMP_UNIQUE){++st.Unique;++st.Audio[d+RCD_MDXCMP_RADIUS];}
            else if(kind==RCD_MDXCMP_ZERO)++st.Zero;
            else if(kind==RCD_MDXCMP_AMBIGUOUS)++st.Ambiguous;
            else ++st.NoMatch;
        }
        if(written==2448U)RcdMdxCmpQ(raw+2352,lba,&st,kind==RCD_MDXCMP_UNIQUE,d);
        else ++st.QNoSub;
    }
    RcdMdxCmpPrint(label,&st);RcdMdxCmpAdd(total,&st);
}
static ULONG RcdMdxCmpMin(ULONG a,ULONG b){return a<b?a:b;}


/* Second pass tests a hypothesis only. It never changes the mount parser
 * or runtime address mapping. Reference PCM is compared even if silent
 * or repeated; unlike pass one, the address is specified in advance. */
typedef struct RCD_MDXCMP_VERIFY {
    ULONG Tried,Read,Match,Mismatch,MdxError,ImgError;
    ULONG QExact,QWrong,QBad,QOther,QNoSub,TailRead,TailMatch,TailQExact;
    ULONG NonzeroMatch;
} RCD_MDXCMP_VERIFY;

static void RcdMdxCmpVerifyPrint(const char *label,const RCD_MDXCMP_VERIFY *s)
{
    printf("%s: attempted=%lu read=%lu PCM-exact=%lu nonzero-exact=%lu PCM-different=%lu MDX-errors=%lu IMG-errors=%lu\n",
           label,s->Tried,s->Read,s->Match,s->NonzeroMatch,s->Mismatch,s->MdxError,s->ImgError);
    printf("  Q: exact-LBA=%lu wrong-LBA=%lu bad-CRC/MSF=%lu other-ADR=%lu no-SUB=%lu\n",
           s->QExact,s->QWrong,s->QBad,s->QOther,s->QNoSub);
    printf("  Beyond original logical lead-out: read=%lu PCM-exact=%lu Q-exact=%lu\n",
           s->TailRead,s->TailMatch,s->TailQExact);
}
static void RcdMdxCmpVerifyAdd(RCD_MDXCMP_VERIFY *a,const RCD_MDXCMP_VERIFY *b)
{
    a->Tried+=b->Tried;a->Read+=b->Read;a->Match+=b->Match;
    a->Mismatch+=b->Mismatch;a->MdxError+=b->MdxError;a->ImgError+=b->ImgError;
    a->QExact+=b->QExact;a->QWrong+=b->QWrong;a->QBad+=b->QBad;
    a->QOther+=b->QOther;a->QNoSub+=b->QNoSub;
    a->TailRead+=b->TailRead;a->TailMatch+=b->TailMatch;a->TailQExact+=b->TailQExact;
    a->NonzeroMatch+=b->NonzeroMatch;
}
static void RcdMdxCmpVerifyWindow(const RCD_MDX_AUDIO_MAP *map,
                         RCD_MDX_MULTI_READER *reader,FILE *img,
                         ULONG lead,ULONG shift,ULONG first,ULONG end,
                         const char *label,RCD_MDXCMP_VERIFY *total)
{
    RCD_MDXCMP_VERIFY s;
    UCHAR raw[2448],pcm[2352],q[12];
    RCD_MDX_U32 written;
    ULONG lba,physical,absLba,i;
    int code,m,sec,f,tail;
    if(first>=end || end>lead)return;
    memset(&s,0,sizeof(s));
    printf("VERIFY %s: logical %lu..%lu -> physical %lu..%lu\n",
           label,first,end-1,first+shift,end-1+shift);
    for(lba=first;lba<end;++lba){
        physical=lba+shift;tail=physical>=lead;
        ++s.Tried;
        code=RcdMdxAudioMapRead(map,reader,(RCD_MDX_U32)lba,raw,sizeof(raw),&written);
        if(code!=RCD_MDX_OK || (written!=2352U && written!=2448U)){
            ++s.MdxError;printf("  MDX read failed: logical=%lu physical=%lu code=%d bytes=%u\n",
                 lba,physical,code,written);continue;
        }
        ++s.Read;if(tail)++s.TailRead;
        if(!RcdMdxCliReadAt(img,(RCD_MDX_U32)(lba*2352UL),pcm,2352U)){
            ++s.ImgError;printf("  IMG read failed at %lu\n",lba);
        }else if(!memcmp(raw,pcm,2352U)){
            ++s.Match;if(tail)++s.TailMatch;
            for(i=0;i<2352U && !raw[i];++i){}
            if(i<2352U)++s.NonzeroMatch;
        }else{
            ++s.Mismatch;printf("  PCM DIFFERENT: logical=%lu physical=%lu\n",lba,physical);
        }
        if(written!=2448U){++s.QNoSub;continue;}
        RcdSubMetaQ(raw+2352,1,q);
        if(!RcdSubMetaCrc(q)){++s.QBad;continue;}
        if((q[0]&15)!=1){++s.QOther;continue;}
        m=RcdSubBcd(q[7]);sec=RcdSubBcd(q[8]);f=RcdSubBcd(q[9]);
        if(m<0 || sec<0 || f<0 || sec>=60 || f>=75 ||
           ((ULONG)m*60UL+(ULONG)sec)*75UL+(ULONG)f<150UL){
            ++s.QBad;continue;
        }
        absLba=((ULONG)m*60UL+(ULONG)sec)*75UL+(ULONG)f-150UL;
        if(absLba==lba){++s.QExact;if(tail)++s.TailQExact;}
        else{++s.QWrong;printf("  Q DIFFERENT: logical=%lu physical=%lu Q-LBA=%lu\n",
                                  lba,physical,absLba);}
        if(lba==first || lba+1==end){
            printf("  EDGE logical=%lu physical=%lu Q-LBA=%lu track=%02X index=%02X\n",
                   lba,physical,absLba,(unsigned)q[1],(unsigned)q[2]);
        }
    }
    RcdMdxCmpVerifyPrint(label,&s);RcdMdxCmpVerifyAdd(total,&s);
}

/* Exercise the shared opt-in mapping without altering the descriptor's
 * logical A2 or the existing public read/mount policy. */
static int RcdMdxCmpVerifyShift(RCD_MDX_MULTI_READER *reader,
                         RCD_MDX_MULTI_DISC *disc,FILE *img,ULONG imgSectors,
                         const RCD_MDXCMP_STATS *baseline)
{
    RCD_MDXCMP_VERIFY total;
    RCD_MDX_AUDIO_MAP map;
    RCD_MDX_U32 candidate,validQ,ignoredQ;
    ULONG lead,physicalEnd,shift,i,boundary,first,end,span;
    int result=0;
    lead=disc->LeadOutLba;
    physicalEnd=disc->Tracks[disc->TrackCount-1].DiscLba+
                disc->Tracks[disc->TrackCount-1].Image.SectorCount;
    shift=disc->Tracks[0].Index01Lba-disc->Tracks[0].DiscLba;
    puts("\n================ COMPENSATED ADDRESS CHECK ================");
    if(!shift || shift>150U || physicalEnd<=lead || physicalEnd-lead!=shift ||
       imgSectors!=lead){
        puts("SKIPPED: geometry does not describe the initial-pregap tail hypothesis.");
        return 0;
    }
    for(i=1;i<disc->TrackCount;++i){
        if(disc->Tracks[i].DiscLba!=disc->Tracks[i-1].DiscLba+
                                     disc->Tracks[i-1].Image.SectorCount){
            puts("SKIPPED: stored track ranges are not contiguous.");return 0;
        }
    }
    if(!baseline->Unique || !baseline->Paired ||
       baseline->Audio[RCD_MDXCMP_RADIUS-(int)shift]!=baseline->Unique ||
       baseline->Different || baseline->NoMatch || baseline->MdxError ||
       baseline->ImgError){
        puts("SKIPPED: baseline PCM/Q evidence does not support a single offset.");return 0;
    }
    printf("Candidate shift=+%lu; original logical lead-out=%lu; physical end=%lu\n",
           shift,lead,physicalEnd);
    puts("Exact same-LBA IMG comparison, including silence; overlapping windows may repeat sectors.");
    memset(&total,0,sizeof(total));
    if(RcdMdxAudioMapCandidate(disc,&candidate)!=RCD_MDX_OK ||
       candidate!=shift){
        puts("COMPENSATED RESULT: shared audio map rejected geometry.");return 1;
    }
    if(RcdMdxAudioMapProbe(reader,&map,&validQ,&ignoredQ)!=RCD_MDX_OK ||
       map.Shift!=candidate){
        printf("Q PROBE REJECTED: valid=%u ignored=%u\n",validQ,ignoredQ);return 1;
    }
    printf("Q PROBE ACCEPTED: shift=%u valid=%u ignored=%u\n",map.Shift,validQ,ignoredQ);
    puts("Using shared audio map; descriptor A2 unchanged.");
    reader->ActiveTrack=RCD_MDX_MULTI_NO_TRACK;
    span=shift+RCD_MDXCMP_WINDOW;
    RcdMdxCmpVerifyWindow(&map,reader,img,lead,shift,0,RcdMdxCmpMin(span,lead),"DISC START",&total);
    for(i=0;i<disc->TrackCount;++i){
        /* Test both the TOC INDEX01 and the actual stored-track switch.
         * They may differ because physical tracks include pregaps. */
        boundary=disc->Tracks[i].Index01Lba;
        first=boundary>RCD_MDXCMP_WINDOW?boundary-RCD_MDXCMP_WINDOW:0;
        end=RcdMdxCmpMin(boundary+RCD_MDXCMP_WINDOW,lead);
        printf("TOC track %u INDEX01=%lu\n",disc->Tracks[i].Number,boundary);
        RcdMdxCmpVerifyWindow(&map,reader,img,lead,shift,first,end,"INDEX01 BOUNDARY",&total);
        if(i && disc->Tracks[i].DiscLba>=shift){
            boundary=disc->Tracks[i].DiscLba-shift;
            first=boundary>RCD_MDXCMP_WINDOW?boundary-RCD_MDXCMP_WINDOW:0;
            end=RcdMdxCmpMin(boundary+RCD_MDXCMP_WINDOW,lead);
            printf("Stored track switch %u logical=%lu physical=%u\n",
                   disc->Tracks[i].Number,boundary,disc->Tracks[i].DiscLba);
            RcdMdxCmpVerifyWindow(&map,reader,img,lead,shift,first,end,"PHYSICAL TRACK SWITCH",&total);
        }
        /* At least one non-boundary PCM window on every track. */
        first=disc->Tracks[i].Index01Lba;
        end=i+1<disc->TrackCount?disc->Tracks[i+1].Index01Lba:lead;
        if(end>first && end-first>=2U*RCD_MDXCMP_WINDOW){
            first+=(end-first)/2;
            end=RcdMdxCmpMin(first+RCD_MDXCMP_WINDOW,end);
            RcdMdxCmpVerifyWindow(&map,reader,img,lead,shift,first,end,"TRACK MIDDLE",&total);
        }
    }
    /* Always cover every extra physical frame, including the last one. */
    RcdMdxCmpVerifyWindow(&map,reader,img,lead,shift,lead>span?lead-span:0,lead,
                         "DISC END AND PHYSICAL TAIL",&total);
    reader->ActiveTrack=RCD_MDX_MULTI_NO_TRACK;
    RcdMdxCmpVerifyPrint("COMPENSATED TOTAL",&total);
    if(total.Tried!=total.Match || total.MdxError || total.ImgError ||
       total.QWrong || total.TailRead!=shift || total.TailMatch!=shift ||
       !total.NonzeroMatch || !total.QExact || !total.TailQExact){
        puts("COMPENSATED RESULT: INCOMPLETE OR MISMATCH");result=1;
    }else{
        puts("COMPENSATED RESULT: ALL SAMPLED PCM EXACT; ALL VALID ADR1 Q EXACT; FULL TAIL PCM EXACT.");
        if(total.QBad || total.QOther || total.QNoSub)
            puts("Some Q frames cannot verify position (CRC/MSF, other ADR, or no SUB).");
    }
    return result;
}

static int CmdMdxCompare(const char *mdxPath,const char *imgPath)
{
    FILE *mdx=NULL,*img=NULL;
    RCD_MDX_MULTI_DISC *disc=NULL;
    RCD_MDX_MULTI_READER reader;
    RCD_MDX_GROUP *groups=NULL;
    UCHAR head[64],*desc=NULL,*table=NULL,*packed=NULL,*cache=NULL,*compressed=NULL,*ref=NULL;
    RCD_MDX_U32 descBytes=0,footer;
    ULONG i,imgSectors,first,index,end,p,mid,last;
    long mdxBytes,imgBytes;
    int code,rc=1;
    char log[MAX_PATH];
    RCD_MDXCMP_STATS total,trackStats;
    if(!RcdDiagOpenLog(log,"MDX_COMPARE.LOG","MDC%05u.LOG")){
        fputs("MDXCOMPARE: cannot create log in current directory.\n",stderr);return 1;
    }
    fprintf(stderr,"MDXCOMPARE log: %s\n",log);
    printf("MDXCOMPARE v4\nMDX: %s\nIMG: %s\nLog: %s\n",mdxPath,imgPath,log);
    puts("Read-only offline comparison; pure Audio CD only.");
    puts("Reference assumes IMG sector 0 corresponds to disc LBA 0.");
    puts("PCM delta = matching IMG sector minus requested MDX LBA; Q delta = Q absolute LBA minus requested MDX LBA.");
    puts("Exact unique full-sector PCM matches only; +/-150 search; zeros/repeats excluded.");
    puts("Sampled windows, not a full-image comparison; no byte-order or sub-sector shift correction.");
    memset(&total,0,sizeof(total));
    mdx=fopen(mdxPath,"rb");img=fopen(imgPath,"rb");
    if(!mdx || !img){puts("ERROR: cannot open input file.");goto Done;}
    if(fseek(mdx,0,SEEK_END) || (mdxBytes=ftell(mdx))<64 ||
       fseek(img,0,SEEK_END) || (imgBytes=ftell(img))<=0 ||
       imgBytes%2352L){
        puts("ERROR: unsupported file size (signed 2 GiB limit; IMG must be whole 2352-byte sectors).");goto Done;
    }
    imgSectors=(ULONG)(imgBytes/2352L);
    printf("MDX bytes=%ld; IMG bytes=%ld; IMG sectors=%lu\n",mdxBytes,imgBytes,imgSectors);
    disc=(RCD_MDX_MULTI_DISC*)malloc(sizeof(*disc));desc=(UCHAR*)malloc(32768U);
    groups=(RCD_MDX_GROUP*)malloc(RCD_MDXCMP_GROUPS*sizeof(*groups));
    table=(UCHAR*)malloc(RCD_MDXCMP_GROUPS*2U);packed=(UCHAR*)malloc(65536U);
    cache=(UCHAR*)malloc(RCD_MDX_GROUP_BUFFER);compressed=(UCHAR*)malloc(RCD_MDX_GROUP_BUFFER);
    ref=(UCHAR*)malloc(RCD_MDXCMP_REF_FRAMES*RCD_MDXCMP_AUDIO_BYTES);
    if(!disc || !desc || !groups || !table || !packed || !cache || !compressed || !ref){
        puts("ERROR: out of memory.");goto Done;
    }
    if(!RcdMdxCliReadAt(mdx,0,head,sizeof(head)) || !RcdMdxHasMagic(head)){
        puts("ERROR: invalid MDX header.");goto Done;
    }
    footer=(RCD_MDX_U32)head[48]|((RCD_MDX_U32)head[49]<<8)|
           ((RCD_MDX_U32)head[50]<<16)|((RCD_MDX_U32)head[51]<<24);
    code=RcdMdxDecodeDescriptor(RcdMdxCliReadAt,mdx,(RCD_MDX_U32)mdxBytes,
                                desc,32768U,&descBytes);
    if(code!=RCD_MDX_OK){printf("ERROR: descriptor decode=%d\n",code);goto Done;}
    code=RcdMdxMultiParseAudioDiagnostic(desc,descBytes,(RCD_MDX_U32)mdxBytes,footer,disc);
    if(code!=RCD_MDX_OK){printf("ERROR: pure-audio diagnostic parse=%d\n",code);goto Done;}
    printf("Tracks=%u; lead-out=%u; physical end=%u\n",disc->TrackCount,disc->LeadOutLba,
           disc->Tracks[disc->TrackCount-1].DiscLba+disc->Tracks[disc->TrackCount-1].Image.SectorCount);
    if(imgSectors!=disc->LeadOutLba)
        puts("WARNING: IMG sector count differs from MDX logical lead-out; verify reference origin.");
    /* Local-only descriptor: return full frame, leave all compressed geometry unchanged. */
    for(i=0;i<disc->TrackCount;++i){
        RCD_MDX_IMAGE *im=&disc->Tracks[i].Image;
        if(!disc->Tracks[i].Audio || (im->RawSectorBytes!=2352U && im->RawSectorBytes!=2448U)){
            puts("ERROR: non-audio or unsupported stride.");goto Done;
        }
        im->SectorBytes=im->RawSectorBytes;im->PayloadOffset=0;
    }
    code=RcdMdxMultiAttach(&reader,disc,groups,RCD_MDXCMP_GROUPS,table,
              RCD_MDXCMP_GROUPS*2U,packed,65536U,cache,compressed,mdx,
              RcdMdxCliReadAt,RcdMdxInflateRaw,RcdMdxInflateZlib);
    if(code!=RCD_MDX_OK){printf("ERROR: attach=%d\n",code);goto Done;}
    for(i=0;i<disc->TrackCount;++i){
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
        memset(&trackStats,0,sizeof(trackStats));
        first=t->DiscLba;index=t->Index01Lba;
        end=RcdMdxCmpMin(first+t->Image.SectorCount,disc->LeadOutLba);
        fprintf(stderr,"MDXCOMPARE track %u/%u\n",t->Number,disc->TrackCount);
        printf("\nTRACK %u: stored=%lu..%lu INDEX01=%lu stride=%u compressed=%s\n",
               t->Number,first,end-1,index,t->Image.RawSectorBytes,t->Image.TableOffset?"yes":"no");
        if(index>first)
            RcdMdxCmpWindow(&reader,img,imgSectors,ref,
                index-first>RCD_MDXCMP_WINDOW?index-RCD_MDXCMP_WINDOW:first,
                index,"PREGAP",&trackStats);
        p=RcdMdxCmpMin(index+RCD_MDXCMP_WINDOW,end);
        RcdMdxCmpWindow(&reader,img,imgSectors,ref,index,p,"START",&trackStats);
        mid=index+(end-index)/2;
        if(mid>=p && end-mid>=2U*RCD_MDXCMP_WINDOW){
            RcdMdxCmpWindow(&reader,img,imgSectors,ref,mid,mid+RCD_MDXCMP_WINDOW,"MIDDLE",&trackStats);
            p=mid+RCD_MDXCMP_WINDOW;
        }
        last=end-p>RCD_MDXCMP_WINDOW?end-RCD_MDXCMP_WINDOW:p;
        RcdMdxCmpWindow(&reader,img,imgSectors,ref,last,end,"END",&trackStats);
        RcdMdxCmpPrint("TRACK TOTAL",&trackStats);RcdMdxCmpAdd(&total,&trackStats);
        if(fflush(stdout)==EOF || ferror(stdout))goto Done;
    }
    puts("\n================ MDXCOMPARE SUMMARY ================");
    RcdMdxCmpPrint("DISC TOTAL",&total);
    rc=(total.MdxError || total.ImgError || !total.Unique)?1:0;
    if(RcdMdxCmpVerifyShift(&reader,disc,img,imgSectors,&total))rc=1;
    puts("END OF MDXCOMPARE");
Done:
    free(disc);free(desc);free(groups);free(table);free(packed);
    free(cache);free(compressed);free(ref);
    if(mdx)fclose(mdx);if(img)fclose(img);
    if(fflush(stdout)==EOF || ferror(stdout))rc=1;
    fprintf(stderr,"MDXCOMPARE: %s; log: %s\n",rc?"incomplete/error":"sampling complete",log);
    return rc;
}
