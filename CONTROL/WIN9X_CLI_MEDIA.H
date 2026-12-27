#ifndef RCD_WIN9X_CLI_MEDIA_H
#define RCD_WIN9X_CLI_MEDIA_H

/* REMOVE must not report success until the unit table confirms removal.
 * A failed query is not evidence that the slot has gone away. */
static int RcdWin9xWaitRemoved(HANDLE h,DWORD target)
{
    RCD_UNIT_TABLE table;
    unsigned int attempt;
    if(target>=RCD_MAX_UNITS)return 0;
    for(attempt=0;;++attempt){
        if(QueryUnitTable(h,&table) && !table.Units[target].Active)return 1;
        if(attempt==100)return 0;
        Sleep(100);
    }
}
#endif
