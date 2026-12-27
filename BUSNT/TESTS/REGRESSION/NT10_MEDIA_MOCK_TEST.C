/* Test the production NT CLI close/selection helpers without Windows. */
#include <stdio.h>
#include <assert.h>
typedef unsigned long DWORD;
typedef int HANDLE;
typedef struct { int Operation; } RCD04_REQUEST;
typedef struct { int Mounted; } RCD04_REPLY;
#define RCD04_STATUS 0
#define RCD04_UNMOUNT 2
#define RCD_LETTER_AUTO 0xffffffffUL
#include "../../../CONTROL/NT_POOL_POLICY.H"
static int mounted, statusRC, closeRC, stillMounted, queries, closes, failTarget=-1;
static unsigned long active;
static int RcdNtExchange(HANDLE h,RCD04_REQUEST *q,RCD04_REPLY *r,const char *image)
{
    assert(h==42 && !image);
    if(q->Operation==RCD04_STATUS){++queries;r->Mounted=mounted;return statusRC;}
    assert(q->Operation==RCD04_UNMOUNT);
    ++closes;r->Mounted=stillMounted;
    return closeRC;
}
static int RcdPoolStatus(DWORD target,RCD04_REPLY *r)
{
    ++queries;
    if((int)target==failTarget)return 0;
    r->Mounted=(active & (1UL<<target))!=0;
    return 1;
}
#include "../../../CONTROL/NT_CLI_MEDIA.H"

int main(void)
{
    RCD04_REQUEST q;
    RCD04_REPLY r;
    int wasMounted, slots[26], i;
    DWORD letter;
    q.Operation=RCD04_UNMOUNT;
    assert(!RcdNtUnmountOnControl(42,&q,&r,&wasMounted));
    assert(!wasMounted && queries==1 && closes==1);
    mounted=1;
    assert(!RcdNtUnmountOnControl(42,&q,&r,&wasMounted));
    assert(wasMounted && queries==2 && closes==2);
    statusRC=3;
    assert(RcdNtUnmountOnControl(42,&q,&r,&wasMounted)==3 && closes==2);
    statusRC=0;mounted=0;closeRC=3;
    assert(RcdNtUnmountOnControl(42,&q,&r,&wasMounted)==3 && closes==3);
    closeRC=0;
    assert(!RcdNtUnmountOnControl(42,&q,&r,&wasMounted) && closes==4);
    stillMounted=1;
    assert(RcdNtUnmountOnControl(42,&q,&r,&wasMounted)==3 && closes==5);
    stillMounted=0;
    for(i=0;i<26;++i)slots[i]=-1;
    assert(!RcdNtSelectMounted(slots,&letter) && letter==RCD_LETTER_AUTO);
    slots[4]=3;slots[6]=0;slots[8]=2;
    assert(!RcdNtSelectMounted(slots,&letter) && letter==RCD_LETTER_AUTO);
    active=1;assert(!RcdNtSelectMounted(slots,&letter) && letter==6);
    active|=8;assert(!RcdNtSelectMounted(slots,&letter) && letter==4);
    failTarget=2;
    assert(RcdNtSelectMounted(slots,&letter)==3 && letter==RCD_LETTER_AUTO);
    failTarget=3;active=0;
    assert(RcdNtSelectMounted(slots,&letter)==3 && letter==RCD_LETTER_AUTO);
    /* Exercise remaining included policy helpers too. */
    assert(RcdPoolFirstFree(1UL<<4)==5);
    assert(RcdPoolLastVisible(slots)==8);
    assert(RcdPoolFirstHidden(slots,4)==0);
    puts("NT10 NT MEDIA MOCK PASS");
    return 0;
}
