#ifndef RCD_NT_AUTORUN_H
#define RCD_NT_AUTORUN_H
/* NT4 shell restrictions may be cached by Explorer. Notify the interactive
 * desktop after updating HKCU, without restarting Explorer or changing
 * Cdrom/AutoRun (which would affect physical drives). The original NT4
 * shell may ignore live policy refresh; the install-time scan before the
 * first logon is therefore essential. */
static void RcdNtArNotifyEx(int quiet)
{
    DWORD result=0;
    if(!SendMessageTimeoutA(HWND_BROADCAST,WM_WININICHANGE,0,
                          (LPARAM)"Policy",SMTO_ABORTIFHUNG,250,&result))
        puts("AutoRun: policy saved; Explorer notification timed out or failed.");
    else if(!quiet)
        puts("AutoRun: policy saved; Explorer notified.");
}
static void RcdNtArNotify(void)
{
    RcdNtArNotifyEx(0);
}
static int RcdNtArChange(DWORD mask,int disable)
{
    if(!RcdArChange(mask,disable,0))return 0;
    RcdNtArNotify();
    return 1;
}
#endif
