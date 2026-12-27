/* NT06g.1-3: portable MDX packet / read core, synthetic memory-backed
 * image. No disk driver, no real descriptor crypto in this test. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string.h>
#include "../../FORMATS/MDX_CONTROL.H"
#include "../../../FORMATS/MDX/INFLATE.H"
#include "../../../FORMATS/MDX/IMAGE.C"
#include "../../../FORMATS/MDX/MOUNT_PACKET.C"
#include "../../../FORMATS/MDX/INFLATE.C"
#define RCD_PUFF_FAST_TABLE 1
#include "../../../THIRD_PARTY/PUFF.C"
#undef RCD_PUFF_FAST_TABLE

#define COUNT 18U
static union {
    RCD_MDX_MOUNT alignment;
    RCD_MDX_U8 bytes[RCD_MDX_MOUNT_HEAD_BYTES+COUNT*2U];
} packet;
static RCD_MDX_IMAGE image;
static RCD_MDX_GROUP groups[COUNT];
static RCD_MDX_U8 backing[COUNT*2144U+1024U],cache[32768],packed[32768];
static RCD_MDX_U8 output[COUNT*2048U],scratch[8*2144U];
static unsigned checks,failures,reads;
static void Check(int ok,const char *label)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",label);}
}
static int ReadMem(void *context,RCD_MDX_U32 off,RCD_MDX_U8 *dst,RCD_MDX_U32 bytes)
{
    (void)context;++reads;
    if(off>sizeof(backing) || bytes>sizeof(backing)-off)return 0;
    memcpy(dst,backing+off,bytes);return 1;
}
static RCD_MDX_MOUNT *Init(unsigned stride,unsigned compressed)
{
    RCD_MDX_MOUNT *p=(RCD_MDX_MOUNT*)packet.bytes;
    memset(&packet,0,sizeof(packet));memset(backing,0,sizeof(backing));
    p->Signature=RCD_MDX_MOUNT_SIGNATURE;p->Version=RCD_MDX_MOUNT_VERSION;
    p->TotalBytes=RCD_MDX_MOUNT_HEAD_BYTES+(compressed?COUNT*2U:0);
    p->ImageBytes=sizeof(backing);p->BaseOffset=64;p->SectorCount=COUNT;
    p->RawSectorBytes=stride;p->GroupSectors=1;p->GroupCount=COUNT;
    p->TableOffset=compressed?4096:0;
    strcpy(p->AnsiPath,"C:\\DISC.MDX");p->WidePath[0]='C';
    return p;
}
static int Valid(RCD_MDX_MOUNT *p)
{
    return Rcd06MdxWireShape(p,p->TotalBytes) &&
           RcdMdxValidateMount(p,p->TotalBytes,&image,groups,COUNT)==RCD_MDX_OK;
}
int main(void)
{
    RCD_MDX_MOUNT *p;
    unsigned i,j;
    p=Init(2048,0);
    for(i=0;i<COUNT;++i)memset(backing+64+i*2048U,i,2048);
    Check(Valid(p),"flat mount");
    Check(RcdMdxReadFlatBlocks(&image,0,COUNT,output,NULL,ReadMem)==RCD_MDX_OK,"flat batch");
    for(i=0;i<COUNT;++i)Check(output[i*2048U]==i,"flat data");
    p=Init(2144,0);
    for(i=0;i<COUNT;++i){
        memset(backing+64+i*2144U,i,2048);
        memset(backing+64+i*2144U+2048,255,96);
    }
    Check(Valid(p),"2144 mount");
    Check(RcdMdxReadStride2144Blocks(&image,0,8,output,scratch,sizeof(scratch),NULL,ReadMem)==RCD_MDX_OK,"2144 batch");
    for(i=0;i<8;++i)Check(output[i*2048U]==i && output[i*2048U+2047]==i,"exclude SUB");
    p=Init(2048,1);
    /* First group stored, remainder RLE. Exercise repeated cached reads. */
    memset(backing+64,0x33,2048);
    for(i=1;i<COUNT;++i){p->Table[i*2]=(RCD_MDX_U8)i;p->Table[i*2+1]=0x80;}
    Check(Valid(p),"compressed table");
    RcdMdxSetBuffers(&image,cache,packed);
    reads=0;
    for(i=0;i<COUNT;++i){
        for(j=0;j<2;++j){
            Check(RcdMdxReadSector(&image,i,output,NULL,ReadMem,RcdMdxInflateRaw)==RCD_MDX_OK,"group read");
            Check(output[0]==(i?i:0x33) && output[2047]==(i?i:0x33),"group data");
        }
    }
    Check(reads==1,"cache and RLE avoid file reads");
    /* Raw DEFLATE stored block of four bytes: final BTYPE=00, LEN/NLEN. */
    {static const RCD_MDX_U8 raw[]={1,4,0,251,255,1,2,3,4};
     Check(RcdMdxInflateRaw(raw,sizeof(raw),output,4),"raw inflate");
     Check(output[0]==1 && output[3]==4,"inflate payload");
     Check(!RcdMdxInflateRaw(raw,sizeof(raw)-1,output,4),"truncated inflate");}
    Check(!Rcd06MdxWireShape(p,RCD_MDX_MOUNT_HEAD_BYTES-1),"short header");
    p->Target=1;Check(!Valid(p),"wrong target");p->Target=0;
    p->GroupCount=RCD_MDX_MOUNT_MAX_GROUPS+1;Check(!Valid(p),"group cap");p->GroupCount=COUNT;
    p->Table[1]=0x81;Check(!Valid(p),"invalid RLE");p->Table[1]=0;
    p->TableOffset=65;Check(!Valid(p),"stored group outside payload");
    printf("Comparisons: %u; failures: %u\n",checks,failures);
    if(failures){puts("NT06G MDX SINGLE CHECK FAIL");return 1;}
    puts("NT06G MDX SINGLE CHECK PASS");return 0;
}
