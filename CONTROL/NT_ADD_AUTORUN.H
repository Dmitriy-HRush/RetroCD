#ifndef RCD_NT_ADD_AUTORUN_H
#define RCD_NT_ADD_AUTORUN_H
#include "NT_AUTORUN.H"
/* Called only after verified successful ADD, with the pool mutex held.
 * Install also preconfigures the letters as on Win9x. Reapply the
 * default even if the user enabled AutoRun earlier in this session. */
static int RcdNtDefaultAutoRun(unsigned int target,DWORD letter)
{
    if(target>=RCD04_SLOT_COUNT || letter>=26)return 0;
    if(RcdArChange(1UL<<letter,1,0)){
        RcdNtArNotifyEx(1);
        return 1;
    }
    puts("AutoRun: could not disable the new RetroCD drive.");
    if(!RcdPoolChange(0,target,(unsigned int)letter)){
        puts("AutoRun: could not roll back the added drive; inspect RETROCD STATUS.");
        RcdD24NotifyUnitsChanged();
    }else puts("AutoRun: new drive removed again.");
    return 0;
}
#endif
