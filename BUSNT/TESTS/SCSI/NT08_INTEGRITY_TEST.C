/* Standalone C89 test of the existing checker, no device access.
 * Reference encoder uses bitwise EDC and GF inverse, not production tables. */
#include <stdio.h>
#include <string.h>
#include "../../../SECTOR/CD_INTEGRITY.H"
static unsigned long cases,failures;
static unsigned char raw[2448],saved[2448],inverse[256];
#include "INTEGRITY_REFERENCE.H"
static void Build(int xa,unsigned pattern)
{
    unsigned i,first=xa?24:16;
    memset(raw,0,sizeof(raw));memset(raw+1,255,10);
    raw[12]=0x12;raw[13]=0x34;raw[14]=0x56;raw[15]=(unsigned char)(xa?2:1);
    if(xa){raw[16]=3;raw[17]=7;raw[18]=8;raw[19]=1;memcpy(raw+20,raw+16,4);}
    for(i=0;i<2048;++i)
        raw[first+i]=(unsigned char)(pattern==0?0:pattern==1?255:
                      pattern==2?i:(i*73U+(i>>3)+pattern*29U));
    RefSeal(xa);memset(raw+2352,0xa5,96);
}
static void Check(int ok,const char *label,int xa,unsigned at)
{
    ++cases;
    if(!ok){if(failures<20)printf("FAIL %s xa=%d offset=%u\n",label,xa,at);++failures;}
}
static void Expect(int xa,int light,int full,const char *label,unsigned at)
{
    memcpy(saved,raw,sizeof(raw));
    Check(RcdCdCheckRaw2352Edc(raw,xa)==light,label,xa,at);
    Check(RcdCdCheckRaw2352(raw,xa)==full,label,xa,at);
    Check(!memcmp(saved,raw,sizeof(raw)),"checker must not modify frame",xa,at);
}
static void Flip(int xa,unsigned at,int light,int full,const char *label)
{
    raw[at]^=1;Expect(xa,light,full,label,at);raw[at]^=1;
}
int main(void)
{
    unsigned i,p,first,edc;
    int xa;
    RefInit();
    Check(RcdCdCheckRaw2352Edc(NULL,0)==RCD_CD_UNCHECKED &&
          RcdCdCheckRaw2352(NULL,1)==RCD_CD_UNCHECKED,"NULL",0,0);
    for(xa=0;xa<2;++xa){
        first=xa?24:16;edc=xa?2072:2064;
        for(p=0;p<8;++p){
            Build(xa,p);Expect(xa,RCD_CD_GOOD,RCD_CD_GOOD,"good",p);
            Flip(xa,first,RCD_CD_BAD_EDC,RCD_CD_BAD_EDC,"first payload");
            Flip(xa,first+2047,RCD_CD_BAD_EDC,RCD_CD_BAD_EDC,"last payload");
            Flip(xa,first+997,RCD_CD_BAD_EDC,RCD_CD_BAD_EDC,"middle payload");
            for(i=0;i<4;++i)Flip(xa,edc+i,RCD_CD_BAD_EDC,RCD_CD_BAD_EDC,"stored EDC");
            Flip(xa,2076,RCD_CD_GOOD,RCD_CD_BAD_ECC,"P parity only");
            Flip(xa,2351,RCD_CD_GOOD,RCD_CD_BAD_ECC,"Q parity only");
        }
        Build(xa,7);
        for(i=2076;i<2352;++i)Flip(xa,i,RCD_CD_GOOD,RCD_CD_BAD_ECC,"each parity byte");
        for(i=0;i<12;++i)Flip(xa,i,RCD_CD_UNCHECKED,RCD_CD_UNCHECKED,"sync");
        Expect(!xa,RCD_CD_UNCHECKED,RCD_CD_UNCHECKED,"wrong expected mode",15);
        raw[15]=0;Expect(xa,RCD_CD_UNCHECKED,RCD_CD_UNCHECKED,"invalid mode",15);
        Build(xa,7);Flip(xa,2352,RCD_CD_GOOD,RCD_CD_GOOD,"SUB excluded");
        Flip(xa,2447,RCD_CD_GOOD,RCD_CD_GOOD,"SUB tail excluded");
        if(xa){
            for(i=16;i<20;++i)Flip(xa,i,RCD_CD_UNCHECKED,RCD_CD_UNCHECKED,"XA duplicate");
            Flip(xa,12,RCD_CD_GOOD,RCD_CD_GOOD,"XA address outside EDC/ECC");
            raw[18]|=0x20;raw[22]|=0x20;
            Expect(xa,RCD_CD_UNCHECKED,RCD_CD_UNCHECKED,"XA Form2",18);
        }else{
            Flip(xa,12,RCD_CD_BAD_EDC,RCD_CD_BAD_EDC,"MODE1 address EDC");
            Flip(xa,2068,RCD_CD_GOOD,RCD_CD_BAD_ECC,"MODE1 reserved parity");
        }
    }
    /* Exercise EDC slice4 remainder lengths, independent of sector layout. */
    for(i=0;i<33;++i){
        memset(raw,0x6d,sizeof(raw));Put32(raw+64,RefEdc(raw+1,i));
        Check(RcdCdEdcMatches(raw,1,i,64),"EDC remainder",0,i);
        raw[64]^=1;Check(!RcdCdEdcMatches(raw,1,i,64),"EDC remainder mismatch",0,i);
    }
    printf("NT08 integrity comparisons: %lu; failures: %lu\n",cases,failures);
    if(failures){puts("NT08 INTEGRITY CHECK FAIL");return 1;}
    puts("NT08 INTEGRITY CHECK PASS");return 0;
}
