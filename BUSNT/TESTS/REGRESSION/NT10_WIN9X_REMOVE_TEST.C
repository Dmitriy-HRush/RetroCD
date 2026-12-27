#include <stdio.h>
#include <assert.h>
typedef unsigned long DWORD;
typedef int HANDLE;
#define RCD_MAX_UNITS 8
typedef struct { struct { int Active; } Units[RCD_MAX_UNITS]; } RCD_UNIT_TABLE;
static int queries, sleeps, removedAt, failQueries;
static int QueryUnitTable(HANDLE h,RCD_UNIT_TABLE *t)
{
    assert(h==42);
    ++queries;
    if(failQueries)return 0;
    t->Units[2].Active=sleeps<removedAt;
    return 1;
}
static void Sleep(DWORD ms){assert(ms==100);++sleeps;}
#include "../../../CONTROL/WIN9X_CLI_MEDIA.H"
int main(void)
{
    assert(RcdWin9xWaitRemoved(42,2) && queries==1 && sleeps==0);
    queries=sleeps=0;removedAt=2;
    assert(RcdWin9xWaitRemoved(42,2) && queries==3 && sleeps==2);
    queries=sleeps=0;removedAt=100;
    assert(RcdWin9xWaitRemoved(42,2) && queries==101 && sleeps==100);
    queries=sleeps=0;removedAt=101;
    assert(!RcdWin9xWaitRemoved(42,2) && queries==101 && sleeps==100);
    queries=sleeps=0;removedAt=0;failQueries=1;
    assert(!RcdWin9xWaitRemoved(42,2) && queries==101 && sleeps==100);
    queries=sleeps=0;
    assert(!RcdWin9xWaitRemoved(42,8) && !queries && !sleeps);
    puts("NT10 WIN9X REMOVE CONFIRMATION PASS");
    return 0;
}
