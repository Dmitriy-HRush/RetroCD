#ifndef RCDSUB96_CORE_H
#define RCDSUB96_CORE_H

/* Pure C89, no OS, CRT imports, allocation or I/O.
 * Interleaved: 96 symbols with bit 7=P, bit 6=Q, ... bit 0=W.
 * Deinterleaved: eight consecutive 12-byte channels, MSB first. */
static void RcdSub96GetChannel(const unsigned char *src,
                               unsigned channel,unsigned char *out)
{
    unsigned i,j;
    unsigned mask=0x80U>>channel; /* caller supplies 0..7 */
    for(i=0;i<12U;++i){
        unsigned v=0;
        for(j=0;j<8U;++j)
            v=(v<<1)|((src[i*8U+j]&mask)!=0);
        out[i]=(unsigned char)v;
    }
}

/* Supports distinct buffers and in-place conversion. No source repair. */
static void RcdSub96Deinterleave(const unsigned char *src,unsigned char *out)
{
    unsigned char tmp[96];
    unsigned i;
    for(i=0;i<8U;++i)RcdSub96GetChannel(src,i,tmp+i*12U);
    for(i=0;i<96U;++i)out[i]=tmp[i];
}

static int RcdSubQCrcValid(const unsigned char *q)
{
    unsigned long crc=0;
    unsigned i,bit;
    for(i=0;i<10U;++i){
        crc^=(unsigned long)q[i]<<8;
        for(bit=0;bit<8U;++bit)
            crc=(crc&0x8000UL)?((crc<<1)^0x1021UL)&0xffffUL:
                               (crc<<1)&0xffffUL;
    }
    return (crc^0xffffUL)==(((unsigned long)q[10]<<8)|q[11]);
}

static int RcdSubBcd(unsigned char value)
{
    if ((value & 15U) > 9U || ((value >> 4) & 15U) > 9U)
        return -1;
    return ((value >> 4) & 15U) * 10 + (value & 15U);
}

#define RCD_SUB_Q_VALID       1
#define RCD_SUB_Q_BAD_CRC     2
#define RCD_SUB_Q_BAD_TIME    3
#define RCD_SUB_Q_OTHER       4

static int RcdSubQApplyEx(unsigned char *reply, const unsigned char *sub96,
                          unsigned long expectedLba, int msf)
{
    const unsigned char *q = sub96 + 12;
    unsigned long absolute, relative;
    int m, s, f, rm, rs, rf, track, index;

    if (!RcdSubQCrcValid(q)) return RCD_SUB_Q_BAD_CRC;
    track = RcdSubBcd(q[1]);
    index = RcdSubBcd(q[2]);
    /* ADR1 Q uses packed BCD, whereas MMC reply fields are binary.
     * Lead-out AA and track 00 remain outside current-position policy. */
    if ((q[0] & 0x0FU) != 1 || track < 1 || index < 0)
        return RCD_SUB_Q_OTHER;
    m = RcdSubBcd(q[7]);
    s = RcdSubBcd(q[8]);
    f = RcdSubBcd(q[9]);
    if (m < 0 || s < 0 || f < 0 || s >= 60 || f >= 75)
        return RCD_SUB_Q_BAD_TIME;
    absolute = ((unsigned long)m * 60UL + (unsigned long)s) * 75UL +
               (unsigned long)f;
    if (absolute < 150UL || absolute - 150UL != expectedLba)
        return RCD_SUB_Q_BAD_TIME;

    reply[5] = (unsigned char)((q[0] >> 4) | ((q[0] & 15U) << 4));
    reply[6] = (unsigned char)track;
    reply[7] = (unsigned char)index;

    rm = RcdSubBcd(q[3]);
    rs = RcdSubBcd(q[4]);
    rf = RcdSubBcd(q[5]);
    /* INDEX 00 may use countdown/negative relative timing. In that case
     * keep the conservative synthetic position, but report INDEX 00. */
    if (index != 0 && rm >= 0 && rs >= 0 && rf >= 0 &&
        rs < 60 && rf < 75) {
        relative = ((unsigned long)rm * 60UL + (unsigned long)rs) * 75UL +
                   (unsigned long)rf;
        if (msf) {
            reply[12] = 0;
            reply[13] = (unsigned char)rm;
            reply[14] = (unsigned char)rs;
            reply[15] = (unsigned char)rf;
        } else {
            reply[12] = (unsigned char)(relative >> 24);
            reply[13] = (unsigned char)(relative >> 16);
            reply[14] = (unsigned char)(relative >> 8);
            reply[15] = (unsigned char)relative;
        }
    }
    return RCD_SUB_Q_VALID;
}

/* The dev2 boolean API is preserved for existing host tests and clients. */
static int RcdSubQApply(unsigned char *reply, const unsigned char *sub96,
                        unsigned long expectedLba, int msf)
{
    return RcdSubQApplyEx(reply, sub96, expectedLba, msf) == RCD_SUB_Q_VALID;
}

#endif
