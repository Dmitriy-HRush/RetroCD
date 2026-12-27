/* Portable C89 completion contract regression, no driver or I/O. */
#include <stdio.h>
#include "../../SCSI/READ_RESULT.H"
static unsigned cases,fails;
static void check(int ok,const char *label)
{
    ++cases;if(!ok){++fails;printf("FAIL %s\n",label);}
}
static int medium(unsigned long kind,unsigned long status,unsigned long bytes,
                  unsigned long lba,unsigned long first,unsigned long length,
                  unsigned long unit)
{
    return Rcd08MediumResultValid(kind,status,bytes,lba,first,length,unit);
}
int main(void)
{
    unsigned long unit,i;
    check(Rcd08ResultMatches(7,9,7,9,0),"matching request");
    check(!Rcd08ResultMatches(7,9,8,9,0),"wrong ID");
    check(!Rcd08ResultMatches(7,9,7,8,0),"old generation");
    check(!Rcd08ResultMatches(7,9,7,9,2),"non-passive worker");
    for(unit=2048;unit<=2352;unit+=304){
        for(i=0;i<8;++i)
            check(medium(1,RCD08_MEDIA_STATUS,0,100+i,100,8*unit,unit),"in-range failed LBA");
        check(!medium(1,RCD08_MEDIA_STATUS,0,99,100,8*unit,unit),"before start");
        check(!medium(1,RCD08_MEDIA_STATUS,0,108,100,8*unit,unit),"after end");
        check(!medium(0,RCD08_MEDIA_STATUS,0,100,100,unit,unit),"host CRC without media flag");
        check(!medium(2,RCD08_MEDIA_STATUS,0,100,100,unit,unit),"unknown flag");
        check(!medium(1,0,0,100,100,unit,unit),"success not error");
        check(!medium(1,0xC0000185UL,0,100,100,unit,unit),"host I/O error");
        check(!medium(1,RCD08_MEDIA_STATUS,unit,100,100,unit,unit),"partial bytes not error result");
        check(!medium(1,RCD08_MEDIA_STATUS,0,100,100,0,unit),"empty request");
        check(!medium(1,RCD08_MEDIA_STATUS,0,100,100,unit+1,unit),"unaligned request");
        check(medium(1,RCD08_MEDIA_STATUS,0,0,0,unit,unit),"LBA zero");
        check(medium(1,RCD08_MEDIA_STATUS,0,0xffffffffUL,0xffffffffUL,unit,unit),"last DWORD LBA");
        check(!medium(1,RCD08_MEDIA_STATUS,0,0,0xffffffffUL,unit,unit),"no wrapped LBA");
    }
    check(!medium(1,RCD08_MEDIA_STATUS,0,0,0,96,96),"SUB is not DATA");
    check(!medium(1,RCD08_MEDIA_STATUS,0,0,0,0,0),"zero unit");
    printf("NT08 READ RESULT comparisons=%u failures=%u\n",cases,fails);
    return fails?1:0;
}
