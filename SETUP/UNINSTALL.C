/* RetroCD uninstaller for Windows 95/98/ME.
 *
 * Removes the root RCDBUS devnode through the Win9x Configuration Manager,
 * then removes only RetroCD-owned registry entries and files.  The system
 * CFGMGR32.DLL path is preferred when present; plain Windows 95 falls back
 * to the native \\.\CONFIGMG VxD interface directly.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#define RCD_CFG9X_ENABLE_REMOVE 1
#include "..\CONTROL\CONFIG_MANAGER_9X.H"
#include "..\CONTROL\AUTORUN_POLICY.H"
#include "..\GENERAL\TRAY_REGISTRY.H"
#include "INF_CACHE.H"
#include "SETUP_DIALOG_TEXT.H"
#include "SETUP_DIALOG.H"
#include "SETUP_COMMON.H"

#ifndef CM_LOCATE_DEVNODE_NORMAL
#define CM_LOCATE_DEVNODE_NORMAL 0x00000000
#endif
#ifndef CR_SUCCESS
#define CR_SUCCESS 0x00000000
#endif
#ifndef CR_NO_SUCH_DEVNODE
#define CR_NO_SUCH_DEVNODE 0x0000000D
#endif

#define RCD_ROOT_ID        "ROOT\\RCDBUS\\0000"
#define RCD_BUS_HWID       "RCDBUS"
#define RCD_PRT_HWID       "*RCDPRT&0&0&0"
#define RCD_PRT_HWID_ALT   "*RCDPRT&0000"
#define RCD_BUS_DESC       "RetroCD WDM Backend " RCD_VERSION_STRING
#define RCD_PRT_DESC       "RetroCD IOS Bridge " RCD_VERSION_STRING

#define RCD_ENUM_BUS_KEY   "Enum\\Root\\RCDBUS"
#define RCD_ENUM_SCSI_KEY  "Enum\\SCSI" /* Win95 CD-ROM device instances live here, sibling to Enum\\Root */
#define RCD_SCSI_OLD_NAME  "RETROCD VIRTUAL CD-ROM"
#define RCD_CLASS_SYSTEM   "System\\CurrentControlSet\\Services\\Class\\System"
#define RCD_CLASS_SCSI     "System\\CurrentControlSet\\Services\\Class\\SCSIAdapter"

#define RCD_MAX_REG_DATA   1024
#define RCD_MAX_WININIT    (256UL * 1024UL)


typedef CONFIGRET (WINAPI *RCDPFN_CM_Locate_DevNodeA)(PDEVINST, DEVINSTID_A, ULONG);
typedef CONFIGRET (WINAPI *RCDPFN_CM_Query_Remove_SubTree)(DEVINST, ULONG);
typedef CONFIGRET (WINAPI *RCDPFN_CM_Remove_SubTree)(DEVINST, ULONG);
typedef CONFIGRET (WINAPI *RCDPFN_CM_Reenumerate_DevNode)(DEVINST, ULONG);

typedef struct _RCD_CFGMGR {
    HMODULE Module;
    HANDLE Vxd;
    RCDPFN_CM_Locate_DevNodeA LocateDevNode;
    RCDPFN_CM_Query_Remove_SubTree QueryRemoveSubTree;
    RCDPFN_CM_Remove_SubTree RemoveSubTree;
    RCDPFN_CM_Reenumerate_DevNode ReenumerateDevNode;
    int UseDll;
} RCD_CFGMGR;

/* Normal uninstall shows only stages, warnings and final outcome.
 * RETROCD_UNINSTALL_VERBOSE=1 restores detailed registry/PnP messages. */
static int gRcdUninstallVerbose = 0;

static void RcdUninstallDetail(const char *format, ...)
{
    va_list args;
    if (!gRcdUninstallVerbose)
        return;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

static int RcdOpenConfigMgr(RCD_CFGMGR *c)
{
    ZeroMemory(c, sizeof(*c));
    c->Vxd = INVALID_HANDLE_VALUE;

    /*
     * Windows 95:
     * use CONFIGMG.VXD directly even when IE/USBSUPP installed CFGMGR32.DLL.
     * The direct path is the same native Configuration Manager interface used
     * by our successful Win95 installation/re-enumeration work and avoids
     * the compatibility-layer differences that prevented automatic removal.
     */
    if (RcdSetupIsWin9xVersion(0)) {
        c->Vxd = RcdCfg9xOpen();
        if (c->Vxd != INVALID_HANDLE_VALUE) {
            c->UseDll = 0;
            return 1;
        }
    }

    /* Windows 98/ME (or Win95 fallback): use the system CFGMGR32 wrapper. */
    c->Module = LoadLibraryA("CFGMGR32.DLL");
    if (c->Module) {
        c->LocateDevNode = (RCDPFN_CM_Locate_DevNodeA)
            RcdGetProc2(c->Module, "CM_Locate_DevNodeA", "CM_Locate_DevNode");
        c->QueryRemoveSubTree = (RCDPFN_CM_Query_Remove_SubTree)
            GetProcAddress(c->Module, "CM_Query_Remove_SubTree");
        c->RemoveSubTree = (RCDPFN_CM_Remove_SubTree)
            GetProcAddress(c->Module, "CM_Remove_SubTree");
        c->ReenumerateDevNode = (RCDPFN_CM_Reenumerate_DevNode)
            GetProcAddress(c->Module, "CM_Reenumerate_DevNode");

        if (c->LocateDevNode && c->RemoveSubTree) {
            c->UseDll = 1;
            return 1;
        }

        FreeLibrary(c->Module);
        c->Module = NULL;
    }

    /* Last fallback: direct CONFIGMG VxD. */
    c->Vxd = RcdCfg9xOpen();
    if (c->Vxd == INVALID_HANDLE_VALUE) return 0;
    c->UseDll = 0;
    return 1;
}


static void RcdCloseConfigMgr(RCD_CFGMGR *c)
{
    if (c->Module) FreeLibrary(c->Module);
    if (c->Vxd != INVALID_HANDLE_VALUE && c->Vxd != NULL) CloseHandle(c->Vxd);
    ZeroMemory(c, sizeof(*c));
    c->Vxd = INVALID_HANDLE_VALUE;
}

static CONFIGRET RcdCmLocate(RCD_CFGMGR *c, PDEVINST dev, DEVINSTID_A id, ULONG flags)
{
    if (c->UseDll) return c->LocateDevNode(dev, id, flags);
    return RcdCfg9xLocateDevNodeA(c->Vxd, dev, id, flags);
}

static int RcdCmHasQueryRemove(RCD_CFGMGR *c)
{
    if (c->UseDll) return c->QueryRemoveSubTree != NULL;
    return 1;
}

static CONFIGRET RcdCmQueryRemove(RCD_CFGMGR *c, DEVINST dev, ULONG flags)
{
    if (c->UseDll) return c->QueryRemoveSubTree(dev, flags);
    return RcdCfg9xQueryRemoveSubTree(c->Vxd, dev, flags);
}

static CONFIGRET RcdCmRemove(RCD_CFGMGR *c, DEVINST dev, ULONG flags)
{
    if (c->UseDll) return c->RemoveSubTree(dev, flags);
    return RcdCfg9xRemoveSubTree(c->Vxd, dev, flags);
}


static CONFIGRET RcdCmReenumerate(RCD_CFGMGR *c, DEVINST dev, ULONG flags)
{
    if (c->UseDll) {
        if (c->ReenumerateDevNode == NULL) return CR_FAILURE;
        return c->ReenumerateDevNode(dev, flags);
    }
    return RcdCfg9xReenumerateDevNode(c->Vxd, dev, flags);
}


#include "..\GENERAL\RCD_CONTROL_CODES.H"
#include "..\CONTROL\WIN9X_REMOVE.H"



#include "..\GENERAL\RCD_UNIT_ABI.H"
#include "../GENERAL/UNIT_DISPLAY_LETTER.H"

static int gWarnings = 0;
static int gRestartRequired = 0;

/* Win95's Explorer-launched console may have no usable stdin.  Track the
 * final operation explicitly: a zero exit code also represents Cancel and
 * the read-only /CHECK command, neither of which removed the driver. */
#define RCD_UNINSTALL_PENDING    0
#define RCD_UNINSTALL_CANCELLED  1
#define RCD_UNINSTALL_COMPLETED  2
#define RCD_UNINSTALL_CHECK      3
#define RCD_UNINSTALL_NOT_INSTALLED 4
static int gRcdUninstallEndState = RCD_UNINSTALL_PENDING;

static int ConfirmUninstall(void)
{
    int ch;
    int discard;

    if (RcdSetupUseNativeDialogs()) {
        return RcdSetupConfirm(DLG_TEXT(UNINSTALL_CONFIRM_RESTART),
                               DLG_TEXT(UNINSTALL_TITLE));
    }

    for (;;) {
        printf("\nUninstall RetroCD and remove all RetroCD devices/files/settings? [Y/N]: ");
        fflush(stdout);

        ch = getchar();
        if (ch == EOF) return 0;

        do {
            discard = getchar();
        } while (discard != '\n' && discard != EOF);

        if (ch == 'Y' || ch == 'y') return 1;
        if (ch == 'N' || ch == 'n') return 0;
        printf("Please enter Y or N.\n");
    }
}

static int PauseAndReturn(int code)
{
    if (RcdSetupUseNativeDialogs()) {
        const char *message;
        const char *caption;
        UINT flags;

        caption = DLG_TEXT(UNINSTALL_TITLE);
        flags = MB_OK | MB_SETFOREGROUND | MB_ICONINFORMATION;
        if (gRcdUninstallEndState == RCD_UNINSTALL_COMPLETED) {
            if (gRestartRequired)
                caption = DLG_TEXT(RESTART_TITLE);
            if (gWarnings) {
                flags = MB_OK | MB_SETFOREGROUND | MB_ICONEXCLAMATION;
                message = gRestartRequired ?
                          DLG_TEXT(UNINSTALL_WARN_RESTART) :
                          DLG_TEXT(UNINSTALL_WARN);
            } else {
                message = gRestartRequired ?
                          DLG_TEXT(UNINSTALL_DONE_RESTART) :
                          DLG_TEXT(UNINSTALL_DONE);
            }
        } else if (gRcdUninstallEndState == RCD_UNINSTALL_CANCELLED) {
            message = DLG_TEXT(UNINSTALL_CANCEL);
        } else if (gRcdUninstallEndState == RCD_UNINSTALL_NOT_INSTALLED) {
            message = DLG_TEXT(UNINSTALL_NOT_INSTALLED);
        } else if (gRcdUninstallEndState == RCD_UNINSTALL_CHECK) {
            if (code != 0) flags = MB_OK | MB_SETFOREGROUND | MB_ICONEXCLAMATION;
            message = code == 0 ?
                      DLG_TEXT(UNINSTALL_CHECK_OK) :
                      DLG_TEXT(UNINSTALL_CHECK_REMAIN);
        } else {
            flags = MB_OK | MB_SETFOREGROUND | MB_ICONEXCLAMATION;
            message = DLG_TEXT(UNINSTALL_FAILED);
        }
        fflush(stdout);
        RcdSetupShowResult(message, caption,
                           (flags & MB_ICONEXCLAMATION) != 0);
        return code;
    }

    printf("\nPress ENTER to close this window...");
    fflush(stdout);
    (void)getchar();
    return code;
}


static HANDLE OpenRetroCDControl(void)
{
    return CreateFileA("\\\\.\\RetroCDDiag",
                       GENERIC_READ | GENERIC_WRITE,
                       0,
                       NULL,
                       OPEN_EXISTING,
                       0,
                       NULL);
}

static int QueryUnitTable(HANDLE h, RCD_UNIT_TABLE *table)
{
    DWORD got;

    if (table == NULL) return 0;
    ZeroMemory(table, sizeof(*table));
    got = 0;

    if (!DeviceIoControl(h,
                         IOCTL_RCD_UNIT_TABLE,
                         NULL,
                         0,
                         table,
                         sizeof(*table),
                         &got,
                         NULL)) {
        return 0;
    }

    return got >= sizeof(*table);
}

static int StopRetroCDTargetsLegacy(void)
{
    HANDLE h;
    RCD_UNIT_TABLE table;
    RCD_DRIVE_REQUEST req;
    DWORD letter;
    DWORD err;
    int i;
    int wait;

    RcdUninstallDetail("Stopping RetroCD virtual CD-ROM targets...\n");

    h = OpenRetroCDControl();
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            RcdUninstallDetail("  RetroCD control device is not active.\n");
            return 1;
        }
        printf("ERROR: cannot open \\\\.\\RetroCDDiag (error %lu).\n",
               (unsigned long)err);
        return 0;
    }

    if (!QueryUnitTable(h, &table)) {
        err = GetLastError();
        printf("ERROR: cannot query RetroCD unit table (error %lu).\n",
               (unsigned long)err);
        CloseHandle(h);
        return 0;
    }

    if (table.ActiveUnits == 0) {
        RcdUninstallDetail("  no active RetroCD drives.\n");
        CloseHandle(h);
        return 1;
    }

    /*
     * Remove from the highest target down.  IOCTL_RCD_DRIVE_REMOVE is the
     * exact operation used by RETROCD REMOVE. Win98/ME waits for IOS to
     * destroy only that target; Win95 retains its original path.
     */
    for (i = RCD_MAX_UNITS - 1; i >= 0; --i) {
        if (!table.Units[i].Active) continue;

        letter = RcdUnitDisplayLetter(&table.Units[i]);
        if (letter < 26) {
            RcdUninstallDetail("  removing target %d / drive %c:%s\n",
                   i,
                   (int)('A' + letter),
                   table.Units[i].Present ? " (mounted media)" : "");
        } else {
            RcdUninstallDetail("  removing target %d%s\n",
                   i,
                   table.Units[i].Present ? " (mounted media)" : "");
        }

        ZeroMemory(&req, sizeof(req));
        req.Target = (DWORD)i;
        req.Letter = letter;
        if (!RcdRemoveDrive9x(h, &req, sizeof(req))) {
            err = GetLastError();
            printf("ERROR: cannot remove RetroCD target %d (error %lu).\n",
                   i, (unsigned long)err);
            CloseHandle(h);
            return 0;
        }

        /* Confirm the removal from the driver's unit table. */
        for (wait = 0; wait < 50; ++wait) {
            Sleep(100);
            if (QueryUnitTable(h, &table) && !table.Units[i].Active)
                break;
        }

        if (wait == 50) {
            printf("ERROR: RetroCD target %d remained active after removal.\n", i);
            CloseHandle(h);
            return 0;
        }
    }

    if (!QueryUnitTable(h, &table)) {
        printf("ERROR: cannot verify final RetroCD unit table.\n");
        CloseHandle(h);
        return 0;
    }

    if (table.ActiveUnits != 0) {
        printf("ERROR: %lu RetroCD target(s) are still active.\n",
               (unsigned long)table.ActiveUnits);
        CloseHandle(h);
        return 0;
    }

    RcdUninstallDetail("  all RetroCD virtual drives are stopped.\n");

    /* The control handle must be closed before PnP removes RCDBUS.SYS. */
    CloseHandle(h);
    Sleep(250);
    return 1;
}


static int PrepareRetroCDWin95Removal(void)
{
    HANDLE h;
    DWORD got;
    DWORD err;

    RcdUninstallDetail("Preparing RetroCD devices for Windows 95 removal...\n");

    h = OpenRetroCDControl();
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            RcdUninstallDetail("  RetroCD control device is not active; continuing with ConfigMgr cleanup.\n");
            return 1;
        }

        printf("WARNING: cannot open \\\\.\\RetroCDDiag (error %lu).\n",
               (unsigned long)err);
        printf("  continuing with ConfigMgr removal; a reboot will be required.\n");
        ++gWarnings;
        gRestartRequired = 1;
        return 1;
    }

    got = 0;
    if (!DeviceIoControl(h,
                         IOCTL_RCD_PREPARE_UNINSTALL,
                         NULL,
                         0,
                         NULL,
                         0,
                         &got,
                         NULL)) {
        err = GetLastError();
        CloseHandle(h);

        /*
         * Older installed RCDBUS builds do not know IOCTL 0x808.
         * Fall back to the old per-target path instead of aborting.
         */
        if (err == ERROR_INVALID_FUNCTION ||
            err == ERROR_NOT_SUPPORTED) {
            RcdUninstallDetail("  installed RCDBUS is older; using legacy target removal path.\n");
            return StopRetroCDTargetsLegacy();
        }

        printf("WARNING: prepare-uninstall IOCTL failed (error %lu).\n",
               (unsigned long)err);
        printf("  continuing with ConfigMgr removal; Windows 95 will finish on reboot.\n");
        ++gWarnings;
        gRestartRequired = 1;
        return 1;
    }

    CloseHandle(h);
    RcdUninstallDetail("  target table cleared and IOS adapter marked absent.\n");
    gRestartRequired = 1;
    return 1;
}


static int StopRetroCDTargets(void)
{
    HANDLE h;
    DWORD got;
    DWORD err;

    if (RcdSetupIsWin9xVersion(0)) {
        return PrepareRetroCDWin95Removal();
    }

    if (!StopRetroCDTargetsLegacy()) return 0;

    /* D73U: separate VMM worker shutdown from CM_Remove_SubTree.  The
     * existing driver stops the worker inside the parent's PnP REMOVE IRP;
     * that makes a hang indistinguishable from an IOS child-remove hang.
     * A new Win98 driver accepts this IOCTL only with zero active targets
     * and no outstanding IOS completions.  The Win95 path is unchanged. */
    h = OpenRetroCDControl();
    if (h == INVALID_HANDLE_VALUE) {
        err = GetLastError();
        /* A partial/old install can have files or registry remnants but
         * no loaded WDM driver. There is no worker to quiesce in that case.
         * Preserve the existing failure path for all other open errors. */
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            RcdUninstallDetail("  RetroCD control device is not active; skipping worker quiesce.\n");
            return 1;
        }
        printf("ERROR: cannot open RetroCD control before Win98 PnP removal "
               "(error %lu).\n", (unsigned long)err);
        return 0;
    }

    RcdUninstallDetail("  Win98: stopping VMM worker before PnP removal...\n");
    fflush(stdout);
    got = 0;
    if (!DeviceIoControl(h,
                         IOCTL_RCD_QUIESCE_WORKER,
                         NULL,
                         0,
                         NULL,
                         0,
                         &got,
                         NULL)) {
        err = GetLastError();
        printf("ERROR: Win98 worker quiesce failed (error %lu).\n",
               (unsigned long)err);
        printf("No ConfigMgr removal attempted. Verify that the installed "
               "RCDBUS.SYS is the D73U test build.\n");
        CloseHandle(h);
        return 0;
    }
    RcdUninstallDetail("  Win98 VMM worker stopped: OK\n");
    CloseHandle(h);
    return 1;
}


static int RetroCDControlIsAlive(void)
{
    HANDLE h;

    h = OpenRetroCDControl();
    if (h == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        /* Unknown/inaccessible is not proof that the driver is gone. */
        return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
    }
    CloseHandle(h);
    return 1;
}

static void Win95RemoveIosChildFirst(RCD_CFGMGR *cfg)
{
    DEVINST dev;
    CONFIGRET cr;
    int i;

    if (!RcdSetupIsWin9xVersion(0)) return;

    dev = 0;
    cr = RcdCmLocate(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID,
                     CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) return;

    /*
     * IOCTL_RCD_PREPARE_UNINSTALL has already set:
     *   child->Present = FALSE
     * and the private NTKERN re-enumeration flag.
     *
     * This call makes Win95 actually ask BusRelations and remove RCDPRT
     * through IOS before we remove the RCDBUS parent.
     */
    cr = RcdCmReenumerate(cfg, dev, 0);
    if (cr == CR_SUCCESS) {
        RcdUninstallDetail("  Win95 RCDBUS re-enumeration requested; removing IOS child first.\n");
    } else {
        printf("WARNING: CM_Reenumerate_DevNode failed before root removal "
               "(CR=0x%08lX).\n", (unsigned long)cr);
        ++gWarnings;
        gRestartRequired = 1;
    }

    /* Give IOS/NTKERN time to process the child REMOVE_DEVICE path. */
    for (i = 0; i < 20; ++i) {
        Sleep(100);
    }
}

static int RemoveRetroCDDevNode(RCD_CFGMGR *cfg)
{
    DEVINST dev;
    CONFIGRET cr;
    int wait;
    int devPresent;
    int controlAlive;

    dev = 0;
    cr = RcdCmLocate(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID,
                              CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) {
        if (cr != CR_NO_SUCH_DEVNODE && !RcdSetupIsWin9xVersion(0)) {
            printf("ERROR: cannot verify RCDBUS devnode (CR=0x%08lX).\n", (unsigned long)cr);
            return 0;
        }
        RcdUninstallDetail("  RetroCD root devnode is already absent.\n");
        if (RetroCDControlIsAlive()) {
            printf("ERROR: root devnode is absent but \\\\.\\RetroCDDiag is still active.\n");
            printf("The installed RCDBUS driver did not release its control device.\n");
            return 0;
        }
        return 1;
    }

    RcdUninstallDetail("Removing RetroCD root PnP device tree...\n");

    if (RcdCmHasQueryRemove(cfg)) {
        cr = RcdCmQueryRemove(cfg, dev, 0);
        if (cr != CR_SUCCESS) {
            if (RcdSetupIsWin9xVersion(0)) {
                /* Win95 can defer PnP detachment of the live WDM driver.
                 * CR_FAILURE is a known case; offline cleanup continues and
                 * locked files are removed at the next boot. Keep the code
                 * in opt-in verbose diagnostics, not the standard UI. Other
                 * ConfigMgr failures remain visible as warnings. */
                if (cr == CR_FAILURE) {
                    RcdUninstallDetail("  Win95 PnP query-remove deferred "
                                       "(CR=0x%08lX).\n", (unsigned long)cr);
                } else {
                    printf("WARNING: RCDBUS device removal query failed "
                           "(CR=0x%08lX).\n", (unsigned long)cr);
                    ++gWarnings;
                }
                gRestartRequired = 1;
            } else {
                printf("ERROR: CM_Query_Remove_SubTree failed for RCDBUS "
                       "(CR=0x%08lX).\n", (unsigned long)cr);
                return 0;
            }
        } else {
            RcdUninstallDetail("  CM_Query_Remove_SubTree: OK\n");
        }
    }

    cr = RcdCmRemove(cfg, dev, 0);
    if (cr != CR_SUCCESS) {
        if (RcdSetupIsWin9xVersion(0)) {
            /* A resident Win95 RCDBUS/PDR may not be detach-able until
             * reboot. CR_FAILURE alone is not a failed uninstall; verify
             * persistent PnP cleanup below. Do not hide other failures. */
            if (cr == CR_FAILURE) {
                RcdUninstallDetail("  Win95 PnP remove deferred "
                                   "(CR=0x%08lX); reboot required.\n",
                                   (unsigned long)cr);
            } else {
                printf("WARNING: RCDBUS device removal failed "
                       "(CR=0x%08lX).\n", (unsigned long)cr);
                ++gWarnings;
            }
            gRestartRequired = 1;
            return 1;
        }

        printf("ERROR: CM_Remove_SubTree failed (CR=0x%08lX).\n",
               (unsigned long)cr);
        return 0;
    }
    RcdUninstallDetail("  CM_Remove_SubTree: OK\n");

    /*
     * IMPORTANT: do NOT re-enumerate ROOT here.  RCDBUS is a software-created
     * root devnode and its persistent Enum key still exists until the registry
     * cleanup phase.  Re-enumerating ROOT at this point can immediately bring
     * the same device back, which is exactly what 0.5a8c was doing.
     *
     * 0.5a8d RCDBUS also deletes \\Device\\RetroCDDiag while handling the
     * parent IRP_MN_REMOVE_DEVICE, allowing NTKERN to unload RCDBUS.SYS.
     */
    for (wait = 0; wait < 50; ++wait) {
        Sleep(100);

        dev = 0;
        cr = RcdCmLocate(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID,
                                  CM_LOCATE_DEVNODE_NORMAL);
        devPresent = (cr != CR_NO_SUCH_DEVNODE &&
                      !RcdSetupIsWin9xVersion(0)) || (cr == CR_SUCCESS);
        controlAlive = RetroCDControlIsAlive();

        if (!devPresent && !controlAlive) {
            RcdUninstallDetail("  RCDBUS devnode removed and control device released.\n");
            return 1;
        }
    }

    dev = 0;
    cr = RcdCmLocate(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID,
                              CM_LOCATE_DEVNODE_NORMAL);
    devPresent = (cr != CR_NO_SUCH_DEVNODE &&
                      !RcdSetupIsWin9xVersion(0)) || (cr == CR_SUCCESS);
    controlAlive = RetroCDControlIsAlive();

    if (RcdSetupIsWin9xVersion(0)) {
        /*
         * Win95 may keep the WDM image/control object resident until shutdown
         * even after ConfigMgr has removed the devnode.  This is not an
         * uninstall failure: persistent bindings are removed below and locked
         * files are scheduled through WININIT.INI.
         */
        if (!devPresent && controlAlive) {
            RcdUninstallDetail("  RCDBUS devnode removed; driver image remains resident until reboot.\n");
        } else if (devPresent && !controlAlive) {
            printf("WARNING: RCDBUS root devnode is still cached by ConfigMgr; "
                   "persistent binding will be removed for reboot.\n");
            ++gWarnings;
        } else if (devPresent && controlAlive) {
            printf("WARNING: RCDBUS is still live; persistent binding will be removed "
                   "and Win95 will finish removal on reboot.\n");
            ++gWarnings;
        }

        gRestartRequired = 1;
        return 1;
    }

    if (!devPresent && controlAlive) {
        printf("ERROR: the PnP devnode was removed, but \\\\.\\RetroCDDiag remains active.\n");
        printf("This indicates an older RCDBUS.SYS that does not tear down its\n");
        printf("control device during IRP_MN_REMOVE_DEVICE.\n");
    } else if (devPresent && !controlAlive) {
        printf("ERROR: RCDBUS control device is gone, but the root devnode is still present.\n");
    } else {
        printf("ERROR: RCDBUS devnode and control device are both still active.\n");
    }

    printf("Registry and driver files will NOT be deleted under a live device.\n");
    return 0;
}

static LONG DeleteKeyRecursive(HKEY hRoot, const char *subKey)
{
    HKEY hKey;
    LONG rc;
    char child[256];
    DWORD childLen;

    rc = RegOpenKeyExA(hRoot, subKey, 0, KEY_READ | KEY_WRITE, &hKey);
    if (rc == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (rc != ERROR_SUCCESS) return rc;

    for (;;) {
        childLen = sizeof(child);
        rc = RegEnumKeyExA(hKey, 0, child, &childLen, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return rc;
        }
        rc = DeleteKeyRecursive(hKey, child);
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return rc;
        }
    }

    RegCloseKey(hKey);
    return RegDeleteKeyA(hRoot, subKey);
}

static int RegValueContainsExact(HKEY hKey, const char *valueName,
                                 const char *expected)
{
    BYTE data[RCD_MAX_REG_DATA];
    DWORD type;
    DWORD cb;
    LONG rc;
    char *p;
    char *end;

    type = 0;
    cb = sizeof(data) - 2;
    ZeroMemory(data, sizeof(data));

    rc = RegQueryValueExA(hKey, valueName, NULL, &type, data, &cb);
    if (rc != ERROR_SUCCESS) return 0;

    if (type == REG_SZ || type == REG_EXPAND_SZ) {
        data[sizeof(data) - 1] = 0;
        return lstrcmpiA((const char *)data, expected) == 0;
    }

    if (type != REG_MULTI_SZ) return 0;

    data[sizeof(data) - 1] = 0;
    data[sizeof(data) - 2] = 0;
    p = (char *)data;
    end = (char *)data + cb;
    while (p < end && *p) {
        if (lstrcmpiA(p, expected) == 0) return 1;
        p += lstrlenA(p) + 1;
    }
    return 0;
}

/* Win95 may preserve a previous PDR devnode under Enum\PCI even after
 * removing ROOT\RCDBUS.  The HardwareID in that key can be a composite
 * string (including PCI\RCDPRT...), not an exact match for the short INF
 * model ID.  Match our manufacturer's IOS Bridge description as well, so
 * all historical version numbers are handled without touching other SCSI
 * devices or their driver class registrations. */
static int RegValueStartsWithNoCase(HKEY hKey, const char *valueName,
                                    const char *prefix)
{
    BYTE data[RCD_MAX_REG_DATA];
    DWORD type;
    DWORD cb;
    const char *p;
    unsigned char a;
    unsigned char b;

    type = 0;
    cb = sizeof(data) - 1;
    if (RegQueryValueExA(hKey, valueName, NULL, &type, data, &cb) != ERROR_SUCCESS)
        return 0;
    if (type != REG_SZ && type != REG_EXPAND_SZ) return 0;
    data[cb] = 0;
    p = (const char *)data;
    while (*prefix) {
        if (!*p) return 0;
        a = (unsigned char)*p++;
        b = (unsigned char)*prefix++;
        if (a >= 'a' && a <= 'z') a = (unsigned char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (unsigned char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

static int IsRetroCDIosEnumKey(HKEY hKey)
{
    return RegValueContainsExact(hKey, "Mfg", "RetroCD Project") &&
           RegValueContainsExact(hKey, "Class", "SCSIAdapter") &&
           RegValueStartsWithNoCase(hKey, "DeviceDesc", "RetroCD IOS Bridge ");
}

static int IsRetroCDEnumKey(HKEY hKey)
{
    if (RegValueContainsExact(hKey, "HardwareID", RCD_BUS_HWID)) return 1;
    if (RegValueContainsExact(hKey, "HardwareID", RCD_PRT_HWID)) return 1;
    if (RegValueContainsExact(hKey, "HardwareID", RCD_PRT_HWID_ALT)) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", RCD_BUS_DESC)) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", RCD_PRT_DESC)) return 1;
    /* Historical driver descriptions remain valid uninstall targets. */
    /* Recognize previous driver descriptions during upgrades/removal. */
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.91")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.92")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.91")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.92")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.90")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.90")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.88")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.88")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.87")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.87")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.86")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.86")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.83")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.83")) return 1;
    /* 0.81 development/test installation also needs clean removal. */
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.82gd6")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.82gd6")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.82")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.82")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.81")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.81")) return 1;
    /* Preserve cleanup of the previously released 0.78 description. */
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM Backend 0.78")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.78")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.77-dev2")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.77-dev2")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.76")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.76")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.75")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.75")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.74")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.74")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.73C")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.73C")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.73B")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.73B")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.72")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.72")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.71")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.71")) return 1;
    if (IsRetroCDIosEnumKey(hKey)) return 1;
    /* Exact historical descriptions: remove only our own older installs. */
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.68")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD WDM ISO/CUE Backend 0.66A5")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.68")) return 1;
    if (RegValueContainsExact(hKey, "DeviceDesc", "RetroCD IOS Bridge 0.65")) return 1;
    return 0;
}

static void PurgeEnumChildren(HKEY hParent, int depth)
{
    DWORD count;
    DWORD i;
    DWORD nameLen;
    char name[256];
    HKEY hChild;
    LONG rc;

    if (depth > 8) return;

    count = 0;
    rc = RegQueryInfoKeyA(hParent, NULL, NULL, NULL, &count, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) { ++gWarnings; return; }

    i = count;
    while (i > 0) {
        --i;
        nameLen = sizeof(name);
        rc = RegEnumKeyExA(hParent, i, name, &nameLen, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) { ++gWarnings; continue; }

        rc = RegOpenKeyExA(hParent, name, 0, KEY_READ | KEY_WRITE, &hChild);
        if (rc != ERROR_SUCCESS) { ++gWarnings; continue; }

        if (IsRetroCDEnumKey(hChild)) {
            if (RegValueContainsExact(hChild, "DeviceDesc", "RetroCD IOS Bridge 0.71"))
                printf("Removing old RetroCD IOS Bridge 0.71 device binding...\n");
            RegCloseKey(hChild);
            rc = DeleteKeyRecursive(hParent, name);
            if (rc == ERROR_SUCCESS) {
                RcdUninstallDetail("  removed matching RetroCD Enum key: %s\n", name);
            } else {
                printf("WARNING: could not remove a RetroCD Enum key (error %ld).\n", rc);
                ++gWarnings;
            }
        } else {
            PurgeEnumChildren(hChild, depth + 1);
            RegCloseKey(hChild);
        }
    }
}

static void PurgeRetroCDEnumKeys(void)
{
    HKEY hEnum;
    LONG rc;

    RcdUninstallDetail("Cleaning RetroCD PnP registry entries...\n");

    rc = DeleteKeyRecursive(HKEY_LOCAL_MACHINE, RCD_ENUM_BUS_KEY);
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
        printf("WARNING: cannot remove HKLM\\%s (error %ld).\n",
               RCD_ENUM_BUS_KEY, rc);
        ++gWarnings;
    }

    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum", 0,
                       KEY_READ | KEY_WRITE, &hEnum);
    if (rc == ERROR_SUCCESS) {
        PurgeEnumChildren(hEnum, 0);
        RegCloseKey(hEnum);
    } else if (rc != ERROR_FILE_NOT_FOUND) {
        printf("WARNING: cannot scan HKLM\\Enum (error %ld).\n", rc);
        ++gWarnings;
    }
}

/* Win9x Enum\PCI may hold a parent key for every RetroCD IOS hardware ID.
 * PurgeEnumChildren() removes the matched RetroCD device instance, but
 * cannot remove its parent while traversing it. An empty parent may then
 * survive uninstall and confuse later installer versions.
 *
 * Prune ONLY the two RetroCD-specific PCI hardware-ID parent paths,
 * AFTER the matching child instances have been removed. Verify that
 * the parent is empty; never intentionally remove a nonempty parent.
 * Win9x RegDeleteKeyA can remove subkeys, so this is not an atomic
 * protection against a concurrent PnP change.
 */
static void PruneEmptyRetroCDPciParents(void)
{
    static const char *const paths[] = {
        "Enum\\PCI\\RCDPRT&0&0&0",
        "Enum\\PCI\\RCDPRT&0000"
    };
    DWORD i;
    DWORD children;
    HKEY key;
    LONG rc;

    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, paths[i], 0,
                           KEY_READ, &key);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
            continue;
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot inspect RetroCD PCI Enum parent (%ld).\n",
                   rc);
            ++gWarnings;
            continue;
        }

        children = 0;
        rc = RegQueryInfoKeyA(key, NULL, NULL, NULL, &children,
                              NULL, NULL, NULL, NULL, NULL, NULL, NULL);
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot enumerate RetroCD PCI parent (%ld).\n",
                   rc);
            ++gWarnings;
            continue;
        }
        if (children != 0) {
            RcdUninstallDetail("  preserved nonempty PCI Enum parent: %s\n",
                               paths[i]);
            continue;
        }

        /* The driver has been quiesced/removed before this cleanup.
         * Do not assume Win9x RegDeleteKeyA is nonrecursive. */
        rc = RegDeleteKeyA(HKEY_LOCAL_MACHINE, paths[i]);
        if (rc == ERROR_SUCCESS) {
            RcdUninstallDetail("  removed empty PCI Enum parent: %s\n",
                               paths[i]);
        } else if (rc != ERROR_FILE_NOT_FOUND &&
                   rc != ERROR_PATH_NOT_FOUND) {
            printf("WARNING: cannot remove empty RetroCD PCI parent "
                   "(error %ld).\n", rc);
            ++gWarnings;
        }
    }
}

/* Verify persistent RCDBUS root registration is actually gone.
 * A deferred Win95 PnP removal is not considered clean if the next
 * installer would still see the root devnode in the registry. */
static int CheckRetroCDRootBindingRemains(void)
{
    HKEY key;
    LONG rc;

    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, RCD_ENUM_BUS_KEY, 0,
                       KEY_READ, &key);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(key);
        RcdUninstallDetail("  REMAINS: HKLM\\%s\n", RCD_ENUM_BUS_KEY);
        return 1;
    }
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return 0;
    printf("WARNING: cannot verify RetroCD root binding (error %ld).\n", rc);
    return -1;
}

/* Read-only post-check for the precise Windows 95 PDR location observed in
 * Regedit: Enum\PCI\RCDPRT&0&0&0\0000ROOT&RCDBUS&0000.
 * A clean Enum\SCSI result alone is insufficient: that is the CD-ROM,
 * whereas this branch is the actual IOS SCSIAdapter devnode. */
static int CheckRetroCDPciIosRemnants(void)
{
    static const char *paths[2] = {
        "Enum\\PCI\\RCDPRT&0&0&0",
        "Enum\\PCI\\RCDPRT&0000"
    };
    HKEY hParent;
    HKEY hChild;
    DWORD i;
    DWORD count;
    DWORD nameLen;
    char name[256];
    LONG rc;
    int found;
    int p;

    found = 0;
    for (p = 0; p < 2; ++p) {
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, paths[p], 0,
                           KEY_READ, &hParent);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) continue;
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot inspect HKLM\\%s (error %ld).\n",
                   paths[p], rc);
            return -1;
        }
        count = 0;
        rc = RegQueryInfoKeyA(hParent, NULL, NULL, NULL, &count, NULL,
                              NULL, NULL, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(hParent);
            return -1;
        }
        for (i = 0; i < count; ++i) {
            nameLen = sizeof(name);
            rc = RegEnumKeyExA(hParent, i, name, &nameLen, NULL,
                               NULL, NULL, NULL);
            if (rc != ERROR_SUCCESS) {
                RegCloseKey(hParent);
                return -1;
            }
            rc = RegOpenKeyExA(hParent, name, 0, KEY_READ, &hChild);
            if (rc != ERROR_SUCCESS) {
                RegCloseKey(hParent);
                return -1;
            }
            if (IsRetroCDIosEnumKey(hChild) ||
                RegValueContainsExact(hChild, "DeviceDesc",
                                      "RetroCD IOS Bridge 0.71")) {
                printf("  REMAINS: HKLM\\%s\\%s\n", paths[p], name);
                ++found;
            }
            RegCloseKey(hChild);
        }
        RegCloseKey(hParent);
    }
    if (found == 0) RcdUninstallDetail("  No old Win95 PCI IOS Bridge keys remain.\n");
    return found;
}

/* D24U3: Win95 stores actual SCSI devices in HKLM\Enum\SCSI, not
 * HKLM\Enum\Root\SCSI. D24U/D24U2 looked in the wrong location and
 * /CHECK falsely reported clean even while Regedit showed the old key.
 *
 * D24U: Win95 IOS created SCSI CD-ROM enum instances independently of the
 * RCDBUS root.  The old generic Enum cleanup did not recognize these device
 * instance NAMES (e.g. PCI&RCDPRT...ROOT&RCDBUS...), and left the parent
 * "RETROCD VIRTUAL CD-ROM_____4" in HKLM\Enum\SCSI.
 *
 * OWNERSHIP RULES:
 *   - Remove an INSTANCE only if its name has BOTH "RCDPRT" AND "RCDBUS".
 *   - Remove an empty CD-ROM parent only if its name begins with our exact
 *     device name, including old padded variants.
 *   - Never delete Enum\SCSI itself, any unrelated instance, or a parent
 *     that still has children.  Other CD-ROMs/Daemon Tools are preserved.
 * Do not introduce new kernel dependencies or change existing IOCTLs.
 */

static int RcdPrefixEqualNoCase(const char *s, const char *prefix)
{
    unsigned char a;
    unsigned char b;
    while (*prefix) {
        if (!*s) return 0;
        a = (unsigned char)*s++;
        b = (unsigned char)*prefix++;
        if (a >= 'a' && a <= 'z') a = (unsigned char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (unsigned char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

static int RcdContainsNoCase(const char *s, const char *part)
{
    while (*s) {
        if (RcdPrefixEqualNoCase(s, part)) return 1;
        ++s;
    }
    return 0;
}

static int RcdOwnScsiInstance(const char *name)
{
    /* Requiring two independent RetroCD tokens excludes other SCSI devices. */
    return RcdContainsNoCase(name, "RCDPRT") &&
           RcdContainsNoCase(name, "RCDBUS");
}

/* Windows 95 Enum keys normalize the CD-ROM description differently:
 *   RETROCD VIRTUAL CD-ROM_____4
 *   RETROCD_VIRTUAL_CD-ROM__4
 * A plain string-prefix comparison misses the underscore variant and made
 * /CHECK report "clean" even while the old parent was still present.
 * Accept spaces or underscores ONLY for the two inter-word separators,
 * followed by optional space/underscore padding and optional decimal ID.
 * Do not match arbitrary similarly-named third-party SCSI parents.
 */
static int RcdOldScsiCdParent(const char *name)
{
    const char *expected;
    unsigned char got;
    unsigned char want;

    expected = RCD_SCSI_OLD_NAME;
    while (*expected) {
        if (!*name) return 0;
        got = (unsigned char)*name++;
        want = (unsigned char)*expected++;
        if (want == ' ') {
            if (got != ' ' && got != '_') return 0;
        } else {
            if (got >= 'a' && got <= 'z') got = (unsigned char)(got - 'a' + 'A');
            if (want >= 'a' && want <= 'z') want = (unsigned char)(want - 'a' + 'A');
            if (got != want) return 0;
        }
    }
    while (*name == ' ' || *name == '_') ++name;
    if (!*name) return 1;
    while (*name) {
        if (*name < '0' || *name > '9') return 0;
        ++name;
    }
    return 1;
}

static void PurgeRetroCDScsiInstances(void)
{
    HKEY hScsi;
    HKEY hCd;
    DWORD parents;
    DWORD parentIndex;
    DWORD children;
    DWORD childIndex;
    DWORD n;
    char parentName[256];
    char childName[256];
    LONG rc;

    RcdUninstallDetail("Cleaning legacy RetroCD SCSI CD-ROM instances...\n");
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, RCD_ENUM_SCSI_KEY, 0,
                       KEY_READ | KEY_WRITE, &hScsi);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) {
        RcdUninstallDetail("  legacy SCSI enumeration key not present.\n");
        return;
    }
    if (rc != ERROR_SUCCESS) {
        printf("WARNING: cannot open HKLM\\%s (error %ld).\n",
               RCD_ENUM_SCSI_KEY, rc);
        ++gWarnings;
        return;
    }

    parents = 0;
    rc = RegQueryInfoKeyA(hScsi, NULL, NULL, NULL, &parents, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) {
        printf("WARNING: cannot enumerate legacy SCSI parents (error %ld).\n", rc);
        ++gWarnings;
        RegCloseKey(hScsi);
        return;
    }

    parentIndex = parents;
    while (parentIndex > 0) {
        --parentIndex;
        n = sizeof(parentName);
        rc = RegEnumKeyExA(hScsi, parentIndex, parentName, &n,
                           NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: legacy SCSI parent enumeration failed (error %ld).\n", rc);
            ++gWarnings;
            continue;
        }
        rc = RegOpenKeyExA(hScsi, parentName, 0,
                           KEY_READ | KEY_WRITE, &hCd);
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot inspect SCSI parent %s (error %ld).\n",
                   parentName, rc);
            ++gWarnings;
            continue;
        }
        children = 0;
        rc = RegQueryInfoKeyA(hCd, NULL, NULL, NULL, &children, NULL, NULL,
                              NULL, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot enumerate SCSI instances under %s (error %ld).\n",
                   parentName, rc);
            ++gWarnings;
            RegCloseKey(hCd);
            continue;
        }

        childIndex = children;
        while (childIndex > 0) {
            --childIndex;
            n = sizeof(childName);
            rc = RegEnumKeyExA(hCd, childIndex, childName, &n,
                               NULL, NULL, NULL, NULL);
            if (rc != ERROR_SUCCESS) {
                printf("WARNING: could not enumerate SCSI instance in %s (error %ld).\n",
                       parentName, rc);
                ++gWarnings;
                continue;
            }
            if (!RcdOwnScsiInstance(childName)) continue;

            rc = DeleteKeyRecursive(hCd, childName);
            if (rc == ERROR_SUCCESS) {
                RcdUninstallDetail("  removed HKLM\\%s\\%s\\%s\n",
                       RCD_ENUM_SCSI_KEY, parentName, childName);
            } else {
                printf("WARNING: cannot remove RetroCD SCSI instance %s\\%s "
                       "(error %ld).\n", parentName, childName, rc);
                ++gWarnings;
            }
        }

        /* Delete only an EMPTY parent with a confirmed RetroCD device name. */
        children = 0;
        rc = RegQueryInfoKeyA(hCd, NULL, NULL, NULL, &children, NULL, NULL,
                              NULL, NULL, NULL, NULL, NULL);
        RegCloseKey(hCd);
        if (rc != ERROR_SUCCESS) {
            printf("WARNING: cannot verify SCSI parent %s (error %ld).\n",
                   parentName, rc);
            ++gWarnings;
        } else if (RcdOldScsiCdParent(parentName)) {
            if (children == 0) {
                rc = RegDeleteKeyA(hScsi, parentName);
                if (rc == ERROR_SUCCESS) {
                    RcdUninstallDetail("  removed empty legacy RetroCD CD-ROM parent: %s\n",
                           parentName);
                } else {
                    printf("WARNING: cannot remove empty legacy CD-ROM parent %s "
                           "(error %ld).\n", parentName, rc);
                    ++gWarnings;
                }
            } else {
                printf("WARNING: retained %s: %lu SCSI instance(s) remain; "
                       "unverified instances were NOT deleted.\n",
                       parentName, (unsigned long)children);
                ++gWarnings;
            }
        }
    }
    RegCloseKey(hScsi);
}

/* Read-only verification, also available via Uninstall.exe /CHECK. */
static int CheckRetroCDScsiRemnants(void)
{
    HKEY hScsi;
    HKEY hCd;
    DWORD parents;
    DWORD i;
    DWORD children;
    DWORD j;
    DWORD n;
    char parentName[256];
    char childName[256];
    LONG rc;
    int found;

    found = 0;
    RcdUninstallDetail("  Inspecting HKLM\\%s\n", RCD_ENUM_SCSI_KEY);
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, RCD_ENUM_SCSI_KEY, 0,
                       KEY_READ, &hScsi);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) {
        RcdUninstallDetail("  No legacy RetroCD SCSI keys remain.\n");
        return 0;
    }
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: cannot verify HKLM\\%s (error %ld).\n",
               RCD_ENUM_SCSI_KEY, rc);
        return -1;
    }
    parents = 0;
    rc = RegQueryInfoKeyA(hScsi, NULL, NULL, NULL, &parents, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: cannot enumerate HKLM\\%s (error %ld).\n",
               RCD_ENUM_SCSI_KEY, rc);
        RegCloseKey(hScsi);
        return -1;
    }
    for (i = 0; i < parents; ++i) {
        n = sizeof(parentName);
        rc = RegEnumKeyExA(hScsi, i, parentName, &n, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            printf("ERROR: cannot enumerate a SCSI parent (error %ld).\n", rc);
            RegCloseKey(hScsi);
            return -1;
        }
        rc = RegOpenKeyExA(hScsi, parentName, 0, KEY_READ, &hCd);
        if (rc != ERROR_SUCCESS) {
            printf("ERROR: cannot verify SCSI parent %s (error %ld).\n",
                   parentName, rc);
            RegCloseKey(hScsi);
            return -1;
        }
        children = 0;
        rc = RegQueryInfoKeyA(hCd, NULL, NULL, NULL, &children, NULL, NULL,
                              NULL, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            printf("ERROR: cannot enumerate SCSI parent %s (error %ld).\n",
                   parentName, rc);
            RegCloseKey(hCd);
            RegCloseKey(hScsi);
            return -1;
        }
        if (RcdOldScsiCdParent(parentName)) {
            printf("  REMAINS: HKLM\\%s\\%s (%lu instance(s))\n",
                   RCD_ENUM_SCSI_KEY, parentName, (unsigned long)children);
            ++found;
        }
        for (j = 0; j < children; ++j) {
            n = sizeof(childName);
            rc = RegEnumKeyExA(hCd, j, childName, &n,
                               NULL, NULL, NULL, NULL);
            if (rc != ERROR_SUCCESS) {
                printf("ERROR: cannot enumerate instance in %s (error %ld).\n",
                       parentName, rc);
                RegCloseKey(hCd);
                RegCloseKey(hScsi);
                return -1;
            }
            if (RcdOwnScsiInstance(childName)) {
                if (!RcdOldScsiCdParent(parentName)) {
                    printf("  REMAINS: HKLM\\%s\\%s\\%s\n",
                           RCD_ENUM_SCSI_KEY, parentName, childName);
                }
                ++found;
            }
        }
        RegCloseKey(hCd);
    }
    RegCloseKey(hScsi);
    if (found == 0) RcdUninstallDetail("  No legacy RetroCD SCSI keys remain.\n");
    return found;
}

static int IsRetroCDClassKey(HKEY hKey, const char *desc,
                             const char *markerName, const char *markerData)
{
    if (RegValueContainsExact(hKey, "DriverDesc", desc)) return 1;
    /* Recognize previous driver descriptions during upgrades/removal. */
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.91")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.92")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.91")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.92")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.90")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.90")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.88")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.88")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.87")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.87")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.86")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.86")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.83")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.83")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.82gd6")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.82gd6")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.82")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.82")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.81")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.81")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM Backend 0.78")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.78")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.77-dev2")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.77-dev2")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.76")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.76")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.75")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.75")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.74")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.74")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.73C")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.73C")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.73B")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.73B")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.72")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.72")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.71")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.71")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.70")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.70")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.68")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD WDM ISO/CUE Backend 0.66A5")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.68")) return 1;
    if (RegValueContainsExact(hKey, "DriverDesc", "RetroCD IOS Bridge 0.65")) return 1;
    if (RegValueContainsExact(hKey, markerName, markerData)) return 1;
    return 0;
}

static void PurgeClassEntries(const char *classPath, const char *desc,
                              const char *markerName, const char *markerData)
{
    HKEY hClass;
    HKEY hItem;
    LONG rc;
    DWORD count;
    DWORD i;
    DWORD nameLen;
    char name[256];

    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, classPath, 0,
                       KEY_READ | KEY_WRITE, &hClass);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return;
    if (rc != ERROR_SUCCESS) {
        printf("WARNING: cannot open HKLM\\%s (error %ld).\n", classPath, rc);
        ++gWarnings;
        return;
    }

    count = 0;
    rc = RegQueryInfoKeyA(hClass, NULL, NULL, NULL, &count, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) {
        RegCloseKey(hClass);
        ++gWarnings;
        return;
    }

    i = count;
    while (i > 0) {
        --i;
        nameLen = sizeof(name);
        rc = RegEnumKeyExA(hClass, i, name, &nameLen, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) { ++gWarnings; continue; }

        rc = RegOpenKeyExA(hClass, name, 0, KEY_READ | KEY_WRITE, &hItem);
        if (rc != ERROR_SUCCESS) { ++gWarnings; continue; }

        if (IsRetroCDClassKey(hItem, desc, markerName, markerData)) {
            RegCloseKey(hItem);
            rc = DeleteKeyRecursive(hClass, name);
            if (rc == ERROR_SUCCESS) {
                RcdUninstallDetail("  removed class entry %s\\%s\n", classPath, name);
            } else {
                printf("WARNING: cannot remove class entry %s\\%s (error %ld).\n",
                       classPath, name, rc);
                ++gWarnings;
            }
        } else {
            RegCloseKey(hItem);
        }
    }

    RegCloseKey(hClass);
}

static int FindRenameSection(const char *buf, DWORD size, DWORD *insertPos)
{
    DWORD pos;
    DWORD start;
    DWORD end;
    char line[64];
    DWORD len;

    pos = 0;
    while (pos < size) {
        start = pos;
        while (pos < size && buf[pos] != '\r' && buf[pos] != '\n') ++pos;
        end = pos;
        while (pos < size && (buf[pos] == '\r' || buf[pos] == '\n')) ++pos;

        len = end - start;
        if (len < sizeof(line)) {
            memcpy(line, buf + start, len);
            line[len] = 0;
            if (lstrcmpiA(line, "[Rename]") == 0) {
                *insertPos = pos;
                return 1;
            }
        }
    }
    return 0;
}

static int ScheduleDeleteWinInit(const char *path)
{
    char shortPath[MAX_PATH];
    char winDir[MAX_PATH];
    char iniPath[MAX_PATH];
    char line[MAX_PATH + 16];
    HANDLE hFile;
    DWORD oldSize;
    DWORD got;
    DWORD wrote;
    DWORD insertPos;
    DWORD lineLen;
    DWORD prefixLen;
    DWORD suffixLen;
    char *oldBuf;
    char *newBuf;
    DWORD newSize;
    int found;
    DWORD shortLength;

    shortLength = GetShortPathNameA(path, shortPath, sizeof(shortPath));
    if (shortLength >= sizeof(shortPath))
        return 0;
    if (!shortLength) {
        /* Preserve the Win9x fallback when no 8.3 name is available,
         * but do not schedule an incomplete path for deletion. */
        if ((DWORD)lstrlenA(path) >= sizeof(shortPath))
            return 0;
        lstrcpyA(shortPath, path);
    }

    if (!RcdGetWindowsDirectory(winDir, sizeof(winDir))) return 0;
    if (!JoinPath(iniPath, sizeof(iniPath), winDir, "\\WININIT.INI")) return 0;

    sprintf(line, "NUL=%s\r\n", shortPath);
    lineLen = (DWORD)lstrlenA(line);

    hFile = CreateFileA(iniPath, GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return 0;

    oldSize = GetFileSize(hFile, NULL);
    if (oldSize == 0xFFFFFFFFUL || oldSize > RCD_MAX_WININIT) {
        CloseHandle(hFile);
        return 0;
    }

    oldBuf = (char *)GlobalAlloc(GMEM_FIXED, oldSize + 2);
    if (!oldBuf) {
        CloseHandle(hFile);
        return 0;
    }
    ZeroMemory(oldBuf, oldSize + 2);

    got = 0;
    if (SetFilePointer(hFile, 0, NULL, FILE_BEGIN) != 0 ||
        (oldSize && (!ReadFile(hFile, oldBuf, oldSize, &got, NULL) ||
                     got != oldSize))) {
        GlobalFree(oldBuf);
        CloseHandle(hFile);
        return 0;
    }
    oldSize = got;

    insertPos = 0;
    found = FindRenameSection(oldBuf, oldSize, &insertPos);

    if (found) {
        /* Handle a final [Rename] header without a terminating newline. */
        if (insertPos && oldBuf[insertPos - 1] != '\r' &&
            oldBuf[insertPos - 1] != '\n') {
            memmove(line + 2, line, lineLen + 1);
            line[0] = '\r'; line[1] = '\n';
            lineLen += 2;
        }
        newSize = oldSize + lineLen;
        newBuf = (char *)GlobalAlloc(GMEM_FIXED, newSize + 2);
        if (!newBuf) {
            GlobalFree(oldBuf);
            CloseHandle(hFile);
            return 0;
        }
        prefixLen = insertPos;
        suffixLen = oldSize - insertPos;
        memcpy(newBuf, oldBuf, prefixLen);
        memcpy(newBuf + prefixLen, line, lineLen);
        memcpy(newBuf + prefixLen + lineLen, oldBuf + insertPos, suffixLen);
    } else {
        static const char hdr[] = "\r\n[Rename]\r\n";
        DWORD hdrLen;
        hdrLen = (DWORD)lstrlenA(hdr);
        newSize = oldSize + hdrLen + lineLen;
        newBuf = (char *)GlobalAlloc(GMEM_FIXED, newSize + 2);
        if (!newBuf) {
            GlobalFree(oldBuf);
            CloseHandle(hFile);
            return 0;
        }
        memcpy(newBuf, oldBuf, oldSize);
        memcpy(newBuf + oldSize, hdr, hdrLen);
        memcpy(newBuf + oldSize + hdrLen, line, lineLen);
    }

    wrote = 0;
    if (newSize > RCD_MAX_WININIT ||
        SetFilePointer(hFile, 0, NULL, FILE_BEGIN) != 0 ||
        !WriteFile(hFile, newBuf, newSize, &wrote, NULL) ||
        wrote != newSize || !SetEndOfFile(hFile)) {
        GlobalFree(newBuf);
        GlobalFree(oldBuf);
        CloseHandle(hFile);
        return 0;
    }
    GlobalFree(newBuf);
    GlobalFree(oldBuf);
    CloseHandle(hFile);
    return 1;
}

static int DeleteRetroCDFile(const char *path)
{
    DWORD attr, err;

    attr = GetFileAttributesA(path);
    if (attr == 0xFFFFFFFFUL) {
        err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return 1;
    } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        err = ERROR_DIRECTORY;
    } else {
        if (DeleteFileA(path)) {
            RcdUninstallDetail("  deleted %s\n", path);
            return 1;
        }
        err = GetLastError();
        if (ScheduleDeleteWinInit(path)) {
            RcdUninstallDetail("  scheduled locked file for deletion at next boot: %s\n", path);
            gRestartRequired = 1;
            return 1;
        }
    }
    printf("WARNING: cannot delete %s (error %lu).\n", path, (unsigned long)err);
    ++gWarnings;
    return 0;
}

/* Return 1 present, 0 absent, -1 inaccessible. Directories are not files. */
static int RcdSetupFileState(const char *path)
{
    DWORD attr = GetFileAttributesA(path);
    DWORD error;
    if (attr != 0xFFFFFFFFUL)
        return (attr & FILE_ATTRIBUTE_DIRECTORY) ? -1 : 1;
    error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
}

/* Use the installer's ownership predicate. A foreign named INF and its
 * PNF are not ours. Without the INF an orphan PNF cannot be identified:
 * keep it and report uncertainty rather than deleting an unrelated file. */
static int RcdLocalInfPair(const char *win, int pdr, int remove)
{
    char inf[MAX_PATH], pnf[MAX_PATH];
    int state, compiled, owner;

    if (!JoinPath(inf, sizeof(inf), win, pdr ? "\\INF\\RcdPrt.inf" : "\\INF\\RcdBus.inf") ||
        !JoinPath(pnf, sizeof(pnf), win, pdr ? "\\INF\\RcdPrt.pnf" : "\\INF\\RcdBus.pnf"))
        return -1;
    state = RcdSetupFileState(inf);
    if (state < 0) return -1;
    owner = state ? RcdCacheIsOwnDriverInf(inf, pdr) : 0;
    if (owner < 0) return -1;
    if (state && !owner) {
        RcdUninstallDetail("  Preserving unrelated INF and PNF: %s\n", inf);
        return 0;
    }
    compiled = RcdSetupFileState(pnf);
    if (compiled < 0) return -1;
    if (!state && compiled) {
        printf("WARNING: cannot verify ownership of orphan PNF %s.\n", pnf);
        return -1;
    }
    if (!owner) return 0;
    if (!remove) {
        printf("  REMAINS: %s\n", inf);
        if (compiled) printf("  REMAINS: %s\n", pnf);
        return 1;
    }
    /* Retain the ownership evidence if PNF removal fails. */
    if (!DeleteRetroCDFile(pnf) || !DeleteRetroCDFile(inf)) return -1;
    return 0;
}

static const char *const RcdInstalledBinaries[] = {
    "\\SYSTEM32\\DRIVERS\\RcdBus.sys", "\\SYSTEM\\IOSUBSYS\\RcdPrt.pdr"
};

static void DeleteInstalledFiles(void)
{
    char win[MAX_PATH], path[MAX_PATH];
    unsigned i;
    if (!RcdGetWindowsDirectory(win, sizeof(win))) {
        puts("WARNING: cannot determine Windows directory.");
        ++gWarnings;
        return;
    }
    RcdUninstallDetail("Removing RetroCD files...\n");
    for (i = 0; i < sizeof(RcdInstalledBinaries)/sizeof(RcdInstalledBinaries[0]); ++i) {
        if (JoinPath(path, sizeof(path), win, RcdInstalledBinaries[i]))
            DeleteRetroCDFile(path);
        else ++gWarnings;
    }
    for (i = 0; i < 2; ++i) {
        if (RcdLocalInfPair(win, (int)i, 1) != 0) {
            puts("WARNING: local RetroCD INF/PNF cleanup incomplete.");
            ++gWarnings;
        }
    }
}

/* /CHECK is intended after reboot, when WININIT.INI has executed. */
static int CheckRetroCDInstalledFileRemnants(void)
{
    unsigned i;
    char win[MAX_PATH], path[MAX_PATH];
    int found = 0, failed = 0, state;
    if (!RcdGetWindowsDirectory(win, sizeof(win))) return -1;
    for (i = 0; i < sizeof(RcdInstalledBinaries)/sizeof(RcdInstalledBinaries[0]); ++i) {
        if (!JoinPath(path, sizeof(path), win, RcdInstalledBinaries[i])) return -1;
        state = RcdSetupFileState(path);
        if (state > 0) {
            printf("  REMAINS: %s\n", path);
            found = 1;
        } else if (state < 0) failed = 1;
    }
    for (i = 0; i < 2; ++i) {
        state = RcdLocalInfPair(win, (int)i, 0);
        if (state > 0) found = 1;
        if (state < 0) failed = 1;
    }
    return failed ? -1 : found;
}

/* Check only the RetroCD-owned settings roots, not Windows' shared
 * Explorer policy or shared Run key. */
static int CheckRetroCDSettingsRemnants(void)
{
    HKEY h;
    LONG rc;
    int found;
    found = 0;
    rc = RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\RetroCD", 0, KEY_READ, &h);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(h);
        printf("  REMAINS: HKCU\\Software\\RetroCD\n");
        ++found;
    } else if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND)
        return -1;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\RetroCD", 0, KEY_READ, &h);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(h);
        printf("  REMAINS: HKLM\\Software\\RetroCD\n");
        ++found;
    } else if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND)
        return -1;
    return found;
}

/* Read-only preflight, using the same ownership tests as deletion.
 * 1 = at least one known component, 0 = none, -1 = cannot verify absence.
 * Never infer installation from the unpacked distribution directory or
 * from shared Windows policy/Run keys themselves. */
static int RcdCheckOwnedKey(HKEY root, const char *path)
{
    HKEY key;
    LONG rc;
    rc = RegOpenKeyExA(root, path, 0, KEY_READ, &key);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(key);
        RcdUninstallDetail("  REMAINS: %s\n", path);
        return 1;
    }
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    printf("WARNING: cannot inspect registry key %s (%ld).\n", path, rc);
    return -1;
}

static int RcdCheckNamedValue(HKEY root, const char *path, const char *name)
{
    HKEY key;
    LONG rc;
    DWORD size = 0;
    rc = RegOpenKeyExA(root, path, 0, KEY_QUERY_VALUE, &key);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS) return -1;
    rc = RegQueryValueExA(key, name, NULL, NULL, NULL, &size);
    RegCloseKey(key);
    if (rc == ERROR_SUCCESS) {
        RcdUninstallDetail("  REMAINS: %s\\%s (%s).\n", path, name,
                           root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU");
        return 1;
    }
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    return -1;
}

static int RcdDeleteNamedValue(HKEY root, const char *path, const char *name)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(root, path, 0, KEY_SET_VALUE, &key);
    if (rc == ERROR_SUCCESS) {
        rc = RegDeleteValueA(key, name);
        RegCloseKey(key);
    }
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND ||
           rc == ERROR_PATH_NOT_FOUND;
}

static int RcdRestoreOwnedAutoRun(void)
{
    DWORD owned;
    if (!RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL, &owned, NULL) ||
        (owned && !RcdArChange(owned, 0, 0))) {
        puts("ERROR: could not restore AutoRun; uninstall aborted.");
        return 0;
    }
    return 1;
}

/* Same depth and matching rules as PurgeEnumChildren. */
static int RcdCheckEnumChildren(HKEY parent, int depth)
{
    DWORD count;
    DWORD i;
    DWORD n;
    char name[256];
    HKEY child;
    LONG rc;
    int result;
    int failed;
    if (depth > 8) return 0;
    rc = RegQueryInfoKeyA(parent, NULL, NULL, NULL, &count, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) return -1;
    failed = 0;
    for (i = 0; i < count; ++i) {
        n = sizeof(name);
        rc = RegEnumKeyExA(parent, i, name, &n, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            failed = 1;
            continue;
        }
        rc = RegOpenKeyExA(parent, name, 0, KEY_READ, &child);
        if (rc != ERROR_SUCCESS) {
            failed = 1;
            continue;
        }
        if (IsRetroCDEnumKey(child)) {
            RcdUninstallDetail("  REMAINS: matching RetroCD Enum key %s\n", name);
            result = 1;
        } else {
            result = RcdCheckEnumChildren(child, depth + 1);
        }
        RegCloseKey(child);
        if (result > 0) return 1;
        if (result < 0) failed = 1;
    }
    return failed ? -1 : 0;
}

static int RcdCheckOtherEnum(void)
{
    HKEY key;
    LONG rc;
    int result;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum", 0, KEY_READ, &key);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS) return -1;
    result = RcdCheckEnumChildren(key, 0);
    RegCloseKey(key);
    return result;
}

static int RcdCheckClassEntries(const char *path, const char *desc,
                                const char *marker, const char *value)
{
    HKEY key;
    HKEY item;
    LONG rc;
    DWORD i;
    DWORD count;
    DWORD n;
    char name[256];
    int failed;
    int match;

    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return 0;
    if (rc != ERROR_SUCCESS) return -1;
    rc = RegQueryInfoKeyA(key, NULL, NULL, NULL, &count, NULL, NULL,
                          NULL, NULL, NULL, NULL, NULL);
    if (rc != ERROR_SUCCESS) {
        RegCloseKey(key);
        return -1;
    }
    failed = 0;
    for (i = 0; i < count; ++i) {
        n = sizeof(name);
        rc = RegEnumKeyExA(key, i, name, &n, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) {
            failed = 1;
            continue;
        }
        rc = RegOpenKeyExA(key, name, 0, KEY_READ, &item);
        if (rc != ERROR_SUCCESS) {
            failed = 1;
            continue;
        }
        match = IsRetroCDClassKey(item, desc, marker, value);
        RegCloseKey(item);
        if (match) {
            RcdUninstallDetail("  REMAINS: HKLM\\%s\\%s\n", path, name);
            RegCloseKey(key);
            return 1;
        }
    }
    RegCloseKey(key);
    return failed ? -1 : 0;
}

/* Same two cache locations and content checks as INF_CACHE.H cleanup.
 * Read only: no attributes changed, no files removed. */
static int RcdCheckCachePattern(const char *mask)
{
    char folder[MAX_PATH];
    char path[MAX_PATH];
    char *slash;
    WIN32_FIND_DATAA fd;
    HANDLE search;
    DWORD error;
    int match;
    int failed;

    lstrcpynA(folder, mask, sizeof(folder));
    slash = strrchr(folder, '\\');
    if (!slash) return -1;
    slash[1] = 0;
    search = FindFirstFileA(mask, &fd);
    if (search == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ||
               error == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    failed = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!RcdCacheJoin(path, sizeof(path), folder, fd.cFileName)) {
            failed = 1;
            continue;
        }
        match = RcdCacheIsOwnPdrInf(path);
        if (match == 0) match = RcdCacheIsOwnBusInf(path);
        if (match > 0) {
            RcdUninstallDetail("  REMAINS: cached INF %s\n", path);
            FindClose(search);
            return 1;
        }
        if (match < 0) failed = 1;
    } while (FindNextFileA(search, &fd));
    error = GetLastError();
    FindClose(search);
    return failed || error != ERROR_NO_MORE_FILES ? -1 : 0;
}

static int RcdCheckCachedInfs(void)
{
    char win[MAX_PATH];
    char mask[MAX_PATH];
    int other;
    int oem;
    if (!RcdGetWindowsDirectory(win, sizeof(win))) return -1;
    if (!RcdCacheJoin(mask, sizeof(mask), win, "\\INF\\OTHER\\*.INF"))
        return -1;
    other = RcdCheckCachePattern(mask);
    if (!RcdCacheJoin(mask, sizeof(mask), win, "\\INF\\OEM*.INF"))
        return -1;
    oem = RcdCheckCachePattern(mask);
    if (other > 0 || oem > 0) return 1;
    return other < 0 || oem < 0 ? -1 : 0;
}

static int RcdCheckLiveControl(void)
{
    HANDLE h;
    DWORD error;
    h = OpenRetroCDControl();
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        RcdUninstallDetail("  REMAINS: active RetroCD control device.\n");
        return 1;
    }
    error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return 0;
    printf("WARNING: cannot inspect RetroCD control device (%lu).\n",
           (unsigned long)error);
    return -1;
}

static int RcdUninstallPresence(int check)
{
    int result;
    int failed = 0, found = 0;
    /* Preflight can stop on proof of presence; /CHECK visits every category. */
#define RCD_PRESENCE_TEST(expr) \
    do { result = (expr); if (result > 0) { found = 1; if (!check) return 1; } \
         if (result < 0) { failed = 1; if (check) puts("WARNING: check incomplete: " #expr); } } while (0)
    RCD_PRESENCE_TEST(CheckRetroCDRootBindingRemains());
    RCD_PRESENCE_TEST(CheckRetroCDInstalledFileRemnants());
    RCD_PRESENCE_TEST(CheckRetroCDSettingsRemnants());
    RCD_PRESENCE_TEST(RcdCheckNamedValue(HKEY_LOCAL_MACHINE, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME));
    RCD_PRESENCE_TEST(RcdCheckNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME));
    RCD_PRESENCE_TEST(RcdCheckNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_GUI_RUN_NAME));
    RCD_PRESENCE_TEST(RcdCheckOwnedKey(HKEY_LOCAL_MACHINE,
                                     "Enum\\PCI\\RCDPRT&0&0&0"));
    RCD_PRESENCE_TEST(RcdCheckOwnedKey(HKEY_LOCAL_MACHINE,
                                     "Enum\\PCI\\RCDPRT&0000"));
    RCD_PRESENCE_TEST(CheckRetroCDPciIosRemnants());
    RCD_PRESENCE_TEST(CheckRetroCDScsiRemnants());
    RCD_PRESENCE_TEST(RcdCheckClassEntries(RCD_CLASS_SYSTEM, RCD_BUS_DESC,
                                         "NTMPDriver", "rcdbus.sys"));
    RCD_PRESENCE_TEST(RcdCheckClassEntries(RCD_CLASS_SCSI, RCD_PRT_DESC,
                                         "PortDriver", "rcdprt.pdr"));
    RCD_PRESENCE_TEST(RcdCheckOtherEnum());
    RCD_PRESENCE_TEST(RcdCheckCachedInfs());
    RCD_PRESENCE_TEST(RcdCheckLiveControl());
#undef RCD_PRESENCE_TEST
    return found ? 1 : (failed ? -1 : 0);
}

#include "NT_UNINSTALL.H"

int main(int argc, char **argv)
{
    RCD_CFGMGR cfg;
    int win95;
    int scsiRemains;
    int pciIosRemains;
    int rootRemains;
    int cachedPdrRemoved;
    char winDir[MAX_PATH];
    char verbose[16];
    DWORD verboseLen;
    DWORD ntVersion = RcdNtMajorVersion();
    int check = argc == 2 && (lstrcmpiA(argv[1], "/CHECK") == 0 ||
                              lstrcmpiA(argv[1], "-CHECK") == 0);

    verbose[0] = 0;
    verboseLen = GetEnvironmentVariableA("RETROCD_UNINSTALL_VERBOSE",
                                          verbose, sizeof(verbose));
    if (verboseLen && verboseLen < sizeof(verbose) &&
        (strcmp(verbose, "1") == 0 || _stricmp(verbose, "ON") == 0))
        gRcdUninstallVerbose = 1;

    if (argc != 1 && !check) {
        puts("Usage: Uninstall.exe [/CHECK]");
        return PauseAndReturn(1);
    }

    if (check)
        printf("RetroCD " RCD_VERSION_STRING " removal check (read only)\n");
    else
        printf("RetroCD " RCD_VERSION_STRING " uninstaller\n");

    if (ntVersion) {
        if (ntVersion == 4)
            return RcdNtUninstall(check);
        puts("The RetroCD NT driver targets Windows NT 4.0.");
        return PauseAndReturn(1);
    }

    if (check) {
        gRcdUninstallEndState = RCD_UNINSTALL_CHECK;
        gRcdUninstallVerbose = 1;
        if (RcdUninstallPresence(1) == 0) {
            puts("No RetroCD devices, files or settings remain.");
            return PauseAndReturn(0);
        }
        return PauseAndReturn(1);
    }

    win95 = RcdSetupIsWin9xVersion(0);

    printf("-------------------\n");
    printf("This removes RetroCD devices, drivers and settings.\n");

    {
        int present;
        present = RcdUninstallPresence(0);
        if (present == 0) {
            gRcdUninstallEndState = RCD_UNINSTALL_NOT_INSTALLED;
            printf("RetroCD is not installed.\n");
            return PauseAndReturn(0);
        }
        if (present < 0) {
            printf("ERROR: cannot safely verify whether RetroCD is installed.\n");
            return PauseAndReturn(1);
        }
    }

    if (!ConfirmUninstall()) {
        gRcdUninstallEndState = RCD_UNINSTALL_CANCELLED;
        printf("\nUninstall cancelled. No changes were made.\n");
        return PauseAndReturn(0);
    }

    printf("Removing RetroCD...\n");

    /* 0.68: restore the ORIGINAL per-letter AutoRun policy FIRST,
     * before stopping devices or removing driver files. Restore only
     * bits which RetroCD recorded as its own; preserve user policy.
     * If registry restoration fails, do not start device teardown.
     */
    if (!RcdRestoreOwnedAutoRun()) return PauseAndReturn(1);

    if (!StopRetroCDTargets()) {
        printf("\nUninstall stopped before PnP/registry cleanup.\n");
        printf("The live RetroCD driver was left intact to avoid a partial uninstall.\n");
        return PauseAndReturn(1);
    }

    if (!RcdOpenConfigMgr(&cfg)) {
        printf("\nUninstall stopped: Windows Configuration Manager is unavailable "
               "(error %lu).\n", (unsigned long)GetLastError());
        return PauseAndReturn(1);
    }

    Win95RemoveIosChildFirst(&cfg);

    if (!RemoveRetroCDDevNode(&cfg)) {
        RcdCloseConfigMgr(&cfg);
        printf("\nUninstall stopped before registry/file cleanup.\n");
        printf("RCDBUS is still active; no live-driver registry keys were deleted.\n");
        return PauseAndReturn(1);
    }
    RcdCloseConfigMgr(&cfg);

    /* Give Win9x PnP/IOS a moment to release the dynamic drivers. */
    Sleep(500);

    PurgeRetroCDEnumKeys();
    /* RetroCD PCI parent keys can remain on Win95, Win98 and ME. */
    PruneEmptyRetroCDPciParents();
    rootRemains = CheckRetroCDRootBindingRemains();
    if (rootRemains != 0) {
        printf("WARNING: RetroCD root registry cleanup is incomplete.\n");
        ++gWarnings;
        gRestartRequired = 1;
    }
    pciIosRemains = CheckRetroCDPciIosRemnants();
    if (pciIosRemains != 0) {
        printf("WARNING: RetroCD IOS Bridge Enum binding still present.\n");
        ++gWarnings;
        gRestartRequired = 1;
    }
    PurgeRetroCDScsiInstances();
    scsiRemains = CheckRetroCDScsiRemnants();
    if (scsiRemains != 0) {
        printf("WARNING: legacy RetroCD SCSI cleanup is incomplete.\n");
        ++gWarnings;
        gRestartRequired = 1;
    }

    RcdUninstallDetail("Cleaning RetroCD driver/class registry entries...\n");
    PurgeClassEntries(RCD_CLASS_SYSTEM, RCD_BUS_DESC,
                      "NTMPDriver", "rcdbus.sys");
    PurgeClassEntries(RCD_CLASS_SCSI, RCD_PRT_DESC,
                      "PortDriver", "rcdprt.pdr");

    /* Remove only content-verified RetroCD bus/PDR INFs from the OEM
     * cache on all supported Win9x versions. Do not clear system indices. */
    cachedPdrRemoved = 0;
    if (!RcdGetWindowsDirectory(winDir, sizeof(winDir)) ||
        !RcdPurgeCachedDriverInfsWin9x(winDir, &cachedPdrRemoved)) {
        printf("WARNING: cached RetroCD INF cleanup incomplete.\n");
        ++gWarnings;
    } else if (cachedPdrRemoved) {
        RcdUninstallDetail("  removed %d cached RetroCD driver INF(s).\n",
                           cachedPdrRemoved);
    }

    {
        LONG result;
        if (!RcdDeleteNamedValue(HKEY_LOCAL_MACHINE, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME)) {
            puts("WARNING: could not remove RetroCD tray startup entry.");
            ++gWarnings;
        }
        if (!RcdDeleteNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME)) {
            puts("WARNING: could not remove user tray startup entry.");
            ++gWarnings;
        }

        if (!RcdDeleteNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_GUI_RUN_NAME)) {
            puts("WARNING: could not remove GUI startup entry.");
            ++gWarnings;
        }

        /* AutoRun ownership bits have already been restored above.
         * Delete the dedicated RetroCD settings tree, including nonempty
         * Tray and AutoRun subkeys (RegDeleteKey alone cannot do this). */
        result = DeleteKeyRecursive(HKEY_CURRENT_USER, "Software\\RetroCD");
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND &&
            result != ERROR_PATH_NOT_FOUND) {
            printf("WARNING: could not remove RetroCD user settings (%ld).\n",
                   result);
            ++gWarnings;
        }
        result = DeleteKeyRecursive(HKEY_LOCAL_MACHINE, "Software\\RetroCD");
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND &&
            result != ERROR_PATH_NOT_FOUND) {
            printf("WARNING: could not remove RetroCD machine settings (%ld).\n",
                   result);
            ++gWarnings;
        }
    }

    DeleteInstalledFiles();

    /* Keep result dialogs consistent on Win95, Win98 and ME. Even when
     * devices are unloaded and files deleted immediately, a restart is
     * required before installing a new version or assuming IOS has fully
     * released its state. Do not change OS-specific PnP teardown here. */
    gRestartRequired = 1;

    if (scsiRemains == 0 && gWarnings == 0) {
        printf("\nRetroCD removed successfully.\n");
    } else {
        printf("\nRetroCD uninstall finished with warnings; verify after reboot.\n");
    }
    printf("Restart Windows to complete RetroCD removal.\n");
    gRcdUninstallEndState = RCD_UNINSTALL_COMPLETED;
    return PauseAndReturn(gWarnings ? 1 : 0);
}
