/* NT08e.6: force a CHECK CONDITION without an autosense buffer, then
 * retrieve and clear the pending fixed-format sense with REQUEST SENSE.
 * Included after INTEGRITY_SCSI_TEST.H and ERROR_MAP_SCSI_TEST.H. */
static int ExplicitSenseFetch(HANDLE h,int pending)
{
    ULONG got=0,size=offsetof(RCD_TEST_PACKET,Data)+18;
    ULONG information;
    BOOL io;
    int pass;
    memset(&packet,0,sizeof(packet));
    packet.Spt.Length=sizeof(packet.Spt);
    packet.Spt.CdbLength=6;
    packet.Spt.SenseInfoLength=0;
    packet.Spt.DataIn=1;
    packet.Spt.DataTransferLength=18;
    packet.Spt.TimeOutValue=30;
    packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
    packet.Spt.SenseInfoOffset=0;
    packet.Spt.Cdb[0]=0x03;
    packet.Spt.Cdb[4]=18;
    io=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                       &packet,size,&got,NULL);
    information=RcdGetBe32(packet.Data+3);
    if(pending)
        pass=io && !packet.Spt.ScsiStatus &&
             packet.Spt.DataTransferLength==18 && got>=size &&
             packet.Data[0]==0xf0 && (packet.Data[2]&15)==3 &&
             packet.Data[12]==0x11 && packet.Data[13]==0 &&
             information==41;
    else
        pass=io && !packet.Spt.ScsiStatus &&
             packet.Spt.DataTransferLength==18 && got>=size &&
             packet.Data[0]==0x70 && (packet.Data[2]&15)==0 &&
             packet.Data[12]==0 && packet.Data[13]==0 &&
             information==0;
    printf("REQUEST SENSE %s io=%d status=%02X sense=%02X/%02X/%02X "
           "valid=%u info=%lu bytes=%lu returned=%lu %s\n",
           pending?"pending":"cleared",io!=0,(unsigned)packet.Spt.ScsiStatus,
           (unsigned)(packet.Data[2]&15),(unsigned)packet.Data[12],
           (unsigned)packet.Data[13],(unsigned)((packet.Data[0]>>7)&1),
           information,packet.Spt.DataTransferLength,got,pass?"PASS":"FAIL");
    return pass;
}

static int ExplicitSenseTransport(HANDLE h)
{
    ULONG got=0,size=offsetof(RCD_TEST_PACKET,Data)+2048;
    ULONG error=ERROR_SUCCESS;
    BOOL io;
    int pass;
    memset(&packet,0,sizeof(packet));
    packet.Spt.Length=sizeof(packet.Spt);
    packet.Spt.CdbLength=10;
    packet.Spt.SenseInfoLength=0; /* request SRB_FLAGS_DISABLE_AUTOSENSE */
    packet.Spt.DataIn=1;
    packet.Spt.DataTransferLength=2048;
    packet.Spt.TimeOutValue=30;
    packet.Spt.DataBufferOffset=offsetof(RCD_TEST_PACKET,Data);
    packet.Spt.SenseInfoOffset=0;
    packet.Spt.Cdb[0]=0x28;
    RcdPutBe32(packet.Spt.Cdb+2,41);
    RcdPutBe16(packet.Spt.Cdb+7,1);
    io=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&packet,sizeof(packet.Spt),
                       &packet,size,&got,NULL);
    if(!io)error=GetLastError();
    /* NT4 completes an SPT command that returns CHECK CONDITION as a failed
     * DeviceIoControl when autosense is disabled.  In that case METHOD_BUFFERED
     * does not copy the updated SPT header back, so ScsiStatus and transfer
     * length still contain their input values and got is zero.  ERROR_IO_DEVICE
     * plus the following exact REQUEST SENSE is the observable result. */
    pass=(io && packet.Spt.ScsiStatus==2 &&
          packet.Spt.SenseInfoLength==0 &&
          packet.Spt.DataTransferLength==0 &&
          got>=sizeof(packet.Spt)) ||
         (!io && error==ERROR_IO_DEVICE && got==0);
    printf("READ(10) no-autosense LBA=41 io=%d status=%02X "
           "senseLength=%u bytes=%lu returned=%lu error=%lu %s\n",
           io!=0,(unsigned)packet.Spt.ScsiStatus,
           (unsigned)packet.Spt.SenseInfoLength,
           packet.Spt.DataTransferLength,got,error,pass?"PASS":"FAIL");
    if(!pass)return 0;
    if(!ExplicitSenseFetch(h,1))return 0;
    return ExplicitSenseFetch(h,0);
}

static int ExplicitSenseTest(const char *drive,const char *path,int waitMount)
{
    char device[]="\\\\.\\E:";
    HANDLE h;
    FILE *f;
    int ok;
    if(strlen(drive)!=2 || !isalpha((unsigned char)drive[0]) ||
       drive[1]!=':')return 2;
    f=fopen(path,"rb");if(!f){perror(path);return 2;}
    if(fseek(f,0,SEEK_END) || ftell(f)!=128L*2352L ||
       fseek(f,40L*2352L+16,SEEK_SET) ||
       fread(sourceSector,1,36,f)!=36 ||
       memcmp(sourceSector,"NT08 ERROR MAP FIXTURE V1",
              sizeof("NT08 ERROR MAP FIXTURE V1")-1) ||
       sourceSector[32]!=40 || sourceSector[33] ||
       sourceSector[34] || sourceSector[35]){
        puts("Use the clean generated M1DATA.MDF reference.");
        fclose(f);return 2;
    }
    device[4]=(char)toupper((unsigned char)drive[0]);
    h=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,
                  FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){
        printf("Open %s failed: %lu\n",device,GetLastError());
        fclose(f);return 2;
    }
    if(waitMount){
        puts("Mount generated M1BAD.MDS in another console, then press Enter.");
        fflush(stdout);
        if(getchar()==EOF){CloseHandle(h);fclose(f);return 2;}
    }
    /* Consume the normal media-change UNIT ATTENTION before deliberately
     * creating the mapped medium error whose sense must remain pending. */
    ok=CheckBlockCapacity(h,2048UL);
    if(ok)ok=ExplicitSenseTransport(h);
    if(ok)ok=IntegrityRead(h,f,40,1,0x28,2048,0,0);
    CloseHandle(h);fclose(f);
    puts(ok?"NT08 EXPLICIT REQUEST SENSE PASS":
            "NT08 EXPLICIT REQUEST SENSE FAIL");
    return ok?0:1;
}
