/* NT08g.2: portable VC5/C89 command/ISO bounds and Win9x copy regression.
 * No device or image access. Native builds use explicit 32-bit scalars. */
#include <stdio.h>
#include <string.h>
#ifdef _MSC_VER
#include <windows.h>
#else
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned int ULONG, *PULONG;
typedef void VOID, *PVOID;
#define TRUE 1
#define FALSE 0
#endif
#include "../../../GENERAL/BUS_PVD_VALIDATE.H"
#include "../../../GENERAL/SCSI_BOUNDS.H"
#include "../../../GENERAL/READ_CD_MSF.H"
#include "../../../GENERAL/SCSI_BYTES.H"
#include "../../../GENERAL/SCSI_REPLIES.H"
#include "MMC_READ_PROBE.H"

static unsigned long cases, failures;
static void Check(int ok, const char *why)
{
    ++cases;
    if (!ok) {
        if (failures < 20) printf("FAIL %s\n", why);
        ++failures;
    }
}

/* Use the real Win9x reply copy adapter without a kernel SRB. */
#define RCD_SRB_STATUS_OFFSET 0
#define RCD_SRB_SCSI_STATUS_OFFSET 1
#define RCD_SRB_SENSE_LEN_OFFSET 2
#define RCD_SRB_SENSE_BUFFER_OFFSET 8
#define RCD_SRB_STATUS_SUCCESS 1
#define RCD_SRB_STATUS_ERROR 4
#define RCD_SRB_AUTOSENSE_VALID 0x80
#define RCD_SCSI_STATUS_GOOD 0
#define RCD_SCSI_STATUS_CHECK 2
typedef union _MOCK_SRB { UCHAR b[32]; void *align; } MOCK_SRB;
static UCHAR destination[80];
static ULONG hostLength;
static PVOID RcdSrbDataBuffer(PVOID Srb) { (void)Srb; return destination+1; }
static ULONG RcdSrbDataLength(PVOID Srb) { (void)Srb; return hostLength; }
static VOID RcdSetSrbDataLength(PVOID Srb,ULONG n) { (void)Srb; hostLength=n; }
static VOID RcdRememberUnitSenseEx(ULONG t,UCHAR k,UCHAR a,UCHAR q,BOOLEAN v,ULONG l)
{ (void)t;(void)k;(void)a;(void)q;(void)v;(void)l; }
#define RCD_SENSE_ZERO(b,n) memset(b,0,n)
#include "../../../GENERAL/BUS_SENSE_FORMAT.H"
#ifndef RtlCopyMemory
#define RtlCopyMemory(d,s,n) memcpy(d,s,n)
#endif
#include "../../../GENERAL/BUS_SENSE.H"

static void Geometry(ULONG pvd,ULONG bytes,int good,ULONG expected)
{
    ULONG n=0xA5A5A5A5UL;
    Check(!!RcdIsoPvdExtent(pvd,bytes,&n)==good,"ISO acceptance");
    Check(n==(good?expected:0xA5A5A5A5UL),"ISO extent/output guard");
}
static void Copy(ULONG size,ULONG host,ULONG allocation)
{
    MOCK_SRB s;
    UCHAR source[64];
    ULONG n=0,i;
    memset(&s,0,sizeof(s));memset(source,0xC3,sizeof(source));
    memset(destination,0xA5,sizeof(destination));hostLength=host;
    while(n<size && n<host && n<allocation)++n;
    Check(RcdScsiReplyLength(size,host,allocation)==n,"shared allocation");
    Check(RcdCopyScsiData(&s,source,size,allocation)==n &&
          hostLength==n && s.b[0]==1 && s.b[1]==0,"Win9x copy/count/status");
    Check(destination[0]==0xA5,"prefix guard");
    for(i=0;i<sizeof(destination)-1;++i)
        Check(destination[i+1]==(i<n?0xC3:0xA5),"copy/suffix guard");
}
static void Commands(void)
{
    UCHAR c[16],reply[24];
    ULONG lba,blocks;
    memset(c,0,sizeof(c));c[0]=0x12;
    Check(RcdScsiInquiryValid(c,6),"standard inquiry");
    Check(!RcdScsiInquiryValid(c,5),"short inquiry");
    c[1]=1;Check(!RcdScsiInquiryValid(c,6),"EVPD");
    c[1]=2;Check(!RcdScsiInquiryValid(c,6),"CMDDT");
    c[1]=0;c[2]=1;Check(!RcdScsiInquiryValid(c,6),"inquiry page");
    c[2]=0;c[1]=0x20;Check(RcdScsiInquiryValid(c,6),"legacy LUN bits");
    memset(c,0,sizeof(c));c[0]=0x25;
    Check(RcdScsiCapacity10Valid(c,10),"capacity whole disc");
    Check(!RcdScsiCapacity10Valid(c,9),"short capacity");
    c[8]=1;Check(!RcdScsiCapacity10Valid(c,10),"PMI");
    c[8]=0;c[5]=1;Check(!RcdScsiCapacity10Valid(c,10),"nonzero LBA");
    Check(RcdScsiConfigurationValid(10) && !RcdScsiConfigurationValid(9),"configuration length");
    memset(reply,0xA5,sizeof(reply));
    Check(RcdBuildCdConfiguration(reply+1)==8 &&
          memcmp(reply+1,"\0\0\0\4\0\0\0\10",8)==0 &&
          reply[0]==0xA5 && reply[9]==0xA5,"configuration profile/guards");
    RcdBuildCapacity10(reply,30200,2048);
    Check(RcdGetBe32(reply)==30199 && RcdGetBe32(reply+4)==2048,"padded capacity");
    memset(reply,0xA5,sizeof(reply));
    Check(RcdBuildSingleTrackToc(reply+1,30200,FALSE,TRUE,TRUE)==20 &&
          RcdGetBe32(reply+17)==30200 && reply[15]==0xAA &&
          reply[0]==0xA5 && reply[21]==0xA5,"padded TOC/guards");
    memset(c,0,sizeof(c));c[0]=0xB9;c[9]=0x10;
    RcdLbaToMsf(30199,reply);memcpy(c+3,reply+1,3);
    RcdLbaToMsf(30200,reply);memcpy(c+6,reply+1,3);
    Check(RcdReadCdMsfDecode(c,12,30200,&lba,&blocks)==RCD_MSF_DATA_OK &&
          lba==30199 && blocks==1,"MSF last sector");
    RcdLbaToMsf(30201,reply);memcpy(c+6,reply+1,3);
    Check(RcdReadCdMsfDecode(c,12,30200,&lba,&blocks)==RCD_MSF_DATA_BAD_ADDRESS,
          "MSF crossing EOF");
}
static void ReadProbes(void)
{
    UCHAR c[16];
    ULONG lba,blocks;
    Check(RcdMmcReadProbe(c,8,0x1FFFFFUL,256)==6 &&
          c[1]==31 && c[2]==255 && c[3]==255 && c[4]==0,"READ6 max encoding");
    Check(!RcdMmcReadProbe(c,8,0,0) && !RcdMmcReadProbe(c,8,0,257) &&
          !RcdMmcReadProbe(c,8,0x200000UL,1),"READ6 reject truncation");
    Check(RcdMmcReadProbe(c,0x28,0xFFFFFFFFUL,65535)==10 &&
          RcdGetBe32(c+2)==0xFFFFFFFFUL && RcdGetBe16(c+7)==65535,"READ10 max");
    Check(!RcdMmcReadProbe(c,0x28,0,65536),"READ10 reject truncation");
    Check(RcdMmcReadProbe(c,0xA8,16,0xFFFFFFFFUL)==12 &&
          RcdGetBe32(c+6)==0xFFFFFFFFUL,"READ12 overflow probe");
    Check(RcdMmcReadProbe(c,0xBE,16,0x123456UL)==12 &&
          c[6]==0x12 && c[7]==0x34 && c[8]==0x56 && c[9]==0x10,"READ CD 24-bit count");
    Check(!RcdMmcReadProbe(c,0xBE,0,0x1000000UL),"READ CD reject truncation");
    Check(RcdMmcReadProbe(c,0xB9,449848UL,1)==12 &&
          c[6]==99 && c[7]==59 && c[8]==74 &&
          RcdReadCdMsfDecode(c,12,449849UL,&lba,&blocks)==RCD_MSF_DATA_OK &&
          lba==449848UL && blocks==1,"MSF last representable end");
    Check(!RcdMmcReadProbe(c,0xB9,449849UL,1) &&
          !RcdMmcReadProbe(c,0xB9,0xFFFFFFFFUL,1),"MSF reject address overflow");
    Check(RcdMmcReadProbe(c,0xB9,16,0)==12 &&
          RcdReadCdMsfDecode(c,12,128,&lba,&blocks)==RCD_MSF_DATA_OK &&
          lba==16 && blocks==0,"MSF zero interval");
    Check(RcdMmcReadProbe(c,0xA8,0xFFFFFFFFUL,0)==12 &&
          !RcdGetBe32(c+6),"READ12 zero with extreme LBA");
    Check(!RcdMmcReadProbe(c,0x2A,0,1),"no write CDB");
}
int main(void)
{
    static const ULONG lengths[]={0,1,4,8,18,24,28,36,64};
    unsigned i,j,k;
    if(sizeof(ULONG)!=4){puts("Wrong scalar widths");return 1;}
    Geometry(30184,30200UL*2048,1,30200);
    Geometry(30184,30184UL*2048,1,30184);
    Geometry(30184,30183UL*2048,1,30183);
    Geometry(30184,30182UL*2048,1,30182);
    Geometry(30184,30181UL*2048,0,0);
    Geometry(30184,30183UL*2048+2047,0,0);
    Geometry(30184,30200UL*2048+7,1,30200);
    Geometry(16,18UL*2048,0,0);
    Geometry(18,16UL*2048,0,0);
    Geometry(17,17UL*2048,1,17);
    Geometry(0xFFFFFFFFUL,0xFFFFFFFFUL,0,0);
    Geometry(2097151,0xFFFFFFFFUL,1,2097151);
    Check(!RcdIsoPvdExtent(18,18UL*2048,NULL),"null extent output");
    Check(RcdScsiRangeFits(30183,1,30200),"PVD last");
    Check(RcdScsiRangeFits(30184,16,30200),"whole padding");
    Check(RcdScsiRangeFits(30199,1,30200),"physical last");
    Check(!RcdScsiRangeFits(30199,2,30200),"cross end");
    Check(!RcdScsiRangeFits(30200,1,30200),"at end");
    Check(!RcdScsiRangeFits(1,0xFFFFFFFFUL,30200),"count wrap");
    Check(!RcdScsiRangeFits(0xFFFFFFFFUL,2,30200),"LBA wrap");
    Check(RcdScsiRangeFits(0xFFFFFFFEUL,1,0xFFFFFFFFUL),"max range");
    Check(!RcdScsiRangeFits(0,1,0),"empty extent");
    Commands();
    ReadProbes();
    for(i=0;i<sizeof(lengths)/sizeof(lengths[0]);++i)
        for(j=0;j<sizeof(lengths)/sizeof(lengths[0]);++j)
            for(k=0;k<sizeof(lengths)/sizeof(lengths[0]);++k)
                Copy(lengths[i],lengths[j],lengths[k]);
    printf("NT08G2 checks=%lu failures=%lu\n",cases,failures);
    puts(failures?"NT08G2 BOUNDS FAIL":"NT08G2 BOUNDS PASS");
    return failures?1:0;
}
