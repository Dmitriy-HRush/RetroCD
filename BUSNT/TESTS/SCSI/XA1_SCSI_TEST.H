/* NT08e.7: one mounted XA Form 1 fixture, three independent read paths. */
static int Xa1Command(HANDLE h,FILE *f,int kind)
{
    ULONG i,attempt,got=0,size,bytes=kind==1?4UL*2048UL:4UL*2352UL;
    BOOL io=FALSE;int pass=1;
    for(i=0;i<4;++i){
        if(fseek(f,(long)((40UL+i)*2352UL),SEEK_SET) ||
           fread(sourceSector,1,2352,f)!=2352 ||
           Rcd08RawSectorType(sourceSector)!=RCD08_RAW_TYPE_XA1)return 0;
        memcpy(expected+i*(kind==1?2048UL:2352UL),
               sourceSector+(kind==1?24:0),kind==1?2048UL:2352UL);
    }
    for(attempt=0;attempt<2;++attempt){
        Prepare(40,4,RCD08_RAW_TYPE_XA1,kind==1);
        if(kind==2){
            memset(packet.Spt.Cdb,0,sizeof(packet.Spt.Cdb));
            packet.Spt.CdbLength=10;packet.Spt.Cdb[0]=0x28;
            RcdPutBe32(packet.Spt.Cdb+2,40);RcdPutBe16(packet.Spt.Cdb+7,4);
            packet.Spt.DataTransferLength=bytes;
        }
        size=offsetof(RCD_TEST_PACKET,Data)+bytes;got=0;
        io=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                           &packet,size,&got,NULL);
        if(!io || !packet.Spt.ScsiStatus || (packet.Sense[2]&15)!=6)break;
    }
    pass=io && !packet.Spt.ScsiStatus && packet.Spt.DataTransferLength==bytes &&
         got>=size && !memcmp(expected,packet.Data,bytes);
    printf("XA1 %s LBA=40 count=4 bytes=%lu status=%02X %s\n",
           kind==0?"READ CD":kind==1?"READ CD MSF":"READ(10) RAW BLOCK",
           bytes,(unsigned)packet.Spt.ScsiStatus,pass?"PASS":"FAIL");
    return pass;
}
static int Xa1Suite(const char *drive,const char *path,int waitMount)
{
    char device[]="\\\\.\\E:";HANDLE h;FILE *f;int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    f=fopen(path,"rb");if(!f){perror(path);return 2;}
    if(fseek(f,0,SEEK_END) || ftell(f)!=128L*2352L){
        puts("Use generated NT08_XA1.BIN.");fclose(f);return 2;
    }
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());fclose(f);return 2;}
    if(waitMount){
        puts("Mount generated NT08_XA1.CUE in another console, then press Enter.");
        fflush(stdout);if(getchar()==EOF){CloseHandle(h);fclose(f);return 2;}
    }
    /* Consume any medium-change UA in the retry-aware first read. */
    ok=Xa1Command(h,f,0);
    if(ok)ok=CheckBlockCapacity(h,2048UL);
    if(ok)ok=Xa1Command(h,f,1);
    if(ok)ok=SelectBlock(h,2352UL,0) && CheckBlockCapacity(h,2352UL);
    if(ok)ok=Xa1Command(h,f,2);
    if(!SelectBlock(h,2048UL,0) || !CheckBlockCapacity(h,2048UL))ok=0;
    CloseHandle(h);fclose(f);
    puts(ok?"NT08 XA FORM1 SCSI PASS":"NT08 XA FORM1 SCSI FAIL");
    return ok?0:1;
}
