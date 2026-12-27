/* Independent golden Q frames and exhaustive single-bit packing checks. */
#include <stdio.h>
#include <string.h>
#include "../SECTOR/SUB96.H"
static unsigned checks,failures;
static unsigned char raw[96],sub[96],expected[96],reply[16],before[16];
static const unsigned char q10[12]={1,0x10,0,0,0,0x16,0,0x15,0x33,0x34,0x84,0x19};
static const unsigned char q25[12]={1,0x25,0,0,0,0x16,0,0x45,0x15,0x24,0xe7,0x68};
static const unsigned char q99[12]={1,0x99,0x12,0,1,2,0,0,4,0,0xc1,0xdf};
static const unsigned char invalid[6][12]={
    {1,0x0a,1,0,1,2,0,0,4,0,0xf5,0x16},
    {1,0x99,0x1a,0,1,2,0,0,4,0,0xdf,5},
    {1,0,1,0,1,2,0,0,4,0,0x1a,0x8e},
    {1,0xaa,1,0,1,2,0,0,4,0,0xed,0x58},
    {2,0x99,0x12,0,1,2,0,0,4,0,0x70,0x10},
    {1,0x99,0x12,0,1,2,0,0,0x60,0,6,0x31}
};
static void check(int ok,const char *label)
{
    ++checks;if(!ok){++failures;printf("FAIL %s\n",label);}
}
static void load(const unsigned char *q)
{
    memset(sub,0,sizeof(sub));memcpy(sub+12,q,12);
    memset(reply,0x5a,sizeof(reply));memcpy(before,reply,16);
}
int main(void)
{
    unsigned i,c;
    for(i=0;i<96U;++i)for(c=0;c<8U;++c){
        memset(raw,0,96);memset(expected,0,96);
        raw[i]=(unsigned char)(0x80U>>c);
        expected[c*12U+i/8U]=(unsigned char)(0x80U>>(i%8U));
        RcdSub96Deinterleave(raw,sub);
        check(!memcmp(sub,expected,96),"single bit P-W transpose");
        RcdSub96Deinterleave(raw,raw);
        check(!memcmp(raw,expected,96),"in-place transpose");
    }
    load(q10);
    check(RcdSubQApplyEx(reply,sub,(15UL*60+33)*75+34-150,1)==RCD_SUB_Q_VALID &&
          reply[6]==10 && reply[7]==0 && !memcmp(reply+12,before+12,4),
          "recorded track 10 INDEX00");
    load(q25);
    check(RcdSubQApply(reply,sub,(45UL*60+15)*75+24-150,0) &&
          reply[6]==25 && reply[7]==0 && !memcmp(reply+12,before+12,4),
          "recorded track 25 INDEX00");
    load(q99);
    check(RcdSubQApplyEx(reply,sub,150,1)==RCD_SUB_Q_VALID &&
          reply[5]==0x10 && reply[6]==99 && reply[7]==12 &&
          reply[12]==0 && reply[13]==0 && reply[14]==1 && reply[15]==2 &&
          !memcmp(reply,before,5) && !memcmp(reply+8,before+8,4),
          "track 99 index 12 MSF and preserved header/absolute");
    load(q99);
    check(RcdSubQApplyEx(reply,sub,150,0)==RCD_SUB_Q_VALID &&
          reply[12]==0 && reply[13]==0 && reply[14]==0 && reply[15]==77,
          "binary relative LBA");
    /* Assemble interleaved Q with all non-Q bits set. */
    for(i=0;i<96U;++i)
        raw[i]=(unsigned char)(0xbfU|((q99[i/8U]&(0x80U>>(i%8U)))?0x40U:0));
    RcdSub96Deinterleave(raw,sub);
    check(!memcmp(sub+12,q99,12) && RcdSubQCrcValid(sub+12),"interleaved Q");
    check(RcdSubQApply(reply,sub,150,0) && reply[6]==99 && reply[7]==12,
          "converted Q applied");
    load(q99);sub[12+10]^=1;
    check(RcdSubQApplyEx(reply,sub,150,0)==RCD_SUB_Q_BAD_CRC &&
          !memcmp(reply,before,16),"CRC fallback unchanged");
    load(q99);
    check(RcdSubQApplyEx(reply,sub,151,0)==RCD_SUB_Q_BAD_TIME &&
          !memcmp(reply,before,16),"address mismatch fallback unchanged");
    for(i=0;i<6U;++i){
        load(invalid[i]);
        check(RcdSubQCrcValid(sub+12),"invalid field fixture has valid CRC");
        check(RcdSubQApplyEx(reply,sub,150,0)==(i==5?RCD_SUB_Q_BAD_TIME:RCD_SUB_Q_OTHER) &&
              !memcmp(reply,before,16),"invalid field fallback unchanged");
    }
    printf("SUB96 checks=%u failures=%u\n",checks,failures);
    return failures?1:0;
}
