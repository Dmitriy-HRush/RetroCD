/* MDS v2 absolute maps store the beginning of recorded pregap,
 * unlike CUE/CCD/NRG's already normalized INDEX01. */
#ifndef RCD_TOC_ADDRESS_H
#define RCD_TOC_ADDRESS_H
static unsigned long RcdTocIndex01Lba(unsigned long start,
                                     unsigned long pregap,int storedStart)
{
    if(!storedStart)return start;
    if(pregap>0xFFFFFFFFUL-start)return 0xFFFFFFFFUL;
    return start+pregap;
}
#endif
