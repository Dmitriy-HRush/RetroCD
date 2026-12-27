#ifndef RCD_NT_CLI_MEDIA_H
#define RCD_NT_CLI_MEDIA_H

/* Used under the pool mutex, on a verified target's control handle.
 * STATUS is not a close: the worker can retain a failed-close bank even
 * after Mounted has become false. Always send UNMOUNT to retry cleanup. */
static int RcdNtUnmountOnControl(HANDLE control, RCD04_REQUEST *request,
                                RCD04_REPLY *reply, int *wasMounted)
{
    int rc;
    request->Operation = RCD04_STATUS;
    rc = RcdNtExchange(control,request,reply,NULL);
    if (rc) return rc;
    *wasMounted = reply->Mounted != 0;
    request->Operation = RCD04_UNMOUNT;
    rc = RcdNtExchange(control,request,reply,NULL);
    if (!rc && reply->Mounted) {
        puts("RetroCD drive is still mounted after UNMOUNT.");
        return 3;
    }
    return rc;
}

/* Distinguish an empty pool from a failed status query. All four active
 * targets must be readable before making an implicit selection. */
static int RcdNtSelectMounted(const int *slotAtLetter, DWORD *letter)
{
    DWORD i, mask = 0;
    int target, selected;
    RCD04_REPLY reply;
    *letter = RCD_LETTER_AUTO;
    for (i=0;i<26;++i) {
        target=slotAtLetter[i];
        if (target>=0) {
            if (!RcdPoolStatus((DWORD)target,&reply)) return 3;
            if (reply.Mounted) mask |= 1UL<<target;
        }
    }
    selected=RcdPoolFirstMounted(slotAtLetter,mask);
    if (selected>=0) *letter=(DWORD)selected;
    return 0;
}
#endif
