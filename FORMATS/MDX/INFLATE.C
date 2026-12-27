#include "INFLATE.H"
#include "../../THIRD_PARTY/puff.h"

int RcdMdxInflateRaw(const RCD_MDX_U8 *src, RCD_MDX_U32 srcBytes,
                     RCD_MDX_U8 *dst, RCD_MDX_U32 dstBytes)
{
    unsigned long sourceLen = (unsigned long)srcBytes;
    unsigned long destLen = (unsigned long)dstBytes;
    if (!src || !dst || !srcBytes || !dstBytes ||
        puff(dst, &destLen, src, &sourceLen) != 0)
        return 0;
    return sourceLen == (unsigned long)srcBytes &&
           destLen == (unsigned long)dstBytes;
}

int RcdMdxInitInflate(void)
{
    static const RCD_MDX_U8 fixedA[3]={0x73,0x04,0x00};
    RCD_MDX_U8 decoded=0;
    return RcdMdxInflateRaw(fixedA,sizeof(fixedA),&decoded,1) && decoded=='A';
}

int RcdMdxInflateZlib(const RCD_MDX_U8 *src, RCD_MDX_U32 srcBytes,
                      RCD_MDX_U8 *dst, RCD_MDX_U32 dstBytes)
{
    RCD_MDX_U32 expected, actual, a = 1, b = 0, i, end, pad;
    if (!src || srcBytes < 7 || (src[0] & 15) != 8 ||
        (src[0] >> 4) > 7 || (src[1] & 0x20) != 0 ||
        (((unsigned int)src[0] * 256U + src[1]) % 31U) != 0)
        return 0;
    /* AES blocks zero-pad the compressed zlib record to 16 bytes.
     * The Adler32 trailer comes before 0..15 zero padding bytes. */
    for (pad = 0; pad < 16 && pad <= srcBytes - 6; ++pad) {
        end = srcBytes - pad;
        if (pad && src[end] != 0)
            break;
        if (!RcdMdxInflateRaw(src + 2, end - 6, dst, dstBytes))
            continue;
        expected = ((RCD_MDX_U32)src[end - 4] << 24) |
                   ((RCD_MDX_U32)src[end - 3] << 16) |
                   ((RCD_MDX_U32)src[end - 2] << 8) |
                   (RCD_MDX_U32)src[end - 1];
        a = 1;
        b = 0;
        for (i = 0; i < dstBytes; ++i) {
            a = (a + dst[i]) % 65521U;
            b = (b + a) % 65521U;
        }
        actual = (b << 16) | a;
        if (actual == expected)
            return 1;
    }
    return 0;
}
