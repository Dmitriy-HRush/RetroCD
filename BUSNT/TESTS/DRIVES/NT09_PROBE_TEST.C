/* Portable C89 checks of the actual miniport probe/control and port-table parser.
 * Minimal SRB mock; no Windows/ScsiPort execution is implied. */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#ifdef _MSC_VER
#include <windows.h>
#else
typedef unsigned char UCHAR,*PUCHAR,BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned int ULONG,*PULONG;
typedef void VOID,*PVOID;
#define TRUE 1
#define FALSE 0
#endif
#define SRB_FUNCTION_EXECUTE_SCSI 0
#define SRB_FUNCTION_IO_CONTROL 2
#define SRB_FUNCTION_SHUTDOWN 7
#define SRB_FUNCTION_FLUSH 8
#define SRB_STATUS_SUCCESS 1
#define SRB_STATUS_ERROR 4
#define SRB_STATUS_INVALID_REQUEST 6
#define SRB_STATUS_NO_DEVICE 8
#define SRB_STATUS_DATA_OVERRUN 0x12
#define SRB_STATUS_AUTOSENSE_VALID 0x80
#define SRB_FLAGS_DISABLE_AUTOSENSE 0x20
#define SCSISTAT_CHECK_CONDITION 2

typedef struct _TEST_SRB {
    UCHAR Function,PathId,TargetId,Lun,CdbLength,Cdb[16],SrbStatus,ScsiStatus,SenseInfoBufferLength;
    ULONG DataTransferLength,SrbFlags;
    PVOID DataBuffer,SenseInfoBuffer;
} TEST_SRB,*PSCSI_REQUEST_BLOCK;
#include "../../../GENERAL/SCSI_BYTES.H"
#include "../../../GENERAL/RCDDISC.H"
#include "../../../GENERAL/SCSI_REPLIES.H"
#include "../../../GENERAL/SCSI_BOUNDS.H"
#include "../../../GENERAL/MMC_MODE.H"
#include "../../../GENERAL/MMC_COMMANDS.H"
#define RCD_SENSE_ZERO(b,n) memset(b,0,n)
#include "../../../GENERAL/BUS_SENSE_FORMAT.H"
static VOID RcdNtCopy(PVOID p,const UCHAR *s,ULONG n){memcpy(p,s,n);}
/* Mock only SRB wrapper; production uses same bounded-copy policy. */
static VOID RcdNtReply(PSCSI_REQUEST_BLOCK s,const UCHAR *p,ULONG size,ULONG alloc)
{
    ULONG n=RcdScsiReplyLength(size,s->DataTransferLength,alloc);
    if(n && !s->DataBuffer){s->SrbStatus=SRB_STATUS_INVALID_REQUEST;s->DataTransferLength=0;return;}
    if(n)memcpy(s->DataBuffer,p,n);
    s->SrbStatus=n<s->DataTransferLength?SRB_STATUS_DATA_OVERRUN:SRB_STATUS_SUCCESS;
    s->DataTransferLength=n;
}
#include "../../DRIVES/TARGET_PROBE.H"
#include "../../DRIVES/SCSI_INVENTORY.H"
#include "../../DRIVES/LETTER_POLICY.H"
static unsigned count;
#define CHECK(x) do { ++count; if(!(x)){printf("FAIL line %d\n",__LINE__);return 0;} } while(0)
static TEST_SRB s;
static UCHAR data[68],sense[20];
static RCD09_CONTROL c;
static void Cdb(UCHAR op,UCHAR len,ULONG n)
{
    memset(&s,0,sizeof(s));memset(data,0xCC,sizeof(data));memset(sense,0xCC,sizeof(sense));
    s.TargetId=RCD09_TARGET;s.CdbLength=len;s.Cdb[0]=op;
    s.DataBuffer=data+1;s.DataTransferLength=n;s.SenseInfoBuffer=sense+1;s.SenseInfoBufferLength=18;
}
static void Cmd(ULONG op)
{
    Cdb(0,0,sizeof(c));s.Function=SRB_FUNCTION_IO_CONTROL;s.TargetId=0;
    memset(&c,0,sizeof(c));c.HeaderLength=28;c.Length=20;c.Version=RCD09_VERSION;
    memcpy(c.Signature,RCD09_SIGNATURE,8);c.ReturnCode=RCD09_PENDING;c.ControlCode=op;
    s.DataBuffer=&c;
}
static int Probe(void)
{
    RCD09_PROBE a,b;
    memset(&a,0xCC,sizeof(a));memset(&b,0,sizeof(b));Rcd09Boot(&a);
    CHECK(a.Enabled==1 && !a.InquiryEnabled && !a.InquiryDisabled && !a.Commands && !a.Key && !a.Asc);
    Cdb(0x12,6,36);s.Cdb[4]=36;
    CHECK(Rcd09OwnsSrb(&s));s.TargetId=0;CHECK(!Rcd09OwnsSrb(&s));
    s.TargetId=1;s.Lun=1;CHECK(!Rcd09OwnsSrb(&s));s.Lun=0;s.PathId=1;CHECK(!Rcd09OwnsSrb(&s));s.PathId=0;
    Cmd(RCD09_QUERY);s.DataTransferLength=sizeof(c)-1;Rcd09Control(&a,&s);
    CHECK(a.Enabled && s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(RCD09_QUERY);c.Signature[0]='X';Rcd09Control(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(RCD09_QUERY);c.Version=1;Rcd09Control(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(RCD09_QUERY);c.Length=21;Rcd09Control(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(RCD09_QUERY);c.HeaderLength=27;Rcd09Control(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(99);Rcd09Control(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cmd(RCD09_QUERY);CHECK(Rcd09OwnsSrb(&s));Rcd09Control(&a,&s);
    CHECK(a.Enabled && !b.Enabled && c.ReturnCode==RCD09_ACK && c.Enabled==1 && !c.InquiryDisabled);
    Cdb(0x12,6,36);s.Cdb[4]=36;Rcd09Target(&a,&s);
    CHECK(s.SrbStatus==SRB_STATUS_SUCCESS && s.DataTransferLength==36 && data[1]==5 && data[2]==0x80);
    CHECK(!memcmp(data+9,RCD09_PROBE_ID,24) && data[0]==0xCC && data[37]==0xCC);
    Cdb(0x12,6,36);s.Cdb[4]=5;Rcd09Target(&a,&s);
    CHECK(s.SrbStatus==SRB_STATUS_DATA_OVERRUN && s.DataTransferLength==5 && data[6]==0xCC);
    Cdb(0x12,6,36);s.Cdb[1]=1;s.Cdb[4]=36;Rcd09Target(&a,&s);
    CHECK(s.SrbStatus==(SRB_STATUS_ERROR|SRB_STATUS_AUTOSENSE_VALID) && sense[13]==0x24);
    Cdb(0,6,0);Rcd09Target(&a,&s);
    CHECK(s.ScsiStatus==2 && (s.SrbStatus&0x80) && sense[3]==2 && sense[13]==0x3A && !a.Key);
    CHECK(sense[0]==0xCC && sense[19]==0xCC);
    Cdb(0x28,10,64);s.SrbFlags=SRB_FLAGS_DISABLE_AUTOSENSE;Rcd09Target(&a,&s);
    CHECK(a.Key==2 && a.Asc==0x3A && s.SrbStatus==SRB_STATUS_ERROR && data[1]==0xCC);
    Cdb(3,6,18);s.Cdb[4]=18;Rcd09Target(&a,&s);
    CHECK(data[3]==2 && data[13]==0x3A && !a.Key && !b.Key);
    Cdb(3,6,18);s.Cdb[4]=18;Rcd09Target(&a,&s);CHECK(!data[3] && !data[13]);
    Cdb(0x1A,6,64);s.Cdb[2]=0x3F;s.Cdb[4]=64;Rcd09Target(&a,&s);
    CHECK(s.DataTransferLength==32 && data[13]==0x2A && data[33]==0xCC);
    Cdb(0x5A,10,64);s.Cdb[2]=0x2A;s.Cdb[8]=64;Rcd09Target(&a,&s);
    CHECK(s.DataTransferLength==36 && data[17]==0x2A && data[37]==0xCC);
    Cdb(0x46,10,8);s.Cdb[8]=8;Rcd09Target(&a,&s);CHECK(s.DataTransferLength==8 && data[8]==8);
    Cdb(0x4E,10,0);Rcd09Target(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_SUCCESS);
    Cdb(0x1B,6,0);s.Cdb[4]=2;Rcd09Target(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_SUCCESS);
    Cdb(0xE0,6,0);Rcd09Target(&a,&s);CHECK(sense[13]==0x20);
    Cmd(RCD09_QUERY);Rcd09Control(&a,&s);CHECK(c.InquiryEnabled==3 && c.Commands>3);
    Cmd(RCD09_DISABLE);Rcd09Control(&a,&s);CHECK(a.Enabled && s.SrbStatus==SRB_STATUS_INVALID_REQUEST && c.ReturnCode==RCD09_PENDING);
    Cmd(RCD09_ENABLE);Rcd09Control(&a,&s);CHECK(a.Enabled && s.SrbStatus==SRB_STATUS_INVALID_REQUEST);
    Cdb(0x12,6,36);s.Cdb[4]=36;Rcd09Target(&a,&s);CHECK(s.SrbStatus==SRB_STATUS_SUCCESS && !a.InquiryDisabled);
    Cmd(RCD09_QUERY);Rcd09Control(&a,&s);CHECK(c.Enabled==1 && c.InquiryEnabled==4 && !b.Enabled);
    return 1;
}
static int InventoryTest(void)
{
    UCHAR p[108];RCD09_INVENTORY inv;
    memset(p,0,sizeof(p));p[0]=1;p[4]=2;p[5]=7;p[8]=12;
    p[12+3]=1;p[12+4]=36;p[12+8]=60;p[12+12]=5;
    memcpy(p+12+20,RCD09_PRIMARY_ID,24);
    p[60+1]=1;p[60+4]=36;p[60+12]=5;
    memcpy(p+60+20,RCD09_PROBE_ID,24);
    CHECK(Rcd09Inventory(p,sizeof(p),&inv,NULL) && inv.Primary==1 && inv.PrimaryClaimed==1 && inv.Probe==1 && inv.ProbeClaimed==0);
    p[63]=1;CHECK(Rcd09Inventory(p,sizeof(p),&inv,NULL) && inv.ProbeClaimed==1);
    memcpy(p+60+20,RCD09_SECOND_ID,24);
    CHECK(Rcd09Inventory(p,sizeof(p),&inv,NULL) && inv.Probe==1 && inv.ProbeClaimed==1);
    CHECK(!Rcd09Inventory(p,107,&inv,NULL));p[68]=60;
    CHECK(!Rcd09Inventory(p,sizeof(p),&inv,NULL));p[68]=0;p[20]=13;
    CHECK(!Rcd09Inventory(p,sizeof(p),&inv,NULL));p[20]=60;p[16]=255;
    CHECK(!Rcd09Inventory(p,sizeof(p),&inv,NULL));p[16]=36;p[32]='X';
    CHECK(Rcd09Inventory(p,sizeof(p),&inv,NULL) && !inv.Primary);
    return 1;
}
static int LetterPolicyTest(void)
{
    CHECK(Rcd09LetterAllowed(1,0,0,0,0,0,0));
    CHECK(!Rcd09LetterAllowed(1,1,0,0,1,0,0));
    CHECK(!Rcd09LetterAllowed(1,0,1,0,0,0,0));
    CHECK(!Rcd09LetterAllowed(1,0,0,0,0,0,1));
    CHECK(Rcd09LetterAllowed(0,1,1,1,1,1,1));
    CHECK(!Rcd09LetterAllowed(0,1,1,0,1,1,1));
    CHECK(!Rcd09LetterAllowed(0,1,1,1,0,1,1));
    CHECK(!Rcd09LetterAllowed(0,1,1,1,1,0,1));
    CHECK(!Rcd09LetterAllowed(0,1,0,1,1,1,1));
    CHECK(!Rcd09LetterAllowed(0,1,1,1,1,1,2));
    return 1;
}
int main(void)
{
    if(!Probe() || !InventoryTest() || !LetterPolicyTest())return 1;
    printf("NT09 PROBE/INVENTORY/LETTER POLICY PASS (%u checks)\n",count);return 0;
}
