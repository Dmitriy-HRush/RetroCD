#ifndef RCDCCD_MODE2A_CORE_H
#define RCDCCD_MODE2A_CORE_H

/* DEV24: Win98 CCD-only MMC MODE SENSE(10), capabilities page 2Ah.
 * This is the measured 34-byte response of DT 3.47 to the exact CDB
 * 5A 08 2A 00 00 00 00 00 32 00, recorded for the user's CCD drive.
 * It is a controlled compatibility experiment, not a declaration that
 * every advertised capability is implemented by the RetroCD backend.
 * Keep this encoder separate from the regular MODE SENSE path. */
static unsigned long
RcdCcdMode2aEncode(unsigned char *Out, unsigned long Capacity)
{
    static const unsigned char kCcdMode2a[] = {
        0x00,0x20,0x00,0x00,0x00,0x00,0x00,0x00,
        0x2A,0x18,0x3F,0x00,0x75,0x7F,0x29,0x00,
        0x16,0x00,0x01,0x00,0x02,0x00,0x16,0x00,
        0x00,0x18,0x00,0x00,0x00,0x00,0x00,0x01,
        0x00,0x00
    };
    unsigned long i;

    if (Out == 0 || Capacity < sizeof(kCcdMode2a))
        return 0;
    for (i = 0; i < sizeof(kCcdMode2a); ++i)
        Out[i] = kCcdMode2a[i];
    return sizeof(kCcdMode2a);
}

/* Current/default compatibility template stays unchanged. PC1 must not
 * advertise writable capability bits; its page code/length stay intact. */
static unsigned long
RcdCcdMode2aEncodePc(unsigned char *Out, unsigned long Capacity, unsigned char Pc)
{
    unsigned long n=RcdCcdMode2aEncode(Out,Capacity),i;
    if (Pc==0x40)
        for(i=10;i<n;++i)Out[i]=0;
    return n;
}

#endif
