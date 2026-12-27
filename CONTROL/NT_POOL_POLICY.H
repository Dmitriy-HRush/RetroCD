#ifndef RCD_NT_POOL_POLICY_H
#define RCD_NT_POOL_POLICY_H
/* The shared CLI sorts by letter, not target allocation order.
 * Return -1 when no eligible letter/slot remains. */
static int RcdPoolFirstFree(unsigned long occupied)
{
    int i;for(i=4;i<26;++i)if(!(occupied&(1UL<<i)))return i;return -1;
}
static int RcdPoolFirstHidden(const int *letterAtSlot,unsigned int slots)
{
    unsigned int i;for(i=0;i<slots;++i)if(letterAtSlot[i]<0)return (int)i;return -1;
}
static int RcdPoolLastVisible(const int *slotAtLetter)
{
    int i;for(i=25;i>=0;--i)if(slotAtLetter[i]>=0)return i;return -1;
}
static int RcdPoolFirstMounted(const int *slotAtLetter,unsigned long mounted)
{
    int i;for(i=0;i<26;++i)if(slotAtLetter[i]>=0 && (mounted&(1UL<<slotAtLetter[i])))return i;return -1;
}
#endif
