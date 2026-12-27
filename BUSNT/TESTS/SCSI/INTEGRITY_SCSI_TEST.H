/* Included after existing SPT helpers. Test only mounted fixture DATA. */
#include "INTEGRITY_FIXTURE.H"
static int IntegrityRead(HANDLE h,FILE *f,ULONG lba,ULONG count,
                         int command,ULONG unit,int bad,ULONG failed)
{
    ULONG i,attempt,got=0,size,bytes=count*unit,information;
    BOOL io=FALSE;
    int pass;
    /* Read source before sending the command; never infer expected bytes
       from a failed response. */
    for(i=0;i<count;++i){
        if(fseek(f,(long)((lba+i)*RCD08_FIXTURE_STRIDE),SEEK_SET) ||
           fread(sourceSector,1,RCD08_FIXTURE_STRIDE,f)!=RCD08_FIXTURE_STRIDE)
            return 0;
        memcpy(expected+i*unit,sourceSector+(unit==2048?16:0),unit);
    }
    size=offsetof(RCD_TEST_PACKET,Data)+bytes;
    for(attempt=0;attempt<2;++attempt){
        Prepare(lba,count,RCD08_RAW_TYPE_MODE1,0);
        packet.Spt.DataTransferLength=bytes;
        if(command!=0xBE){
            memset(packet.Spt.Cdb,0,sizeof(packet.Spt.Cdb));
            packet.Spt.CdbLength=(UCHAR)(command==0x28?10:12);
            packet.Spt.Cdb[0]=(UCHAR)command;
            RcdPutBe32(packet.Spt.Cdb+2,lba);
            if(command==0x28)RcdPutBe16(packet.Spt.Cdb+7,(USHORT)count);
            else RcdPutBe32(packet.Spt.Cdb+6,count);
        }
        got=0;
        io=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                           &packet,size,&got,NULL);
        if(!io){printf("SPT IOCTL failed: %lu\n",GetLastError());break;}
        if(!packet.Spt.ScsiStatus || (packet.Sense[2]&15)!=6)break;
    }
    information=RcdGetBe32(packet.Sense+3);
    if(bad)
        pass=io && got>=offsetof(RCD_TEST_PACKET,Sense)+14 &&
             packet.Spt.ScsiStatus==2 && packet.Spt.DataTransferLength==0 &&
             packet.Sense[0]==0xf0 && (packet.Sense[2]&15)==3 &&
             packet.Sense[12]==0x11 && packet.Sense[13]==0 && information==failed;
    else pass=io && !packet.Spt.ScsiStatus &&
              packet.Spt.DataTransferLength==bytes && got>=size &&
              !memcmp(expected,packet.Data,bytes);
    printf("%02X LBA=%lu count=%lu unit=%lu status=%02X sense=%02X/%02X/%02X valid=%u info=%lu bytes=%lu returned=%lu %s\n",
           command,lba,count,unit,(unsigned)packet.Spt.ScsiStatus,
           (unsigned)(packet.Sense[2]&15),(unsigned)packet.Sense[12],
           (unsigned)packet.Sense[13],(unsigned)((packet.Sense[0]>>7)&1),
           information,packet.Spt.DataTransferLength,got,pass?"PASS":"FAIL");
    return pass;
}
static int IntegrityTest(const char *drive,const char *path,int damaged,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    FILE *f;
    int ok=1,selected=0;
    unsigned i;
    static const ULONG badLbas[]={RCD08_FIXTURE_DATA,RCD08_FIXTURE_EDC,RCD08_FIXTURE_LATE};
    static const ULONG eccLbas[]={RCD08_FIXTURE_P,RCD08_FIXTURE_Q};
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) || drive[1]!=':')return 2;
    f=fopen(path,"rb");if(!f){perror(path);return 2;}
    if(fseek(f,0,SEEK_END) || ftell(f)!=(long)(RCD08_FIXTURE_SECTORS*RCD08_FIXTURE_STRIDE) ||
       fseek(f,(long)(RCD08_FIXTURE_GOOD*RCD08_FIXTURE_STRIDE+16),SEEK_SET) ||
       fread(sourceSector,1,36,f)!=36 ||
       memcmp(sourceSector,"NT08 ordinary integrity fixture",30) ||
       sourceSector[32]!=RCD08_FIXTURE_GOOD){
        puts("Not the generated NT08 fixture.");fclose(f);return 2;
    }
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());fclose(f);return 2;}
    if(waitMount){
        puts("Mount the matching generated CUE in another window, then press Enter.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);fclose(f);return 2;}
    }
    /* Abort before negative probes if the fixture identity is not proven. */
    if(!CheckBlockCapacity(h,2048UL) ||
       !IntegrityRead(h,f,RCD08_FIXTURE_GOOD,1,0x28,2048,0,0)){
        puts("Fixture or initial 2048 block mode mismatch.");
        CloseHandle(h);fclose(f);return 1;
    }
    ok=IntegrityRead(h,f,RCD08_FIXTURE_GOOD,1,0xBE,2352,0,0) && ok;
    for(i=0;i<sizeof(badLbas)/sizeof(badLbas[0]);++i){
        ok=IntegrityRead(h,f,badLbas[i],1,0x28,2048,damaged,badLbas[i]) && ok;
        ok=IntegrityRead(h,f,badLbas[i],1,0xBE,2352,damaged,badLbas[i]) && ok;
    }
    for(i=0;i<sizeof(eccLbas)/sizeof(eccLbas[0]);++i){
        ok=IntegrityRead(h,f,eccLbas[i],1,0x28,2048,0,0) && ok;
        ok=IntegrityRead(h,f,eccLbas[i],1,0xBE,2352,damaged,eccLbas[i]) && ok;
    }
    ok=IntegrityRead(h,f,40,4,0x28,2048,damaged,41) && ok;
    ok=IntegrityRead(h,f,48,10,0xA8,2048,damaged,56) && ok;
    ok=IntegrityRead(h,f,48,10,0xBE,2352,damaged,56) && ok;
    ok=IntegrityRead(h,f,57,1,0x28,2048,0,0) && ok;
    /* Test both raw block CDB paths; always attempt restore after select. */
    selected=SelectBlock(h,2352UL,0);
    if(selected && CheckBlockCapacity(h,2352UL)){
        ok=IntegrityRead(h,f,42,3,0x28,2352,damaged,43) && ok;
        ok=IntegrityRead(h,f,48,10,0xA8,2352,damaged,56) && ok;
    }else ok=0;
    if(!SelectBlock(h,2048UL,0) || !CheckBlockCapacity(h,2048UL))ok=0;
    else ok=IntegrityRead(h,f,57,1,0x28,2048,0,0) && ok;
    CloseHandle(h);fclose(f);
    puts(ok?"NT08 INTEGRITY SCSI PASS":"NT08 INTEGRITY SCSI FAIL");
    return ok?0:1;
}
