/* Independent reference encoder for tests only. Caller owns raw and inverse. */
#ifndef RCD08_INTEGRITY_REFERENCE_H
#define RCD08_INTEGRITY_REFERENCE_H
static unsigned char Gf2(unsigned char x)
{
    return (unsigned char)((x<<1)^((x&128U)?0x11dU:0U));
}
static unsigned long RefEdc(const unsigned char *p,unsigned n)
{
    unsigned long c=0;
    unsigned j;
    while(n--){
        c^=*p++;
        for(j=0;j<8;++j)c=(c>>1)^((c&1UL)?0xd8018001UL:0UL);
    }
    return c;
}
static void Put32(unsigned char *p,unsigned long v)
{
    unsigned i;
    for(i=0;i<4;++i)p[i]=(unsigned char)(v>>(i*8));
}
/* Forward encoder: generate parity, rather than check stored equalities.
 * XA header zeroing is done on the frame temporarily, then restored. */
static void RefEcc(unsigned major,unsigned minor,unsigned mult,
                   unsigned inc,unsigned char *out)
{
    unsigned m,j,k,n=major*minor;
    unsigned char a,b,x;
    for(m=0;m<major;++m){
        k=(m/2)*mult+m%2;a=b=0;
        for(j=0;j<minor;++j){
            x=raw[12+k];k=(k+inc)%n;
            a=Gf2((unsigned char)(a^x));b^=x;
        }
        a=inverse[Gf2(a)^b];out[m]=a;out[m+major]=a^b;
    }
}
static void RefInit(void)
{
    unsigned i;
    for(i=0;i<256;++i)inverse[Gf2((unsigned char)i)^i]=(unsigned char)i;
}
static void RefSeal(int xa)
{
    unsigned char hdr[4];
    if(xa)Put32(raw+2072,RefEdc(raw+16,2056));
    else Put32(raw+2064,RefEdc(raw,2064));
    memcpy(hdr,raw+12,4);if(xa)memset(raw+12,0,4);
    RefEcc(86,24,2,86,raw+2076);RefEcc(52,43,86,88,raw+2248);
    memcpy(raw+12,hdr,4);
}
#endif
