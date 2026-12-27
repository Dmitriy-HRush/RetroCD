/* Shared NT4 x86 SPT wire layout and single-command transport.
 * NT08f keeps its historical strict-length/retry wrapper. */
#ifndef RCD_TEST_SPT_H
#define RCD_TEST_SPT_H
#ifndef RCD_TEST_BUFFER_BYTES
#define RCD_TEST_BUFFER_BYTES 2048
#endif
#define RCD_TEST_SPT_IOCTL CTL_CODE(0x00000004,0x0401,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
typedef struct _SPT {
    USHORT Length;UCHAR ScsiStatus,PathId,TargetId,Lun,CdbLength,SenseInfoLength,DataIn;
    ULONG DataTransferLength,TimeOutValue,DataBufferOffset,SenseInfoOffset;UCHAR Cdb[16];
} SPT;
typedef struct _PACKET { SPT Spt;UCHAR Sense[32];UCHAR Data[RCD_TEST_BUFFER_BYTES]; } PACKET;
static PACKET p;
typedef char RcdSptSize[(sizeof(SPT)==44)?1:-1];
typedef char RcdSptSenseOffset[(offsetof(PACKET,Sense)==44)?1:-1];
static ULONG sptGot,sptError;
static int sptIo;
static void Init(int cdb,ULONG bytes)
{
    memset(&p,0,sizeof(p));p.Spt.Length=sizeof(p.Spt);p.Spt.CdbLength=(UCHAR)cdb;
    p.Spt.SenseInfoLength=sizeof(p.Sense);p.Spt.DataIn=bytes?1:2;
    p.Spt.DataTransferLength=bytes;p.Spt.TimeOutValue=30;
    p.Spt.DataBufferOffset=offsetof(PACKET,Data);p.Spt.SenseInfoOffset=offsetof(PACKET,Sense);
}
/* One IOCTL, retaining the native reported length and status.
 * The DataOut payload must be included in the input buffer. */
static int SptExchange(HANDLE h,ULONG bytes)
{
    ULONG size,inSize;
    sptGot=0;sptError=0;sptIo=0;
    if(bytes>sizeof(p.Data) || p.Spt.CdbLength>16 || !p.Spt.CdbLength ||
       p.Spt.DataIn>2 || (bytes && p.Spt.DataIn==2))return 0;
    size=offsetof(PACKET,Data)+bytes;
    inSize=(bytes && !p.Spt.DataIn)?size:sizeof(p.Spt);
    sptIo=DeviceIoControl(h,RCD_TEST_SPT_IOCTL,&p,inSize,&p,size,&sptGot,NULL);
    if(!sptIo)sptError=GetLastError();
    return sptIo && sptGot>=sizeof(p.Spt) && !p.Spt.ScsiStatus;
}
static int SendSpt(HANDLE h,ULONG bytes,int retryUa)
{
    ULONG got=0,size=offsetof(PACKET,Data)+bytes,attempt;BOOL io=FALSE;
    SPT original=p.Spt;
    for(attempt=0;attempt<(retryUa?2UL:1UL);++attempt){
        p.Spt=original;memset(p.Sense,0,sizeof(p.Sense));
        SptExchange(h,bytes);io=sptIo;got=sptGot;
        if(!io || !p.Spt.ScsiStatus || (p.Sense[2]&15)!=6)break;
    }
    if(!io){printf("SPT %02X failed: %lu\n",(unsigned)p.Spt.Cdb[0],sptError);return 0;}
    if(p.Spt.ScsiStatus){printf("SPT %02X status=%02X sense=%02X/%02X/%02X\n",
        (unsigned)p.Spt.Cdb[0],(unsigned)p.Spt.ScsiStatus,(unsigned)(p.Sense[2]&15),
        (unsigned)p.Sense[12],(unsigned)p.Sense[13]);return 0;}
    return p.Spt.DataTransferLength==bytes && got>=(bytes?size:sizeof(p.Spt));
}
#endif
