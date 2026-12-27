#ifndef RCD_BUS_PROFILE_COUNT_H
#define RCD_BUS_PROFILE_COUNT_H
static ULONG RcdCcdProfileCountUsed(ULONG mask)
{
    ULONG n = 0;
    while (mask != 0) { mask &= mask - 1UL; ++n; }
    return n;
}

#endif
