/* Included by NT08F_DPM_TEST.C: reuse its SCSI packet, transport and speed
 * checks. Real media uses ISO9660 data extent, not the fixture signature. */
static LARGE_INTEGER clockFreq;
static int useQpc;
static ULONG Le32(const UCHAR *q)
{
    return ((ULONG)q[3]<<24)|((ULONG)q[2]<<16)|((ULONG)q[1]<<8)|q[0];
}
static int ReadReal(HANDLE h,ULONG lba,double *ms)
{
    LARGE_INTEGER a,b;
    ULONG tick;
    int precise;
    Init(10,2048);p.Spt.Cdb[0]=0x28;Put32(p.Spt.Cdb+2,lba);Put16(p.Spt.Cdb+7,1);
    tick=GetTickCount();precise=useQpc && QueryPerformanceCounter(&a);
    if(!Send(h,2048,0)){printf("READ(10) LBA=%lu FAIL\n",lba);return 0;}
    *ms=(double)(GetTickCount()-tick);
    if(precise && QueryPerformanceCounter(&b) && b.QuadPart>=a.QuadPart)
        *ms=((double)(b.QuadPart-a.QuadPart)*1000.0)/(double)clockFreq.QuadPart;
    return 1;
}
static int Media(HANDLE h,ULONG *extent,ULONG *fingerprint)
{
    ULONG last,blocks;
    double ms;
    DPM_STATS s;
    Init(10,8);p.Spt.Cdb[0]=0x25;
    if(!Send(h,8,1) || Get32(p.Data+4)!=2048UL)return 0;
    last=Get32(p.Data);
    if(last<32 || last==0xFFFFFFFFUL || !ReadReal(h,16,&ms))return 0;
    blocks=Le32(p.Data+80);
    if(p.Data[0]!=1 || memcmp(p.Data+1,"CD001",5) || p.Data[6]!=1 ||
        blocks!=Get32(p.Data+84) || blocks<48 || blocks>last+1 ||
        p.Data[128]!=0 || p.Data[129]!=8 || p.Data[130]!=8 || p.Data[131]!=0){
        puts("Need an ISO9660 primary volume at LBA 16 (2048-byte data sectors).");return 0;
    }
    StatsInit(&s);StatsAdd(&s,ms,p.Data,2048);
    *extent=blocks;*fingerprint=s.hash;
    printf("MEDIA capacity=%lu data-extent=%lu volume=%.32s PVD=%08lX\n",
           last+1,blocks,p.Data+40,*fingerprint);
    return 1;
}
static int Range(ULONG extent,ULONG start,ULONG *count)
{
    if(start<32 || start>=extent)return 0;
    if(!*count)*count=extent-start;
    if(*count<32 || *count>extent-start){
        puts("Range must contain at least 32 sectors within the data volume.");return 0;
    }
    return 1;
}
static int Sample(HANDLE h,const char *label,ULONG i,ULONG lba,DPM_STATS *s)
{
    double ms;
    if(!ReadReal(h,lba,&ms))return 0;
    StatsAdd(s,ms,p.Data,2048);
    printf("SAMPLE,%s,%lu,%lu,%.3f\n",label,i,lba,ms);
    return 1;
}
static void Summary(const char *label,const DPM_STATS *s)
{
    printf("SUMMARY,%s,n=%lu,min=%.3f,mean=%.3f,max=%.3f,sd=%.3f,hash=%08lX\n",
           label,s->n,s->min,s->mean,s->max,StatsSd(s),s->hash);
}
static int RandomSeries(HANDLE h,const char *label,ULONG start,ULONG count,
                        ULONG n,DPM_STATS *s)
{
    ULONG i,seed=0x524344UL;
    StatsInit(s);
    for(i=0;i<n;++i)
        if(!Sample(h,label,i,RandomLba(start,count,i,&seed),s))return 0;
    Summary(label,s);return 1;
}
static int OtherSeries(HANDLE h,ULONG start,ULONG count,ULONG n)
{
    ULONG i,j,lba,seed=0x524344UL;
    DPM_STATS repeat,head,tail;
    StatsInit(&repeat);StatsInit(&head);StatsInit(&tail);
    for(i=0;i<n;++i)
        if(!Sample(h,"repeat",i,start+count/2,&repeat))return 0;
    Summary("repeat",&repeat);
    if(repeat.mean<20.0){puts("Repeated-read DPM delay insufficient.");return 0;}
    /* Eight reads per run. Alternating quarters ensure a fresh seek for
     * each run; reserve seven sectors at the upper end. */
    for(i=0;i<n/8;++i){
        lba=RandomLba(start,count-7,i,&seed);
        for(j=0;j<8;++j)
            if(!Sample(h,j<4?"linear-head":"linear-tail",i*8+j,lba+j,
                       j<4?&head:&tail))return 0;
    }
    Summary("linear-head",&head);Summary("linear-tail",&tail);
    if(head.mean<20.0 || tail.mean+5.0>head.mean){
        puts("DPM linear fast-path contrast insufficient (verify range/load).");return 0;
    }
    return 1;
}
static int Number(const char *s,ULONG max,ULONG *value)
{
    ULONG v=0,d;
    if(!*s)return 0;
    while(*s){
        if(*s<'0' || *s>'9')return 0;
        d=(ULONG)(*s++-'0');
        if(d>max || v>(max-d)/10)return 0;
        v=v*10+d;
    }
    *value=v;return 1;
}
static int Address(const char *s)
{
    char buf[32],*a,*b;
    ULONG h,t,l;
    if(strlen(s)>=sizeof(buf))return 0;
    strcpy(buf,s);a=strchr(buf,':');if(!a)return 0;*a++=0;
    b=strchr(a,':');if(!b)return 0;*b++=0;
    if(!Number(buf,255,&h)||!Number(a,15,&t)||!Number(b,7,&l))return 0;
    aspiHa=(UCHAR)h;aspiTarget=(UCHAR)t;aspiLun=(UCHAR)l;return 1;
}
static int Prompt(const char *message)
{
    int c;
    fprintf(stderr,"%s\nPress Enter after mounting, or EOF to abort.\n",message);
    fflush(stdout);fflush(stderr);
    do{c=getchar();}while(c!='\n' && c!=EOF);
    return c!=EOF;
}
static int Real(int argc,char **argv)
{
    char device[]="\\\\.\\E:";
    HANDLE h=INVALID_HANDLE_VALUE;
    ULONG start=32,count=0,n=200,extent,isoPvd=0,pvd;
    DPM_STATS before,after,normal,slow,slower;
    int i,aspi=0,waitMount=0,reset=0,ok=0,changed=0;
    const char *arg;
    if(strlen(argv[1])!=2 || !isalpha((unsigned char)argv[1][0]) || argv[1][1]!=':')goto usage;
    for(i=3;i<argc;++i){
        arg=argv[i];
        if(!_stricmp(arg,"--wait-mount"))waitMount=1;
        else if(!_stricmp(arg,"--reset-iso"))reset=1;
        else if(!_stricmp(arg,"--aspi") && i+1<argc){
            if(!Address(argv[++i]))goto usage;
            aspi=1;
        }else if(!_stricmp(arg,"--samples") && i+1<argc){
            if(!Number(argv[++i],1000,&n) || n<8)goto usage;
        }else if(!_stricmp(arg,"--start") && i+1<argc){
            if(!Number(argv[++i],0xFFFFFFFFUL,&start))goto usage;
        }else if(!_stricmp(arg,"--count") && i+1<argc){
            if(!Number(argv[++i],0xFFFFFFFFUL,&count) || count<32)goto usage;
        }else goto usage;
    }
    if(start<32 || (reset && !count))goto usage;
    if((GetVersion()&0x80000000UL) && !aspi){
        puts("Win9x requires --aspi H:T:L; use --list-aspi first.");return 2;
    }
    if(aspi){
        if(!OpenAspi())return 2;
        if(!AspiSelect() || !AspiInquiry(0)){CloseAspi();return 2;}
        fprintf(stderr,"ASPI address is explicit; %s is only a label. Confirm this is RetroCD.\n",argv[1]);
        if(!Prompt("Confirm the selected virtual CD-ROM target (do not use a physical drive).")){
            CloseAspi();return 2;
        }
    }else{
        device[4]=(char)toupper((unsigned char)argv[1][0]);
        h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
        if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    }
    useQpc=QueryPerformanceFrequency(&clockFreq) && clockFreq.QuadPart>0;
    printf("NT08F REAL drive=%s transport=%s clock=%s samples=%lu\n",
           argv[1],aspi?"ASPI":"SPT",useQpc?"QPC":"GetTickCount",n);
    puts("SAMPLE,series,index,LBA,ms");
    if(reset){
        if(!Prompt("Mount the non-DPM reference ISO, with default speed."))goto done;
        if(!Media(h,&extent,&isoPvd) || !Range(extent,start,&count) ||
           !ModeSpeed(h,0x0B40UL) ||
           !RandomSeries(h,"iso-before",start,count,n,&before))goto done;
        if(!Prompt("Unmount ISO and mount the real MDS/MDX with DPM."))goto done;
    }else if(waitMount && !Prompt("Mount real MDS/MDX with DPM."))goto done;
    if(!Media(h,&extent,&pvd) || !Range(extent,start,&count) || !ModeSpeed(h,0x0B40UL))goto done;
    printf("RANGE start=%lu count=%lu\n",start,count);
    if(!RandomSeries(h,"dpm-default",start,count,n,&normal))goto done;
    changed=1;
    if(!SetSpeed(h,1411UL) || !RandomSeries(h,"dpm-1411",start,count,n,&slow) ||
       !SetSpeed(h,705UL) || !RandomSeries(h,"dpm-705",start,count,n,&slower))goto done;
    if(normal.hash!=slow.hash || normal.hash!=slower.hash){
        puts("Data changed between speed settings FAIL");goto done;
    }
    if(!SetSpeed(h,0xFFFFUL) || !OtherSeries(h,start,count,n))goto done;
    changed=0;
    if(normal.mean<20.0){puts("No clear DPM timing in selected range.");goto done;}
    if(reset){
        changed=1;
        if(!SetSpeed(h,705UL))goto done;
        if(!Prompt("Unmount DPM image and mount EXACTLY the original reference ISO. Do not set speed."))goto done;
        if(!Media(h,&extent,&pvd) || pvd!=isoPvd || !Range(extent,start,&count)){
            puts("ISO reference identity or range mismatch.");goto done;
        }
        /* Read default speed without setting it: this tests media-change reset. */
        if(!ModeSpeed(h,0x0B40UL) ||
           !RandomSeries(h,"iso-after",start,count,n,&after))goto done;
        if(before.hash!=after.hash ||
           !ResetLatencyOk(before.mean,after.mean,normal.mean)){
            puts("ISO data or timing reset check FAIL (or noisy baseline).");goto done;
        }
        changed=0;puts("ISO reset PASS (same PVD/data, default speed, timing baseline)");
    }
    ok=1;
done:
    if(changed && !SetSpeed(h,0xFFFFUL))ok=0;
    if(aspi)CloseAspi();else CloseHandle(h);
    puts(ok?(reset?"NT08F REAL DPM/ISO RESET PASS":"NT08F REAL DPM PASS"):
                    "NT08F REAL DPM FAIL (check media/range and log)");
    return ok?0:1;
usage:
    puts("Usage: NT08F_DPM_TEST E: --real-dpm [--samples 8..1000] [--start LBA] [--count N]");
    puts("       [--wait-mount] [--reset-iso (requires --count)] [--aspi H:T:L]");
    puts("       NT08F_DPM_TEST --aspi-info | --list-aspi | --aspi-probe H:T:L");
    return 2;
}

static int AspiProbe(const char *address)
{
    ULONG extent,pvd;
    int ok;
    if(!Address(address)){puts("Usage: NT08F_DPM_TEST --aspi-probe H:T:L");return 2;}
    if(!OpenAspi())return 2;
    useQpc=QueryPerformanceFrequency(&clockFreq) && clockFreq.QuadPart>0;
    ok=AspiSelect() && AspiInquiry(0) && Media(INVALID_HANDLE_VALUE,&extent,&pvd);
    CloseAspi();puts(ok?"ASPI PROBE PASS":"ASPI PROBE FAIL");return ok?0:1;
}
