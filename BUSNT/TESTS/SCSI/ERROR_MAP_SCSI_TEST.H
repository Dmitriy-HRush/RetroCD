/* Included after INTEGRITY_SCSI_TEST.H. Uses its exact sense checks and
 * the common clean 128 x 2352 reference for all formats. */
static int ErrorMapProbe(HANDLE h,FILE *f,int raw,int damaged)
{
    static const struct { ULONG Lba,Count,Failed; } probes[]={
        {41,1,41},{56,1,56},{57,1,57}, /* exact listed sectors */
        {40,4,41},{48,11,56},{54,5,56},{57,2,57},
        {40,1,0},{42,1,0},{48,8,0},{58,2,0},{127,1,0}
    };
    unsigned i;
    int ok=1;
    for(i=0;i<sizeof(probes)/sizeof(probes[0]);++i){
        ULONG lba=probes[i].Lba,n=probes[i].Count,bad=probes[i].Failed;
        ok=IntegrityRead(h,f,lba,n,0x28,2048,damaged && bad,bad) && ok;
        ok=IntegrityRead(h,f,lba,n,0xA8,2048,damaged && bad,bad) && ok;
        if(raw)
            ok=IntegrityRead(h,f,lba,n,0xBE,2352,damaged && bad,bad) && ok;
    }
    if(raw){
        /* Test the same mapped spans in raw block mode, then always
         * restore the ordinary 2048-byte mode even if selection fails. */
        if(SelectBlock(h,2352UL,0) && CheckBlockCapacity(h,2352UL)){
            ok=IntegrityRead(h,f,40,4,0x28,2352,damaged,41) && ok;
            ok=IntegrityRead(h,f,48,11,0xA8,2352,damaged,56) && ok;
        }else ok=0;
        if(!SelectBlock(h,2048UL,0) || !CheckBlockCapacity(h,2048UL))ok=0;
    }
    return IntegrityRead(h,f,58,1,0x28,2048,0,0) && ok;
}
static int ErrorMapTest(const char *drive,const char *path,int raw,
                        int damaged,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    FILE *f;
    int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    f=fopen(path,"rb");if(!f){perror(path);return 2;}
    if(fseek(f,0,SEEK_END) || ftell(f)!=128L*2352L ||
       fseek(f,40L*2352L+16,SEEK_SET) ||
       fread(sourceSector,1,36,f)!=36 ||
       memcmp(sourceSector,"NT08 ERROR MAP FIXTURE V1",sizeof("NT08 ERROR MAP FIXTURE V1")-1) ||
       sourceSector[32]!=40 || sourceSector[33] || sourceSector[34] || sourceSector[35]){
        puts("Use the clean generated M1DATA.MDF reference.");fclose(f);return 2;
    }
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());fclose(f);return 2;}
    if(waitMount){
        puts("Mount matching generated MDS or MDX in another console, then press Enter.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);fclose(f);return 2;}
    }
    /* Prove the fixture identity before issuing any negative probes. */
    ok=CheckBlockCapacity(h,2048UL) &&
       IntegrityRead(h,f,40,1,0x28,2048,0,0);
    if(ok)ok=ErrorMapProbe(h,f,raw,damaged);
    else puts("Fixture or initial 2048 block mode mismatch.");
    CloseHandle(h);fclose(f);
    puts(ok?"NT08 ERROR MAP SCSI PASS":"NT08 ERROR MAP SCSI FAIL");
    return ok?0:1;
}
