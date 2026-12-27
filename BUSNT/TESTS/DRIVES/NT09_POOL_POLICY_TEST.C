/* Portable C89 checks for the production NT pool selectors. */
#include <stdio.h>
#include "../../../CONTROL/NT_POOL_POLICY.H"
#define CHECK(c) do { if(!(c)){printf("FAIL line %d\n",__LINE__);return 1;} ++checks; } while(0)
int main(void)
{
    int letters[26],slots[4],i,checks=0;
    for(i=0;i<26;++i)letters[i]=-1;
    for(i=0;i<4;++i)slots[i]=-1;
    CHECK(RcdPoolFirstFree(0)==4);
    CHECK(RcdPoolFirstFree((1UL<<4)|(1UL<<5))==6);
    CHECK(RcdPoolFirstFree(0x03FFFFFFUL)==-1);
    CHECK(RcdPoolFirstHidden(slots,4)==0);
    CHECK(RcdPoolLastVisible(letters)==-1);
    CHECK(RcdPoolFirstMounted(letters,15)==-1);
    slots[0]=10;letters[10]=0;slots[1]=7;letters[7]=1;
    slots[2]=4;letters[4]=2;slots[3]=9;letters[9]=3;
    CHECK(RcdPoolFirstHidden(slots,4)==-1);
    CHECK(RcdPoolLastVisible(letters)==10);
    CHECK(RcdPoolFirstMounted(letters,15)==4);
    CHECK(RcdPoolFirstMounted(letters,3)==7);
    CHECK(RcdPoolFirstMounted(letters,1)==10);
    CHECK(RcdPoolFirstMounted(letters,0)==-1);
    slots[2]=-1;letters[4]=-1;
    CHECK(RcdPoolFirstHidden(slots,4)==2);
    CHECK(RcdPoolFirstMounted(letters,4)==-1);
    CHECK(RcdPoolLastVisible(letters)==10);
    printf("NT09 POOL SELECTORS PASS (%d checks)\n",checks);return 0;
}
