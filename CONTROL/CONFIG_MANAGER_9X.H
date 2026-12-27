#ifndef RETROCD_CFGMGR9X_H
#define RETROCD_CFGMGR9X_H

/*
 * Minimal Windows 9x ring-3 Configuration Manager bridge.
 *
 * Win95/98 expose CONFIGMG.VXD as \\.\CONFIGMG.  The historical
 * CFGMGR32.DLL wrappers used by Win9x open that VxD and forward CM_* calls
 * with DeviceIoControl. RetroCD uses the VxD interface directly on
 * Windows 95 for installation and live drive changes.
 */

#include <windows.h>
#include <cfgmgr32.h>

#ifndef CR_FAILURE
#define CR_FAILURE 0x00000013
#endif

#define RCD_CFG9X_LOCATE_DEVNODE       0x80000002UL
#define RCD_CFG9X_GET_CHILD            0x80000004UL
#define RCD_CFG9X_CREATE_DEVNODE       0x8000000BUL
#define RCD_CFG9X_QUERY_REMOVE_SUBTREE 0x8000000CUL
#define RCD_CFG9X_REMOVE_SUBTREE       0x8000000DUL
#define RCD_CFG9X_REENUMERATE_DEVNODE  0x80000033UL

static HANDLE RcdCfg9xOpen(void)
{
    HANDLE h;

    h = CreateFileA("\\\\.\\CONFIGMG",
                    GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL,
                    OPEN_EXISTING,
                    0,
                    NULL);

    if (h == INVALID_HANDLE_VALUE || h == NULL)
        return INVALID_HANDLE_VALUE;

    return h;
}

static CONFIGRET RcdCfg9xCallSync(HANDLE h, DWORD service, void *args)
{
    void *argPointer;
    CONFIGRET cr;
    DWORD returned;
    BOOL ok;

    if (h == INVALID_HANDLE_VALUE || h == NULL)
        return CR_FAILURE;

    argPointer = args;
    cr = CR_FAILURE;
    returned = 0;

    /*
     * This is the exact Win9x CFGMGR32 -> CONFIGMG calling shape:
     * input buffer = one 32-bit pointer to the argument block;
     * output buffer = one CONFIGRET.
     */
    ok = DeviceIoControl(h,
                         service,
                         &argPointer,
                         sizeof(argPointer),
                         &cr,
                         sizeof(cr),
                         &returned,
                         NULL);

    if (!ok || returned != sizeof(cr))
        return CR_FAILURE;

    return cr;
}

static CONFIGRET RcdCfg9xLocateDevNodeA(HANDLE h,
                                        PDEVINST pdnDevInst,
                                        DEVINSTID_A pDeviceID,
                                        ULONG ulFlags)
{
    struct {
        PDEVINST pdnDevInst;
        DEVINSTID_A pDeviceID;
        ULONG ulFlags;
    } a;

    a.pdnDevInst = pdnDevInst;
    a.pDeviceID = pDeviceID;
    a.ulFlags = ulFlags;
    return RcdCfg9xCallSync(h, RCD_CFG9X_LOCATE_DEVNODE, &a);
}

/* Same three-argument DIOC layout as the Win95 CM_Get_Child wrapper. */
static CONFIGRET RcdCfg9xGetChild(HANDLE h, PDEVINST child,
                                  DEVINST parent, ULONG flags)
{
    struct {
        PDEVINST child;
        DEVINST parent;
        ULONG flags;
    } a;

    a.child = child;
    a.parent = parent;
    a.flags = flags;
    return RcdCfg9xCallSync(h, RCD_CFG9X_GET_CHILD, &a);
}

static CONFIGRET RcdCfg9xCreateDevNodeA(HANDLE h,
                                        PDEVINST pdnDevInst,
                                        DEVINSTID_A pDeviceID,
                                        DEVINST dnParent,
                                        ULONG ulFlags)
{
    struct {
        PDEVINST pdnDevInst;
        DEVINSTID_A pDeviceID;
        DEVINST dnParent;
        ULONG ulFlags;
    } a;

    a.pdnDevInst = pdnDevInst;
    a.pDeviceID = pDeviceID;
    a.dnParent = dnParent;
    a.ulFlags = ulFlags;
    return RcdCfg9xCallSync(h, RCD_CFG9X_CREATE_DEVNODE, &a);
}

#ifdef RCD_CFG9X_ENABLE_REMOVE

typedef struct _RCD_CFG9X_THREAD_CALL {
    HANDLE ConfigMgr;
    DWORD Service;
    void *Args;
} RCD_CFG9X_THREAD_CALL;

static DWORD WINAPI RcdCfg9xThreadProc(LPVOID parameter)
{
    RCD_CFG9X_THREAD_CALL *call;

    call = (RCD_CFG9X_THREAD_CALL *)parameter;
    if (call == NULL) return CR_FAILURE;
    return (DWORD)RcdCfg9xCallSync(call->ConfigMgr,
                                    call->Service,
                                    call->Args);
}

static CONFIGRET RcdCfg9xCallThreaded(HANDLE h, DWORD service, void *args)
{
    RCD_CFG9X_THREAD_CALL call;
    HANDLE thread;
    DWORD waitResult;
    DWORD exitCode;
    MSG msg;

    call.ConfigMgr = h;
    call.Service = service;
    call.Args = args;

    thread = CreateThread(NULL, 0, RcdCfg9xThreadProc, &call, 0, NULL);
    if (thread == NULL) return CR_FAILURE;

    for (;;) {
        /*
         * The Win9x CFGMGR32 wrapper performs potentially disruptive PnP
         * operations on a worker thread and lets sent messages run on the
         * caller thread while it waits.  Mirror that behavior here.
         */
        waitResult = MsgWaitForMultipleObjects(1,
                                               &thread,
                                               FALSE,
                                               INFINITE,
                                               QS_SENDMESSAGE);
        if (waitResult == WAIT_OBJECT_0) break;

        if (waitResult == WAIT_OBJECT_0 + 1) {
            /* PeekMessage dispatches pending sent messages as a side effect. */
            PeekMessageA(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);
            continue;
        }

        CloseHandle(thread);
        return CR_FAILURE;
    }

    exitCode = CR_FAILURE;
    if (!GetExitCodeThread(thread, &exitCode)) exitCode = CR_FAILURE;
    CloseHandle(thread);
    return (CONFIGRET)exitCode;
}

static CONFIGRET RcdCfg9xQueryRemoveSubTree(HANDLE h,
                                             DEVINST dnDevInst,
                                             ULONG ulFlags)
{
    struct {
        DEVINST dnDevInst;
        ULONG ulFlags;
    } a;

    a.dnDevInst = dnDevInst;
    a.ulFlags = ulFlags;
    return RcdCfg9xCallThreaded(h, RCD_CFG9X_QUERY_REMOVE_SUBTREE, &a);
}

static CONFIGRET RcdCfg9xRemoveSubTree(HANDLE h,
                                        DEVINST dnDevInst,
                                        ULONG ulFlags)
{
    struct {
        DEVINST dnDevInst;
        ULONG ulFlags;
    } a;

    a.dnDevInst = dnDevInst;
    a.ulFlags = ulFlags;
    return RcdCfg9xCallThreaded(h, RCD_CFG9X_REMOVE_SUBTREE, &a);
}

#endif /* RCD_CFG9X_ENABLE_REMOVE */

static CONFIGRET RcdCfg9xReenumerateDevNode(HANDLE h,
                                             DEVINST dnDevInst,
                                             ULONG ulFlags)
{
    struct {
        DEVINST dnDevInst;
        ULONG ulFlags;
    } a;

    a.dnDevInst = dnDevInst;
    a.ulFlags = ulFlags;
    return RcdCfg9xCallSync(h, RCD_CFG9X_REENUMERATE_DEVNODE, &a);
}

#endif /* RETROCD_CFGMGR9X_H */
