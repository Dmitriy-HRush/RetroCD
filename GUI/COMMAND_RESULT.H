#ifndef RCD_GUI_COMMAND_RESULT_H
#define RCD_GUI_COMMAND_RESULT_H
/* CLI diagnostics remain ASCII. Never display them as translated dialog text.
 * Recognize stable line prefixes, otherwise use the operation-specific key. */
static int RcdGuiLineStarts(const char *log, const char *prefix)
{
    const char *p, *q;
    while (*log) {
        p=log;q=prefix;
        while (*q && *p==*q) { ++p; ++q; }
        if (!*q) return 1;
        while (*log && *log!='\n') ++log;
        if (*log) ++log;
    }
    return 0;
}
static unsigned RcdGuiFailureText(unsigned action,const char *log)
{
    if (RcdGuiLineStarts(log,"RetroCD drive is busy;") ||
        RcdGuiLineStarts(log,"RetroCD NT drive operation is busy.") ||
        RcdGuiLineStarts(log,"remove RetroCD drive failed: error 170\r") ||
        RcdGuiLineStarts(log,"remove RetroCD drive failed: error 170\n") ||
        RcdGuiLineStarts(log,"remove RetroCD drive failed: error 32\r") ||
        RcdGuiLineStarts(log,"remove RetroCD drive failed: error 32\n"))
        return RCD_MSG_FAIL_BUSY;
    if (RcdGuiLineStarts(log,"Image file not found:"))
        return RCD_MSG_FAIL_IMAGE_MISSING;
    if (RcdGuiLineStarts(log,"Unsupported or unknown image format:") ||
        RcdGuiLineStarts(log,"Invalid or unsupported") ||
        RcdGuiLineStarts(log,"CUE parse error"))
        return RCD_MSG_FAIL_IMAGE_INVALID;
    switch(action) {
    case IDM_ADD: case IDM_RESTORE_DRIVE: return RCD_MSG_FAIL_ADD;
    case IDM_REMOVE: return RCD_MSG_FAIL_REMOVE;
    case IDM_MOUNT: return RCD_MSG_FAIL_MOUNT;
    case IDM_UNMOUNT: return RCD_MSG_FAIL_UNMOUNT;
    case IDM_AUTORUN: return RCD_MSG_FAIL_AUTORUN;
    default: return RCD_MSG_FAIL_GENERIC;
    }
}
static unsigned RcdGuiAutoRunText(int nt,const char *log)
{
    if (!nt) return RCD_MSG_AUTORUN_RESTART;
    if (RcdGuiLineStarts(log,"AutoRun: policy saved; Explorer notified."))
        return RCD_MSG_AUTORUN_NOTIFY_OK;
    return RCD_MSG_AUTORUN_NOTIFY_FAILED;
}
#endif
