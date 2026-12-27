/* Shared Win9x block-only MODE SELECT(6) policy, C89. */
#ifndef RCD_MODE_BLOCK_SELECT_H
#define RCD_MODE_BLOCK_SELECT_H
/* Return ASC, or zero on success. Caller checks media and list bounds first. */
static unsigned int RcdModeBlockSelect6(unsigned char flags,
    const unsigned char *p, unsigned long len, int rawAvailable,
    unsigned long *bytes)
{
    unsigned long n;
    if (!(flags & 0x10) || (flags & 1)) return 0x24;
    if (!p || len < 12) return 0x1A;
    if (len != 12 || p[3] != 8 || flags != 0x10 ||
        p[0] || p[1] || p[2] || p[4] || p[5] || p[6] || p[7] || p[8])
        return 0x26;
    n = ((unsigned long)p[9] << 16) | ((unsigned long)p[10] << 8) | p[11];
    if (n != 2048UL && (n != 2352UL || !rawAvailable)) return 0x26;
    *bytes = n;
    return 0;
}
#endif
