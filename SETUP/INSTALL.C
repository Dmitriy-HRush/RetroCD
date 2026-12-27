/* RetroCD automatic installer for Windows 95/98/ME.
 *
 * Windows 95: native CONFIGMG and direct RCDBUS registry binding.
 * Windows 98/ME: system Configuration Manager and SetupAPI.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <stdio.h>
#include <string.h>
#include "..\CONTROL\AUTORUN_POLICY.H"
#include "..\CONTROL\AUTORUN_SCAN.H"
#include "..\CONTROL\CONFIG_MANAGER_9X.H"
#include "INF_CACHE.H"
#include "WIN95_ENUM_FIX.H"
#include "SETUP_DIALOG_TEXT.H"
#include "SETUP_DIALOG.H"
#include "SETUP_COMMON.H"

#ifndef CM_LOCATE_DEVNODE_NORMAL
#define CM_LOCATE_DEVNODE_NORMAL 0x00000000
#endif
#ifndef CM_CREATE_DEVNODE_NO_WAIT_INSTALL
#define CM_CREATE_DEVNODE_NO_WAIT_INSTALL 0x00000001
#endif
#ifndef CR_SUCCESS
#define CR_SUCCESS 0x00000000
#endif
#ifndef CR_ALREADY_SUCH_DEVNODE
#define CR_ALREADY_SUCH_DEVNODE 0x00000010
#endif
#ifndef SPDRP_HARDWAREID
#define SPDRP_HARDWAREID 0x00000001
#endif
#ifndef DI_QUIETINSTALL
#define DI_QUIETINSTALL 0x00800000L
#endif
#ifndef DI_ENUMSINGLEINF
#define DI_ENUMSINGLEINF 0x00010000L
#endif
#ifndef SPDIT_COMPATDRIVER
#define SPDIT_COMPATDRIVER 0x00000002
#endif
#include "..\GENERAL\RCD_CONTROL_CODES.H"
#include "..\CONTROL\WIN9X_REMOVE.H"


#define RCD_HWID       "RCDBUS"
#define RCD_ROOT_ID    "ROOT\\RCDBUS\\0000"
#define RCD_DESC       "RetroCD WDM Backend " RCD_VERSION_STRING

/* D25: concise installer by default; enable stage-by-stage diagnostics
 * with SET RETROCD_INSTALL_VERBOSE=1 before running Install.exe. */
static int gRcdInstallVerbose=0;
/* Distinguish successful completion from a user choosing No (both return 0).
 * The Win95 final dialog must require a reboot only after actual success. */
static int gRcdInstallSucceeded=0;
static int gRcdInstallNeedsRestart=0;
/* Keep the exact failing stage visible in Win9x GUI/console diagnostics. */
static const char *gRcdInstallStage="initialization";
/* A live Win98 bridge is not an installation failure if the temporary
 * CD-ROM remains visible during delayed IOS/Win32 notification. */
static int gRcdWin98CleanupPending=0;
/* WinME commits the new root device on reboot; never wait for live PnP. */
static int gRcdMeHardwarePending=0;
/* The native Win95 PnP wizard owns a newly enumerated IOS child. */
static int gRcdWin95IosPending=0;
/* Read-only preflight detected an existing RetroCD installation. */
static int gRcdPreviousDriverPresent=0;

/* A Win98/ME update can replace files while the already-installed IOS
 * Bridge remains active. Do not forcibly rebind a working child through
 * SetupAPI: selecting the INF again may fail despite a healthy driver.
 * Check the live bridge handshake, not merely the presence of its devnode.
 * Updated binaries still require a restart to replace resident code. */
static int RcdIsWorkingBridge98(void)
{
    DWORD diag[64], got;
    HANDLE h;
    BOOL ok;
    h=CreateFileA("\\\\.\\RetroCDDiag", GENERIC_READ|GENERIC_WRITE,
                  FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                  0, NULL);
    if (h==INVALID_HANDLE_VALUE) return 0;
    ZeroMemory(diag,sizeof(diag));
    got=0;
    ok=DeviceIoControl(h,IOCTL_RCD_GET_DIAG,NULL,0,diag,sizeof(diag),
                       &got,NULL);
    CloseHandle(h);
    return ok && got>=8*sizeof(DWORD) &&
           diag[5]!=0 && diag[6]!=0 && diag[7]!=0;
}

/* Win98 can enumerate the bootstrap CD-ROM after the bridge handshake.
 * Bound the observation, not the native synchronous IOCTL itself. */
static int RcdWaitInitialCdrom(DWORD previousDrives, DWORD *letterOut)
{
    DWORD mask, letter, started;
    int reported = 0, bridgeReady = 0;
    char root[4];

    started = GetTickCount();
    do {
        if (!bridgeReady) bridgeReady = RcdIsWorkingBridge98();
        if (bridgeReady) {
            mask = GetLogicalDrives() & ~previousDrives;
            for (letter = 2; letter < 26; ++letter) {
                if ((mask & (1UL << letter)) == 0) continue;
                root[0] = (char)('A' + letter);
                root[1] = ':';
                root[2] = '\\';
                root[3] = 0;
                if (GetDriveTypeA(root) == DRIVE_CDROM) {
                    *letterOut = letter;
                    return 1;
                }
            }
        }
        if (!reported && GetTickCount() - started >= 20000UL) {
            puts("Still waiting for Windows to initialize the virtual CD-ROM.");
            reported = 1;
        }
        Sleep(250);
    } while (GetTickCount() - started < 120000UL);
    return 0;
}

/* Confirm that IOS/Win32 has removed the initial drive before saying that
 * installation is complete.  The kernel's unit mask alone is insufficient. */
static int RcdWaitInitialCdromGone(DWORD letter, DWORD timeoutMs)
{
    DWORD started;
    DWORD mask;
    char root[4];

    if (letter >= 26)
        return 0;

    root[0] = (char)('A' + letter);
    root[1] = ':';
    root[2] = '\\';
    root[3] = 0;
    started = GetTickCount();
    while (GetTickCount() - started < timeoutMs) {
        mask = GetLogicalDrives();
        if ((mask & (1UL << letter)) == 0 ||
            GetDriveTypeA(root) != DRIVE_CDROM)
            return 1;
        Sleep(250);
    }
    return 0;
}

/* Only called for a root devnode created by this very installer run.
 * Target zero is the one temporary drive published on a clean Win98 install. */
static int RcdRemoveInitialDrive(void)
{
    DWORD req[2];
    HANDLE h;
    BOOL ok;

    h = CreateFileA("\\\\.\\RetroCDDiag", GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        printf("ERROR: RetroCD control device is not available for bootstrap cleanup.\n");
        return 0;
    }
    req[0] = 0;           /* initial target */
    req[1] = 0xFFFFFFFFUL; /* automatic assigned drive letter */
    ok = RcdRemoveDrive9x(h, req, sizeof(req));
    if (!ok) {
        printf("ERROR: cannot remove temporary RetroCD drive (error %lu).\n",
               (unsigned long)GetLastError());
    }
    CloseHandle(h);
    return ok ? 1 : 0;
}

/* ------------------------------------------------------------
 * Common helpers
 * ------------------------------------------------------------ */

static int GetExeDir(char *out, DWORD cch)
{
    DWORD n;
    char *q;

    n = GetModuleFileNameA(NULL, out, cch);
    if (!n || n >= cch) return 0;

    q = out + lstrlenA(out);
    while (q > out && q[-1] != '\\' && q[-1] != '/') --q;
    *q = 0;
    return 1;
}

static int CopyRequired(const char *src, const char *dst)
{
    DWORD attrs;
    DWORD err;

    if (GetFileAttributesA(src) == 0xFFFFFFFFUL) {
        printf("ERROR: required file not found: %s\n", src);
        return 0;
    }

    attrs = GetFileAttributesA(dst);
    if (attrs != 0xFFFFFFFFUL) {
        if (attrs & (FILE_ATTRIBUTE_READONLY |
                     FILE_ATTRIBUTE_HIDDEN |
                     FILE_ATTRIBUTE_SYSTEM)) {
            SetFileAttributesA(dst, FILE_ATTRIBUTE_NORMAL);
        }

        if (!DeleteFileA(dst)) {
            err = GetLastError();
            if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
                if (!CopyFileA(src, dst, FALSE)) {
                    printf("ERROR: cannot replace %s (error %lu).\n",
                           dst, (unsigned long)GetLastError());
                    return 0;
                }
                if (gRcdInstallVerbose) printf("  %s (replaced)\n", dst);
                return 1;
            }
        }
    }

    if (!CopyFileA(src, dst, FALSE)) {
        printf("ERROR: cannot copy %s -> %s (error %lu).\n",
               src, dst, (unsigned long)GetLastError());
        return 0;
    }

    if (gRcdInstallVerbose) printf("  %s%s\n", dst, attrs != 0xFFFFFFFFUL ? " (replaced)" : "");
    return 1;
}

/* Pre-stage Win95's exact-ID IOS Bridge INF before the root bus is
 * enumerated. OSR2 retains third-party driver INFs under INF\\OTHER.
 * This does not delete/rename Win95's global driver index files.
 * Only write to our own reserved cache name. */
static int RcdPrestagePdrInf95(const char *win, const char *infPath)
{
    char dir[MAX_PATH];
    char destination[MAX_PATH];
    DWORD attrs;
    DWORD err;

    if (!JoinPath(dir, sizeof(dir), win, "\\INF\\OTHER") ||
        !JoinPath(destination, sizeof(destination), dir,
                  "\\RetroCDRcdPrt.inf")) {
        printf("ERROR: Win95 IOS Bridge INF cache path is too long.\n");
        return 0;
    }
    if (!CreateDirectoryA(dir, NULL)) {
        err = GetLastError();
        if (err != ERROR_ALREADY_EXISTS) {
            printf("ERROR: cannot create Win95 INF cache directory (error %lu).\n",
                   (unsigned long)err);
            return 0;
        }
    }
    attrs = GetFileAttributesA(destination);
    if (attrs != 0xFFFFFFFFUL &&
        RcdCacheIsOwnPdrInf(destination) != 1) {
        printf("ERROR: refusing to replace unrelated Win95 INF: %s\n",
               destination);
        return 0;
    }
    if (!CopyRequired(infPath, destination))
        return 0;
    if (gRcdInstallVerbose)
        printf("Win95 exact-ID IOS Bridge INF pre-staged before PnP discovery.\n");
    return 1;
}


/* Preflight: detect old, current and incomplete driver installations.
 * Return 1 if installed, 0 if absent, -1 if state cannot be read.
 * No filesystem/registry changes are made. */
/* Enum\\Root\\RCDBUS and Enum\\PCI\\RCDPRT are *containers*.
 * Windows 95 can leave their empty keys behind after a clean uninstall.
 * Only actual child instance keys count as an installed PnP device. */
static int RcdCheckInstalledRegistryKey(const char *path)
{
    HKEY key;
    LONG rc;
    DWORD subkeys;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return 0;
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: registry preflight failed for %s (%ld).\n",
               path, rc);
        return -1;
    }
    subkeys = 0;
    rc = RegQueryInfoKeyA(key, NULL, NULL, NULL, &subkeys,
                          NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: cannot enumerate RetroCD PnP instances at %s (%ld).\n",
               path, rc);
        return -1;
    }
    if (subkeys && gRcdInstallVerbose)
        printf("Previous RetroCD PnP instance under: %s\n", path);
    return subkeys != 0 ? 1 : 0;
}

static int RcdCheckInstalledFile(const char *win, const char *suffix)
{
    char path[MAX_PATH];
    DWORD attr;
    DWORD err;
    if (!JoinPath(path, sizeof(path), win, suffix)) return -1;
    attr = GetFileAttributesA(path);
    if (attr != 0xFFFFFFFFUL) {
        if (gRcdInstallVerbose)
            printf("Previous RetroCD binary remains: %s\n", path);
        return 1;
    }
    err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
        return 0;
    printf("ERROR: file preflight failed for %s (%lu).\n",
           path, (unsigned long)err);
    return -1;
}

static int RcdPreviousDriverPresent(const char *win)
{
    static const char *const keys[] = {
        "Enum\\Root\\RCDBUS",
        "Enum\\PCI\\RCDPRT&0&0&0",
        "Enum\\PCI\\RCDPRT&0000"
    };
    /* A cached INF alone is not an installed driver. Keep the live
     * SYS/PDR checks; pre-existing RetroCD-owned INFs may be refreshed
     * only after this preflight has confirmed that no driver is active. */
    static const char *const paths[] = {
        "\\SYSTEM32\\DRIVERS\\RcdBus.sys",
        "\\SYSTEM\\IOSUBSYS\\RcdPrt.pdr"
    };
    DWORD i;
    int result;
    DWORD err;
    HANDLE h;

    h = CreateFileA("\\\\.\\RetroCDDiag", GENERIC_READ,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        if (gRcdInstallVerbose)
            printf("Previous RetroCD control device is still active.\n");
        return 1;
    }
    err = GetLastError();
    if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION)
        return 1;
    for (i = 0; i < sizeof(keys)/sizeof(keys[0]); ++i) {
        result = RcdCheckInstalledRegistryKey(keys[i]);
        if (result != 0) return result;
    }
    for (i = 0; i < sizeof(paths)/sizeof(paths[0]); ++i) {
        result = RcdCheckInstalledFile(win, paths[i]);
        if (result != 0) return result;
    }
    return 0;
}

/* Validate source package files before any setup mutation. */
static int RcdSetupRequiredFile(const char *path)
{
    WIN32_FIND_DATAA data;
    HANDLE search = FindFirstFileA(path, &data);
    if (search != INVALID_HANDLE_VALUE) {
        FindClose(search);
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            (data.nFileSizeHigh || data.nFileSizeLow))
            return 1;
    }
    printf("ERROR: missing, empty or invalid required file: %s\n", path);
    return 0;
}

/* Copy via an owned temporary file; never overwrite an existing target. */
static DWORD RcdSetupCopyFreshFile(const char *source, const char *destination)
{
    char directory[MAX_PATH], temporary[MAX_PATH];
    char *separator;
    DWORD error;

    if (strlen(destination) >= sizeof(directory)) return ERROR_FILENAME_EXCED_RANGE;
    strcpy(directory, destination);
    separator = strrchr(directory, '\\');
    if (!separator) return ERROR_INVALID_NAME;
    *separator = 0;
    if (!GetTempFileNameA(directory, "RCD", 0, temporary))
        return GetLastError();

    if (CopyFileA(source, temporary, FALSE) &&
        SetFileAttributesA(temporary, FILE_ATTRIBUTE_NORMAL) &&
        MoveFileA(temporary, destination))
        return ERROR_SUCCESS;

    error = GetLastError();
    SetFileAttributesA(temporary, FILE_ATTRIBUTE_NORMAL);
    if (!DeleteFileA(temporary))
        printf("Cannot remove temporary file %s (error %lu).\n",
               temporary, GetLastError());
    return error;
}

/* Extra protection against files appearing after preflight. */
static int RcdCopyFreshDriverFile(const char *src, const char *dst)
{
    DWORD attr;
    DWORD err;
    if (GetFileAttributesA(src) == 0xFFFFFFFFUL) {
        printf("ERROR: required file not found: %s\n", src);
        return 0;
    }
    attr = GetFileAttributesA(dst);
    if (attr != 0xFFFFFFFFUL) {
        printf("ERROR: existing RetroCD file: %s\n", dst);
        return 0;
    }
    err = GetLastError();
    if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
        printf("ERROR: cannot inspect %s (%lu).\n", dst, (unsigned long)err);
        return 0;
    }
    err = RcdSetupCopyFreshFile(src, dst);
    if (err != ERROR_SUCCESS) {
        printf("ERROR: cannot create %s (%lu).\n", dst,
               (unsigned long)err);
        return 0;
    }
    if (gRcdInstallVerbose) printf("  %s (new)\n", dst);
    return 1;
}

/* INF metadata is not a resident driver. After verifying no existing
 * PnP instances or SYS/PDR files, allow replacement of *only* an INF
 * that can be identified as RetroCD's own. Never overwrite a foreign INF. */
static int RcdCheckOwnDriverInfDestination(const char *dst, int pdr)
{
    DWORD attr, err;
    attr = GetFileAttributesA(dst);
    if (attr == 0xFFFFFFFFUL) {
        err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return 1;
        printf("ERROR: cannot inspect INF %s (%lu).\n", dst, (unsigned long)err);
        return 0;
    }
    if ((attr & FILE_ATTRIBUTE_DIRECTORY) ||
        RcdCacheIsOwnDriverInf(dst, pdr) != 1) {
        printf("ERROR: refusing to overwrite unrelated or unreadable INF: %s\n", dst);
        return 0;
    }
    return 2;
}

static int RcdCopyOwnDriverInf(const char *src, const char *dst, int pdr)
{
    int state = RcdCheckOwnDriverInfDestination(dst, pdr);
    if (!state) return 0;
    if (state == 1) return RcdCopyFreshDriverFile(src, dst);
    return CopyRequired(src, dst);
}

/* Check required runtime components before touching registry or driver files.
 * Win95 WDM needs NTKERN from the USB Supplement (OSR2.1/2.5).
 * RetroCD CD-DA uses the DirectSound 5-compatible interface.
 */
static int RcdCheckPrerequisites(const char *win, int win95)
{
    char path[MAX_PATH];
    DWORD attrs;
    HKEY key;
    LONG rc;
    char version[64];
    DWORD type;
    DWORD bytes;
    unsigned int major, minor, revision, build;
    char extra;
    HMODULE dsound;
    FARPROC create;

    if (win95) {
        if (!JoinPath(path, sizeof(path), win,
                      "\\SYSTEM\\VMM32\\NTKERN.VXD")) {
            printf("ERROR: Windows path is too long for NTKERN check.\n");
            return 0;
        }
        attrs = GetFileAttributesA(path);
        if (attrs == 0xFFFFFFFFUL || (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            printf("ERROR: NTKERN.VXD is missing.\n");
            printf("Install the Windows 95 OSR2 USB Supplement (USBSUPP)\n");
            printf("and restart Windows before installing RetroCD.\n");
            return 0;
        }
    }

    version[0] = 0;
    bytes = sizeof(version);
    type = 0;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectX",
                       0, KEY_QUERY_VALUE, &key);
    if (rc == ERROR_SUCCESS) {
        rc = RegQueryValueExA(key, "Version", NULL, &type,
                              (LPBYTE)version, &bytes);
        RegCloseKey(key);
    }
    if (rc != ERROR_SUCCESS || type != REG_SZ || bytes == 0 ||
        bytes >= sizeof(version)) {
        printf("ERROR: DirectX 5.0 or newer is required.\n");
        printf("The DirectX version could not be determined.\n");
        printf("Install DirectX 5.0 or later and restart Windows.\n");
        return 0;
    }
    version[bytes] = 0;
    major = minor = revision = build = 0;
    extra = 0;
    if (sscanf(version, "%u.%u.%u.%u%c",
               &major, &minor, &revision, &build, &extra) != 4 ||
        major < 4 ||
        (major == 4 && (minor < 5 ||
         (minor == 5 && revision == 0 && build < 155)))) {
        printf("ERROR: DirectX 5.0 or newer is required (found %s).\n", version);
        printf("Install a newer DirectX version and restart Windows.\n");
        return 0;
    }

    dsound = LoadLibraryA("DSOUND.DLL");
    if (!dsound) {
        printf("ERROR: DirectSound (DSOUND.DLL) is unavailable.\n");
        printf("Reinstall DirectX 5.0 or later and restart Windows.\n");
        return 0;
    }
    create = GetProcAddress(dsound, "DirectSoundCreate");
    FreeLibrary(dsound);
    if (!create) {
        printf("ERROR: DirectSoundCreate is missing from DSOUND.DLL.\n");
        printf("Reinstall DirectX 5.0 or later and restart Windows.\n");
        return 0;
    }
    if (gRcdInstallVerbose)
        printf("Prerequisites OK: %sDirectX %s, DirectSound present.\n",
               win95 ? "NTKERN present, " : "", version);
    return 1;
}

/* All supported Win9x versions use one native Yes/No / result dialog,
 * including Windows ME (where first-time PnP finishes after a reboot). */
static int ConfirmInstall(void)
{
    int ch;
    int discard;

    /* Win95/98/ME share native confirmation and result dialogs.
     * Some Win95 Explorer launches have no usable console stdin. */
    if (RcdSetupUseNativeDialogs()) {
        return RcdSetupConfirm(DLG_TEXT(INSTALL_CONFIRM),
                               DLG_TEXT(INSTALL_TITLE));
    }

    for (;;) {
        printf("\nInstall RetroCD driver? [Y/N]: ");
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

/* Stage names stay English in console output; only dialog text changes. */
static const char *RcdInstallStageForDialog(void)
{
    if (!strcmp(gRcdInstallStage, "initialization"))
        return DLG_TEXT(STAGE_INITIALIZATION);
    if (!strcmp(gRcdInstallStage, "prerequisite checks"))
        return DLG_TEXT(STAGE_PREREQUISITES);
    if (!strcmp(gRcdInstallStage, "copying driver files"))
        return DLG_TEXT(STAGE_COPY);
    if (!strcmp(gRcdInstallStage, "Win95 WDM binding"))
        return DLG_TEXT(STAGE_WIN95_BIND);
    if (!strcmp(gRcdInstallStage, "Win95 IOS Bridge INF pre-stage"))
        return DLG_TEXT(STAGE_WIN95_PDR_BIND);
    if (!strcmp(gRcdInstallStage, "Win95 IOS Bridge INF binding"))
        return DLG_TEXT(STAGE_WIN95_PDR_BIND);
    if (!strcmp(gRcdInstallStage, "Win98/ME WDM registration"))
        return DLG_TEXT(STAGE_WIN98_REGISTER);
    if (!strcmp(gRcdInstallStage, "Win98 initial IOS Bridge and CD-ROM startup"))
        return DLG_TEXT(STAGE_WIN98_START);
    if (!strcmp(gRcdInstallStage, "Win98 temporary drive cleanup"))
        return DLG_TEXT(STAGE_WIN98_CLEANUP);
    if (!strcmp(gRcdInstallStage, "Win98 IOS Bridge INF binding"))
        return DLG_TEXT(STAGE_WIN98_BIND);
    if (!strcmp(gRcdInstallStage, "NT driver registration"))
        return DLG_TEXT(STAGE_NT_REGISTER);
    return DLG_TEXT(STAGE_INITIALIZATION);
}

static int PauseAndReturn(int code)
{
    /* Complete Win9x installation reliably by restarting Windows.
     * Keep the special Win98 warning when temporary CD-ROM removal
     * could not be confirmed; otherwise show the same finish dialog. */
    if (RcdSetupUseNativeDialogs()) {
        const char *message;
        const char *caption;
        char failureText[384];

        if (gRcdPreviousDriverPresent)
            message = DLG_TEXT(INSTALL_PREVIOUS_DRIVER);
        else if (code != 0) {
            sprintf(failureText, DLG_TEXT(INSTALL_FAILED_STAGE),
                    RcdInstallStageForDialog());
            message = failureText;
        }
        else if (!gRcdInstallSucceeded)
            message = DLG_TEXT(INSTALL_CANCEL);
        else if (gRcdWin98CleanupPending)
            message = DLG_TEXT(INSTALL_WIN98_PENDING);
        else
            message = DLG_TEXT(INSTALL_RESTART);

        caption = gRcdInstallSucceeded && code == 0 ?
                  DLG_TEXT(INSTALL_DONE_TITLE) : DLG_TEXT(INSTALL_TITLE);
        fflush(stdout);
        RcdSetupShowResult(message, caption, code != 0);
        return code;
    }

    printf("\nPress ENTER to close this window...");
    fflush(stdout);
    (void)getchar();
    return code;
}

/* ------------------------------------------------------------
 * Windows 98 / ME: preserve the already-tested ConfigMgr path.
 * ------------------------------------------------------------ */

typedef CONFIGRET (WINAPI *RCDPFN_CM_Locate_DevNodeA)(PDEVINST, DEVINSTID_A, ULONG);
typedef CONFIGRET (WINAPI *RCDPFN_CM_Create_DevNodeA)(PDEVINST, DEVINSTID_A, DEVINST, ULONG);
typedef CONFIGRET (WINAPI *RCDPFN_CM_Reenumerate_DevNode)(DEVINST, ULONG);

typedef struct _RCD_CFGMGR98 {
    HMODULE Module;
    RCDPFN_CM_Locate_DevNodeA LocateDevNode;
    RCDPFN_CM_Create_DevNodeA CreateDevNode;
    RCDPFN_CM_Reenumerate_DevNode ReenumerateDevNode;
} RCD_CFGMGR98;

static int RcdOpenConfigMgr98(RCD_CFGMGR98 *c)
{
    ZeroMemory(c, sizeof(*c));

    c->Module = LoadLibraryA("CFGMGR32.DLL");
    if (!c->Module) return 0;

    c->LocateDevNode = (RCDPFN_CM_Locate_DevNodeA)
        RcdGetProc2(c->Module, "CM_Locate_DevNodeA", "CM_Locate_DevNode");
    c->CreateDevNode = (RCDPFN_CM_Create_DevNodeA)
        RcdGetProc2(c->Module, "CM_Create_DevNodeA", "CM_Create_DevNode");
    c->ReenumerateDevNode = (RCDPFN_CM_Reenumerate_DevNode)
        GetProcAddress(c->Module, "CM_Reenumerate_DevNode");

    if (!c->LocateDevNode || !c->CreateDevNode || !c->ReenumerateDevNode) {
        FreeLibrary(c->Module);
        ZeroMemory(c, sizeof(*c));
        return 0;
    }

    return 1;
}

static void RcdCloseConfigMgr98(RCD_CFGMGR98 *c)
{
    if (c->Module) FreeLibrary(c->Module);
    ZeroMemory(c, sizeof(*c));
}

static void PrintConfigError(const char *where, CONFIGRET cr)
{
    printf("ERROR: %s failed (ConfigMgr CR=0x%08lX).\n",
           where, (unsigned long)cr);
}

static int SetRetroCDDevNodeProperties(void)
{
    HKEY hKey;
    LONG rc;
    DWORD disp;
    char hwids[16];

    rc = RegCreateKeyExA(HKEY_LOCAL_MACHINE,
                         "Enum\\Root\\RCDBUS\\0000",
                         0,
                         NULL,
                         REG_OPTION_NON_VOLATILE,
                         KEY_SET_VALUE,
                         NULL,
                         &hKey,
                         &disp);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: cannot open RCDBUS Enum key (error %ld).\n", (long)rc);
        return 0;
    }

    ZeroMemory(hwids, sizeof(hwids));
    lstrcpyA(hwids, RCD_HWID);

    rc = RegSetValueExA(hKey,
                        "HardwareID",
                        0,
                        REG_MULTI_SZ,
                        (const BYTE *)hwids,
                        lstrlenA(RCD_HWID) + 2);
    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExA(hKey,
                            "DeviceDesc",
                            0,
                            REG_SZ,
                            (const BYTE *)RCD_DESC,
                            lstrlenA(RCD_DESC) + 1);
    }

    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS) {
        printf("ERROR: cannot write RCDBUS device properties (error %ld).\n",
               (long)rc);
        return 0;
    }

    return 1;
}

static int InstallBusWin98(int *freshCreated)
{
    RCD_CFGMGR98 cfg;
    DEVINST root;
    DEVINST dev;
    CONFIGRET cr;

    if (!RcdOpenConfigMgr98(&cfg)) {
        printf("ERROR: system CFGMGR32.DLL is unavailable (error %lu).\n",
               (unsigned long)GetLastError());
        return 0;
    }

    root = 0;
    dev = 0;
    *freshCreated = 0;

    cr = cfg.LocateDevNode(&root, NULL, CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) {
        PrintConfigError("CM_Locate_DevNode(ROOT)", cr);
        RcdCloseConfigMgr98(&cfg);
        return 0;
    }

    cr = cfg.LocateDevNode(&dev, (DEVINSTID_A)RCD_ROOT_ID,
                                 CM_LOCATE_DEVNODE_NORMAL);
    if (cr == CR_SUCCESS) {
        if (gRcdInstallVerbose) printf("RetroCD root devnode already exists: %s\n", RCD_ROOT_ID);
    } else {
        cr = cfg.CreateDevNode(&dev, (DEVINSTID_A)RCD_ROOT_ID, root,
                                    CM_CREATE_DEVNODE_NO_WAIT_INSTALL);
        if (cr != CR_SUCCESS && cr != CR_ALREADY_SUCH_DEVNODE) {
            PrintConfigError("CM_Create_DevNode", cr);
            RcdCloseConfigMgr98(&cfg);
            return 0;
        }

        if (cr == CR_ALREADY_SUCH_DEVNODE) {
            cr = cfg.LocateDevNode(&dev, (DEVINSTID_A)RCD_ROOT_ID,
                                         CM_LOCATE_DEVNODE_NORMAL);
            if (cr != CR_SUCCESS) {
                PrintConfigError("CM_Locate_DevNode(RCDBUS)", cr);
                RcdCloseConfigMgr98(&cfg);
                return 0;
            }
        } else {
            *freshCreated = 1;
            if (gRcdInstallVerbose) printf("RetroCD root devnode created: %s\n", RCD_ROOT_ID);
        }
    }

    if (!SetRetroCDDevNodeProperties()) {
        RcdCloseConfigMgr98(&cfg);
        return 0;
    }

    cr = cfg.ReenumerateDevNode(root, 0);
    if (cr != CR_SUCCESS) {
        PrintConfigError("CM_Reenumerate_DevNode(ROOT)", cr);
        RcdCloseConfigMgr98(&cfg);
        return 0;
    }

    RcdCloseConfigMgr98(&cfg);
    if (gRcdInstallVerbose) printf("Windows 98/ME Configuration Manager accepted the RetroCD devnode.\n");
    return 1;
}

/* Windows 95: native RCDBUS binding. Stage the root and let PnP bind
 * the pre-staged RCDPRT INF without a second live enumeration request.
 * Never reuse an unrelated System class key. */
#ifndef CR_NO_SUCH_DEVNODE
#define CR_NO_SUCH_DEVNODE 0x0000000D
#endif

static LONG RcdNative95SetString(HKEY key, const char *name, const char *value)
{
    LONG rc;
    rc = RegSetValueExA(key, name, 0, REG_SZ, (const BYTE *)value,
                       (DWORD)lstrlenA(value) + 1);
    if (rc != ERROR_SUCCESS)
        printf("ERROR: native Win95 registry value %s (error %ld).\n",
               name, (long)rc);
    return rc;
}

static int InstallBusWin95(const char *infPath, int *needRestart)
{
    static const char enumPath[] = "Enum\\Root\\RCDBUS\\0000";
    static const char classPath[] =
        "System\\CurrentControlSet\\Services\\Class\\System";
    static const char classGuid[] = "{4D36E97D-E325-11CE-BFC1-08002BE10318}";
    HANDLE cfg;
    HANDLE find;
    WIN32_FIND_DATAA fd;
    FILETIME localTime;
    SYSTEMTIME date;
    char dateText[32];
    char slot[8];
    char driver[32];
    HKEY parent;
    HKEY classKey;
    HKEY devKey;
    HKEY cfgKey;
    DWORD disposition;
    DWORD flags;
    unsigned int i;
    DEVINST root;
    DEVINST dev;
    CONFIGRET cr;
    LONG rc;
    int success;

    cfg = INVALID_HANDLE_VALUE;
    parent = NULL;
    classKey = NULL;
    devKey = NULL;
    cfgKey = NULL;
    root = 0;
    dev = 0;
    flags = 0;
    success = 0;
    *needRestart = 1;

    /* Match the observed DriverDate format, deriving it from the INF
       instead of hard-coding the reference machine's date. */
    find = FindFirstFileA(infPath, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        printf("ERROR: native Win95 cannot read INF timestamp.\n");
        goto Done;
    }
    FindClose(find);
    if (!FileTimeToLocalFileTime(&fd.ftLastWriteTime, &localTime) ||
        !FileTimeToSystemTime(&localTime, &date)) {
        printf("ERROR: native Win95 cannot convert INF timestamp.\n");
        goto Done;
    }
    wsprintfA(dateText, "%02u-%02u-%04u",
              (unsigned int)date.wMonth, (unsigned int)date.wDay,
              (unsigned int)date.wYear);

    /* This experiment is deliberately fresh-install only. */
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, enumPath, 0, KEY_READ, &devKey);
    if (rc == ERROR_SUCCESS) {
        printf("ERROR: native Win95 requires an absent RCDBUS Enum key.\n");
        goto Done;
    }
    devKey = NULL;
    if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) {
        printf("ERROR: native Win95 cannot inspect RCDBUS Enum key (%ld).\n", (long)rc);
        goto Done;
    }

    cfg = RcdCfg9xOpen();
    if (cfg == INVALID_HANDLE_VALUE) {
        printf("ERROR: native Win95 cannot open CONFIGMG (error %lu).\n",
               (unsigned long)GetLastError());
        goto Done;
    }
    cr = RcdCfg9xLocateDevNodeA(cfg, &root, NULL, CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_SUCCESS) {
        PrintConfigError("native Win95 CM_Locate_DevNode(ROOT)", cr);
        goto Done;
    }
    cr = RcdCfg9xLocateDevNodeA(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID,
                               CM_LOCATE_DEVNODE_NORMAL);
    if (cr != CR_NO_SUCH_DEVNODE) {
        if (cr == CR_SUCCESS)
            printf("ERROR: native Win95 RCDBUS already exists in live PnP tree.\n");
        else
            PrintConfigError("native Win95 CM_Locate_DevNode(RCDBUS)", cr);
        goto Done;
    }

    /* Reserve a new System class instance; existing keys are untouched. */
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, classPath, 0,
                       KEY_CREATE_SUB_KEY | KEY_ENUMERATE_SUB_KEYS, &parent);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: native Win95 cannot open System class (%ld).\n", (long)rc);
        goto Done;
    }

    for (i = 0; i < 10000; ++i) {
        wsprintfA(slot, "%04u", i);
        rc = RegCreateKeyExA(parent, slot, 0, NULL, REG_OPTION_NON_VOLATILE,
                             KEY_READ | KEY_WRITE, NULL, &classKey, &disposition);
        if (rc != ERROR_SUCCESS) {
            printf("ERROR: native Win95 cannot reserve System class (%ld).\n", (long)rc);
            goto Done;
        }
        if (disposition == REG_CREATED_NEW_KEY) break;
        RegCloseKey(classKey);
        classKey = NULL;
    }
    if (!classKey) {
        printf("ERROR: native Win95 no free System class instance.\n");
        goto Done;
    }
    wsprintfA(driver, "System\\%s", slot);
    if (gRcdInstallVerbose)
        printf("Win95 driver key: %s\n", driver);

    if (RcdNative95SetString(classKey, "DevLoader", "*ntkern") != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "NTMPDriver", "RcdBus.sys") != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "InfPath", "rcdbus.inf") != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "InfSection", "RCD_BUS.Install") != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "DriverDate", dateText) != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "DriverDesc", RCD_DESC) != ERROR_SUCCESS ||
        RcdNative95SetString(classKey, "ProviderName", "RetroCD Project") != ERROR_SUCCESS)
        goto Done;

    rc = RegCreateKeyExA(classKey, "Cfg\\Device0", 0, NULL,
                         REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL,
                         &cfgKey, &disposition);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: native Win95 cannot create Cfg\\Device0 (%ld).\n", (long)rc);
        goto Done;
    }
    if (RcdNative95SetString(cfgKey, "Name", "RCDPRT") != ERROR_SUCCESS)
        goto Done;
    RegCloseKey(cfgKey);
    cfgKey = NULL;

    cr = RcdCfg9xCreateDevNodeA(cfg, &dev, (DEVINSTID_A)RCD_ROOT_ID, root,
                               CM_CREATE_DEVNODE_NO_WAIT_INSTALL);
    if (cr != CR_SUCCESS) {
        PrintConfigError("native Win95 CM_Create_DevNode(RCDBUS)", cr);
        goto Done;
    }
    if (gRcdInstallVerbose)
        printf("Win95 created root devnode: %s\n", RCD_ROOT_ID);

    if (!SetRetroCDDevNodeProperties()) goto Done;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, enumPath, 0,
                       KEY_READ | KEY_WRITE, &devKey);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: native Win95 cannot open RCDBUS Enum key (%ld).\n", (long)rc);
        goto Done;
    }

    /* Do not overwrite a binding created by a native PnP wizard. */
    {
        DWORD type;
        DWORD size;
        char existing[32];
        size = sizeof(existing);
        rc = RegQueryValueExA(devKey, "Driver", NULL, &type,
                              (BYTE *)existing, &size);
        if (rc != ERROR_FILE_NOT_FOUND) {
            printf("ERROR: native Win95 unexpected existing Driver value (%ld).\n",
                   (long)rc);
            goto Done;
        }
    }

    if (RcdNative95SetString(devKey, "Class", "System") != ERROR_SUCCESS ||
        RcdNative95SetString(devKey, "ClassGUID", classGuid) != ERROR_SUCCESS ||
        RcdNative95SetString(devKey, "Mfg", "RetroCD Project") != ERROR_SUCCESS)
        goto Done;

    /* Win95 REGEDIT4 reference represents ConfigFlags as REG_BINARY,
       four zero bytes, not REG_DWORD. */
    rc = RegSetValueExA(devKey, "ConfigFlags", 0, REG_BINARY,
                        (const BYTE *)&flags, sizeof(flags));
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: native Win95 cannot set ConfigFlags (%ld).\n", (long)rc);
        goto Done;
    }
    if (RcdNative95SetString(devKey, "Driver", driver) != ERROR_SUCCESS)
        goto Done;

    rc = RegFlushKey(classKey);
    if (rc == ERROR_SUCCESS) rc = RegFlushKey(devKey);
    if (rc != ERROR_SUCCESS) {
        printf("ERROR: native Win95 registry flush failed (%ld).\n", (long)rc);
        goto Done;
    }
    if (gRcdInstallVerbose)
        printf("Win95 RCDBUS bound to %s.\n", driver);
    success = 1;

Done:
    if (cfgKey) RegCloseKey(cfgKey);
    if (devKey) RegCloseKey(devKey);
    if (classKey) RegCloseKey(classKey);
    if (parent) RegCloseKey(parent);
    if (cfg != INVALID_HANDLE_VALUE) CloseHandle(cfg);
    if (!success)
        printf("ERROR: Win95 driver binding incomplete. Run Uninstall.exe before retrying.\n");
    return success;
}

/* The root RCDBUS binding is installed by our native Win95 path.
 * Once RCDBUS enumerates PCI\RCDPRT, Win95 may launch its native
 * Update Device Driver Wizard. Do not compete for the same devnode.
 *
 * A completed PDR binding is recognized by its Enum\PCI device's
 * SCSIAdapter class key and PortDriver=RcdPrt.pdr. A child merely
 * existing in Enum\PCI is not sufficient to claim success. */
static int RcdPdrBindingPresent95(const char *instanceId)
{
    HKEY key;
    HKEY driverKey;
    char registryPath[160];
    char driver[128];
    char className[64];
    char portDriver[64];
    DWORD type;
    DWORD size;
    LONG rc;

    if ((DWORD)lstrlenA(instanceId) + 6 >= sizeof(registryPath))
        return 0;
    lstrcpyA(registryPath, "Enum\\");
    lstrcatA(registryPath, instanceId);
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, registryPath, 0, KEY_QUERY_VALUE, &key);
    if (rc != ERROR_SUCCESS)
        return 0;

    driver[0] = 0;
    className[0] = 0;
    size = sizeof(driver);
    type = 0;
    rc = RegQueryValueExA(key, "Driver", NULL, &type, (LPBYTE)driver, &size);
    if (rc != ERROR_SUCCESS || type != REG_SZ || size >= sizeof(driver)) {
        RegCloseKey(key);
        return 0;
    }
    driver[sizeof(driver) - 1] = 0;
    size = sizeof(className);
    type = 0;
    rc = RegQueryValueExA(key, "Class", NULL, &type,
                          (LPBYTE)className, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_SZ ||
        size >= sizeof(className) || lstrcmpiA(className, "SCSIAdapter") ||
        !driver[0])
        return 0;

    /* Driver must point at this exact device's installed SCSI class key;
     * merely finding a class name is not proof that RcdPrt.pdr is bound. */
    if (lstrlenA(driver) + 49 >= sizeof(registryPath))
        return 0;
    lstrcpyA(registryPath, "System\\CurrentControlSet\\Services\\Class\\");
    lstrcatA(registryPath, driver);
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, registryPath, 0,
                       KEY_QUERY_VALUE, &driverKey);
    if (rc != ERROR_SUCCESS)
        return 0;
    portDriver[0] = 0;
    size = sizeof(portDriver);
    type = 0;
    rc = RegQueryValueExA(driverKey, "PortDriver", NULL, &type,
                          (LPBYTE)portDriver, &size);
    RegCloseKey(driverKey);
    return rc == ERROR_SUCCESS && type == REG_SZ &&
           size < sizeof(portDriver) &&
           lstrcmpiA(portDriver, "RcdPrt.pdr") == 0;
}

static int RcdAnyPdrBindingPresent95(void)
{
    static const char *const paths[] = {
        "Enum\\PCI\\RCDPRT&0&0&0",
        "Enum\\PCI\\RCDPRT&0000"
    };
    static const char *const prefixes[] = {
        "PCI\\RCDPRT&0&0&0\\",
        "PCI\\RCDPRT&0000\\"
    };
    DWORD branch;
    DWORD i;
    DWORD len;
    LONG rc;
    HKEY parent;
    char name[128];
    char id[192];

    for (branch = 0; branch < 2; ++branch) {
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, paths[branch], 0,
                           KEY_ENUMERATE_SUB_KEYS, &parent);
        if (rc != ERROR_SUCCESS)
            continue;

        for (i = 0; ; ++i) {
            len = sizeof(name) - 1;
            rc = RegEnumKeyExA(parent, i, name, &len, NULL,
                               NULL, NULL, NULL);
            if (rc == ERROR_NO_MORE_ITEMS)
                break;
            if (rc != ERROR_SUCCESS)
                break;
            name[len] = 0;
            if ((DWORD)lstrlenA(prefixes[branch]) + len + 1 >= sizeof(id))
                continue;
            lstrcpyA(id, prefixes[branch]);
            lstrcatA(id, name);
            if (RcdPdrBindingPresent95(id)) {
                RegCloseKey(parent);
                return 1;
            }
        }
        RegCloseKey(parent);
    }
    return 0;
}

/* Use the observed IOS binding latency as a
 * proxy for PnP speed. Allow an equally long settling interval, at
 * least 1500 ms, within the original 20-second overall budget.
 * This is a timing heuristic, not a notification of completed PnP UI.
 * Keep the common finish dialog and do not trigger another install.
 */
static int RcdWaitNativePdrBinding95(DWORD timeoutMs)
{
    DWORD started;
    DWORD elapsed;
    DWORD deadline;
    DWORD settle;
    int seen;
    int present;

    started = GetTickCount();
    deadline = timeoutMs;
    seen = 0;
    for (;;) {
        present = RcdAnyPdrBindingPresent95();
        elapsed = GetTickCount() - started;
        if (present && !seen) {
            seen = 1;
            settle = elapsed < 1500UL ? 1500UL : elapsed;
            if (elapsed >= timeoutMs || settle >= timeoutMs - elapsed)
                deadline = timeoutMs;
            else
                deadline = elapsed + settle;

            if (gRcdInstallVerbose)
                printf("Win95: IOS binding confirmed after %lu ms; wait target %lu ms.\n",
                       (unsigned long)elapsed, (unsigned long)deadline);
        } else if (!present && seen) {
            seen = 0;
            deadline = timeoutMs;
            if (gRcdInstallVerbose)
                printf("Win95: IOS binding disappeared; waiting again.\n");
        }

        if (elapsed >= deadline)
            break;
        Sleep((deadline - elapsed < 250UL) ? deadline - elapsed : 250UL);
    }

    if (gRcdInstallVerbose)
        printf("Win95: adaptive wait completed after %lu ms; IOS binding %s.\n",
               (unsigned long)(GetTickCount() - started),
               present ? "confirmed" : "pending");
    return present;
}

/* D26 Windows 98/ME: explicitly bind the bus-created *RCDPRT child to
 * RcdPrt.inf.  Merely copying the INF and CM_Reenumerate_DevNode(ROOT)
 * leaves SCSIAdapter class/PortDriver unset after some reinstalls.
 *
 * Use Win98's system SetupAPI.
 * Enumerate present PnP devices and select ONLY RetroCD's exact hardware
 * ID, then restrict compatible driver selection to our copied INF.
 * Never alter unrelated SCSI adapters (including Daemon Tools).
 */
#ifndef DIGCF_PRESENT
#define DIGCF_PRESENT 0x00000002UL
#endif
#ifndef DIGCF_ALLCLASSES
#define DIGCF_ALLCLASSES 0x00000004UL
#endif
#ifndef SPDRP_DEVICEDESC
#define SPDRP_DEVICEDESC 0x00000000UL
#endif

typedef BOOL (WINAPI *RCDPFN_SetupDiGetDeviceInstallParamsA)(HDEVINFO, PSP_DEVINFO_DATA, PSP_DEVINSTALL_PARAMS_A);
typedef BOOL (WINAPI *RCDPFN_SetupDiSetDeviceInstallParamsA)(HDEVINFO, PSP_DEVINFO_DATA, PSP_DEVINSTALL_PARAMS_A);
typedef BOOL (WINAPI *RCDPFN_SetupDiBuildDriverInfoList)(HDEVINFO, PSP_DEVINFO_DATA, DWORD);
typedef BOOL (WINAPI *RCDPFN_SetupDiEnumDriverInfoA)(HDEVINFO, PSP_DEVINFO_DATA, DWORD, DWORD, PSP_DRVINFO_DATA_A);
typedef BOOL (WINAPI *RCDPFN_SetupDiSetSelectedDriverA)(HDEVINFO, PSP_DEVINFO_DATA, PSP_DRVINFO_DATA_A);
typedef BOOL (WINAPI *RCDPFN_SetupDiInstallDevice)(HDEVINFO, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *RCDPFN_SetupDiDestroyDriverInfoList)(HDEVINFO, PSP_DEVINFO_DATA, DWORD);
typedef BOOL (WINAPI *RCDPFN_SetupDiDestroyDeviceInfoList)(HDEVINFO);

typedef HDEVINFO (WINAPI *RCDPFN_SetupDiGetClassDevsA)(const GUID *, LPCSTR, HWND, DWORD);
typedef BOOL (WINAPI *RCDPFN_SetupDiEnumDeviceInfo)(HDEVINFO, DWORD, PSP_DEVINFO_DATA);
typedef BOOL (WINAPI *RCDPFN_SetupDiGetDeviceRegistryPropertyA)(
    HDEVINFO, PSP_DEVINFO_DATA, DWORD, PDWORD, PBYTE, DWORD, PDWORD);

typedef struct _RCD_SETUP98 {
    HMODULE Module;
    RCDPFN_SetupDiGetClassDevsA GetClassDevsA;
    RCDPFN_SetupDiEnumDeviceInfo EnumDeviceInfo;
    RCDPFN_SetupDiGetDeviceRegistryPropertyA GetPropertyA;
    RCDPFN_SetupDiGetDeviceInstallParamsA GetInstallParamsA;
    RCDPFN_SetupDiSetDeviceInstallParamsA SetInstallParamsA;
    RCDPFN_SetupDiBuildDriverInfoList BuildDriverInfoList;
    RCDPFN_SetupDiEnumDriverInfoA EnumDriverInfoA;
    RCDPFN_SetupDiSetSelectedDriverA SetSelectedDriverA;
    RCDPFN_SetupDiInstallDevice InstallDevice;
    RCDPFN_SetupDiDestroyDriverInfoList DestroyDriverInfoList;
    RCDPFN_SetupDiDestroyDeviceInfoList DestroyDeviceInfoList;
} RCD_SETUP98;

static void RcdCloseSetup98(RCD_SETUP98 *s)
{
    if (s->Module) FreeLibrary(s->Module);
    ZeroMemory(s, sizeof(*s));
}

static int RcdOpenSetup98(RCD_SETUP98 *s)
{
    ZeroMemory(s, sizeof(*s));
    s->Module = LoadLibraryA("SETUPAPI.DLL");
    if (!s->Module) return 0;
#define RCD_SETUP98_API(name, type, symbol) \
    s->name = (type)GetProcAddress(s->Module, symbol)
    RCD_SETUP98_API(GetClassDevsA, RCDPFN_SetupDiGetClassDevsA, "SetupDiGetClassDevsA");
    RCD_SETUP98_API(EnumDeviceInfo, RCDPFN_SetupDiEnumDeviceInfo, "SetupDiEnumDeviceInfo");
    RCD_SETUP98_API(GetPropertyA, RCDPFN_SetupDiGetDeviceRegistryPropertyA, "SetupDiGetDeviceRegistryPropertyA");
    RCD_SETUP98_API(GetInstallParamsA, RCDPFN_SetupDiGetDeviceInstallParamsA, "SetupDiGetDeviceInstallParamsA");
    RCD_SETUP98_API(SetInstallParamsA, RCDPFN_SetupDiSetDeviceInstallParamsA, "SetupDiSetDeviceInstallParamsA");
    RCD_SETUP98_API(BuildDriverInfoList, RCDPFN_SetupDiBuildDriverInfoList, "SetupDiBuildDriverInfoList");
    RCD_SETUP98_API(EnumDriverInfoA, RCDPFN_SetupDiEnumDriverInfoA, "SetupDiEnumDriverInfoA");
    RCD_SETUP98_API(SetSelectedDriverA, RCDPFN_SetupDiSetSelectedDriverA, "SetupDiSetSelectedDriverA");
    RCD_SETUP98_API(InstallDevice, RCDPFN_SetupDiInstallDevice, "SetupDiInstallDevice");
    RCD_SETUP98_API(DestroyDriverInfoList, RCDPFN_SetupDiDestroyDriverInfoList, "SetupDiDestroyDriverInfoList");
    RCD_SETUP98_API(DestroyDeviceInfoList, RCDPFN_SetupDiDestroyDeviceInfoList, "SetupDiDestroyDeviceInfoList");
#undef RCD_SETUP98_API
    if (!s->GetClassDevsA || !s->EnumDeviceInfo || !s->GetPropertyA ||
        !s->GetInstallParamsA || !s->SetInstallParamsA ||
        !s->BuildDriverInfoList || !s->EnumDriverInfoA ||
        !s->SetSelectedDriverA || !s->InstallDevice ||
        !s->DestroyDriverInfoList || !s->DestroyDeviceInfoList) {
        RcdCloseSetup98(s);
        return 0;
    }
    return 1;
}

static int RcdIsOwnPdrMultiSz(const BYTE *buf, DWORD cb)
{
    DWORD at;
    const char *id;
    DWORD len;

    /* Require a complete NUL-terminated hardware-ID string in bounds. */
    at = 0;
    while (at < cb && buf[at]) {
        id = (const char *)(buf + at);
        len = 0;
        while (at + len < cb && buf[at + len]) ++len;
        if (at + len >= cb) return 0;
        if (lstrcmpiA(id, "*RCDPRT&0&0&0") == 0 ||
            lstrcmpiA(id, "*RCDPRT&0000") == 0)
            return 1;
        at += len + 1;
    }
    return 0;
}

static int InstallPdrWin98(const char *infPath, int *needRestart)
{
    RCD_SETUP98 setup;
    HDEVINFO devs;
    SP_DEVINFO_DATA devInfo;
    SP_DEVINSTALL_PARAMS_A params;
    SP_DRVINFO_DATA_A driver;
    BYTE hwids[1024];
    DWORD type;
    DWORD need;
    DWORD index;
    DWORD attempt;
    DWORD err;
    int found;
    int built;
    int result;

    devs = INVALID_HANDLE_VALUE;
    found = 0;
    built = 0;
    result = 0;

    if (!RcdOpenSetup98(&setup)) {
        printf("ERROR: Windows 98 SetupAPI is unavailable or incomplete.\n");
        return 0;
    }

    /* PnP child creation can occur asynchronously after bus re-enumeration.
     * Scan present device nodes for up to 20 seconds; do not create a fake
     * root SCSI adapter or attach an unrelated GEN_SCSIADAPTER instance. */
    for (attempt = 0; attempt < 80 && !found; attempt++) {
        devs = setup.GetClassDevsA(NULL, NULL, NULL,
                                    DIGCF_PRESENT | DIGCF_ALLCLASSES);
        if (devs == INVALID_HANDLE_VALUE) {
            printf("ERROR: SetupDiGetClassDevsA failed (error %lu).\n",
                   (unsigned long)GetLastError());
            goto Finish;
        }
        for (index = 0; ; index++) {
            ZeroMemory(&devInfo, sizeof(devInfo));
            devInfo.cbSize = sizeof(devInfo);
            if (!setup.EnumDeviceInfo(devs, index, &devInfo))
                break;
            ZeroMemory(hwids, sizeof(hwids));
            type = 0;
            need = 0;
            if (setup.GetPropertyA(devs, &devInfo, SPDRP_HARDWAREID,
                                   &type, hwids, sizeof(hwids), &need) &&
                (type == REG_MULTI_SZ || type == REG_SZ) &&
                RcdIsOwnPdrMultiSz(hwids, sizeof(hwids))) {
                found = 1;
                break;
            }
        }
        if (!found) {
            setup.DestroyDeviceInfoList(devs);
            devs = INVALID_HANDLE_VALUE;
            Sleep(250);
        }
    }
    if (!found) {
        printf("ERROR: RetroCD *RCDPRT child not found after PnP scan.\n");
        printf("       RCDBUS may need a full Windows 98 restart.\n");
        goto Finish;
    }
    if (gRcdInstallVerbose)
        printf("Found RetroCD *RCDPRT child; selecting local INF.\n");

    ZeroMemory(&params, sizeof(params));
    params.cbSize = sizeof(params);
    if (!setup.GetInstallParamsA(devs, &devInfo, &params)) {
        printf("ERROR: SetupDiGetDeviceInstallParamsA(PDR) failed (%lu).\n",
               (unsigned long)GetLastError());
        goto Finish;
    }
    if ((DWORD)lstrlenA(infPath) >= sizeof(params.DriverPath)) {
        printf("ERROR: RcdPrt.inf path too long.\n");
        goto Finish;
    }
    params.Flags |= DI_ENUMSINGLEINF | DI_QUIETINSTALL;
    lstrcpyA(params.DriverPath, infPath);
    if (!setup.SetInstallParamsA(devs, &devInfo, &params)) {
        printf("ERROR: SetupDiSetDeviceInstallParamsA(PDR) failed (%lu).\n",
               (unsigned long)GetLastError());
        goto Finish;
    }
    if (!setup.BuildDriverInfoList(devs, &devInfo, SPDIT_COMPATDRIVER)) {
        printf("ERROR: SetupDiBuildDriverInfoList(PDR) failed (%lu).\n",
               (unsigned long)GetLastError());
        goto Finish;
    }
    built = 1;
    ZeroMemory(&driver, sizeof(driver));
    driver.cbSize = sizeof(driver);
    if (!setup.EnumDriverInfoA(devs, &devInfo,
                               SPDIT_COMPATDRIVER, 0, &driver)) {
        printf("ERROR: no compatible PDR driver in %s (error %lu).\n",
               infPath, (unsigned long)GetLastError());
        goto Finish;
    }
    if (lstrcmpiA(driver.Description, "RetroCD IOS Bridge " RCD_VERSION_STRING) != 0) {
        printf("ERROR: refusing unexpected PDR driver '%s'.\n",
               driver.Description);
        goto Finish;
    }
    if (!setup.SetSelectedDriverA(devs, &devInfo, &driver)) {
        printf("ERROR: SetupDiSetSelectedDriverA(PDR) failed (%lu).\n",
               (unsigned long)GetLastError());
        goto Finish;
    }
    if (!setup.InstallDevice(devs, &devInfo)) {
        err = GetLastError();
        printf("ERROR: SetupDiInstallDevice(PDR) failed (%lu).\n",
               (unsigned long)err);
        goto Finish;
    }

    /* Reinstalled PDR and RCDBUS may still be resident from the old image.
     * Do NOT claim hot replacement worked: require reboot on Win98/ME. */
    *needRestart = 1;
    result = 1;
    if (gRcdInstallVerbose)
        printf("RetroCD IOS Bridge binding installed.\n");

Finish:
    if (devs != INVALID_HANDLE_VALUE) {
        if (built)
            setup.DestroyDriverInfoList(devs, &devInfo, SPDIT_COMPATDRIVER);
        setup.DestroyDeviceInfoList(devs);
    }
    RcdCloseSetup98(&setup);
    return result;
}

#include "NT_INSTALL.H"

int main(void)
{
    char base[MAX_PATH];
    char win[MAX_PATH];
    char srcBus[MAX_PATH];
    char srcPdr[MAX_PATH];
    char srcBusInf[MAX_PATH];
    char srcPdrInf[MAX_PATH];
    char dstBus[MAX_PATH];
    char dstPdr[MAX_PATH];
    char dstBusInf[MAX_PATH];
    char dstPdrInf[MAX_PATH];
    char win95Cache[MAX_PATH];
    int win95;
    int winme;
    int needRestart;
    int freshBus;
    int oldCachedInfs;
    int stalePdrEnumRemoved;
    DWORD previousDrives;
    DWORD temporaryLetter;
    char verbose[16];
    DWORD verboseLen;
    DWORD ntVersion = RcdNtMajorVersion();

    verbose[0]=0;
    verboseLen=GetEnvironmentVariableA("RETROCD_INSTALL_VERBOSE",verbose,
                                       sizeof(verbose));
    if (verboseLen && verboseLen<sizeof(verbose) &&
        (strcmp(verbose,"1")==0 || _stricmp(verbose,"ON")==0))
        gRcdInstallVerbose=1;

    printf("RetroCD " RCD_VERSION_STRING " - driver installer\n");
    printf("---------------------------\n");

    if (!GetExeDir(base, sizeof(base)) ||
        !RcdGetWindowsDirectory(win, sizeof(win))) {
        printf("ERROR: cannot determine paths.\n");
        return PauseAndReturn(1);
    }

    if (ntVersion) {
        if (ntVersion == 4)
            return RcdNtInstall(base);
        puts("The RetroCD NT driver targets Windows NT 4.0.");
        return PauseAndReturn(1);
    }

    win95 = RcdSetupIsWin9xVersion(0);
    winme = RcdSetupIsWin9xVersion(90);
    /* Fresh Win95/98/ME installations recommend a reboot before use.
     * Installing over an existing driver was rejected above. */
    needRestart = 1;
    freshBus = 0;
    previousDrives = GetLogicalDrives();
    temporaryLetter = 0xFFFFFFFFUL;

    printf("Installing for %s...\n",
           win95 ? "Windows 95" : (winme ? "Windows ME" : "Windows 98"));

    /* Reject any previous driver before asking for installation consent,
     * cleaning cached INFs, creating devnodes or copying binary files. */
    {
        int installed;
        installed = RcdPreviousDriverPresent(win);
        if (installed != 0) {
            if (installed > 0) {
                gRcdPreviousDriverPresent = 1;
                printf("Uninstall the previous driver before installing a new one.\n");
                return PauseAndReturn(2);
            }
            printf("ERROR: cannot safely verify previous RetroCD installation.\n");
            return PauseAndReturn(3);
        }
    }
    if (!ConfirmInstall()) {
        printf("\nInstallation cancelled. No changes were made.\n");
        return PauseAndReturn(0);
    }

    /* Fail before stale INF cleanup, file copies or device registration. */
    gRcdInstallStage = "prerequisite checks";
    if (!RcdCheckPrerequisites(win, win95))
        return PauseAndReturn(1);

    if (!JoinPath(srcBus,
                  sizeof(srcBus),
                  base,
                  win95 ? "Win95\\RcdBus.sys" : "Win98\\RcdBus.sys") ||
        !JoinPath(srcPdr, sizeof(srcPdr), base,
                  win95 ? "Win95\\RcdPrt.pdr" : "Win98\\RcdPrt.pdr") ||
        !JoinPath(srcBusInf, sizeof(srcBusInf), base,
                  win95 ? "Win95\\RcdBus.inf" : "Win98\\RcdBus.inf") ||
        !JoinPath(srcPdrInf, sizeof(srcPdrInf), base, win95 ? "Win95\\RcdPrt.inf" : "Win98\\RcdPrt.inf")) {
        printf("ERROR: source path is too long.\n");
        return PauseAndReturn(1);
    }

    if (!JoinPath(dstBus, sizeof(dstBus), win, "\\SYSTEM32\\DRIVERS\\RcdBus.sys") ||
        !JoinPath(dstPdr, sizeof(dstPdr), win, "\\SYSTEM\\IOSUBSYS\\RcdPrt.pdr") ||
        !JoinPath(dstBusInf, sizeof(dstBusInf), win, "\\INF\\RcdBus.inf") ||
        !JoinPath(dstPdrInf, sizeof(dstPdrInf), win, "\\INF\\RcdPrt.inf")) {
        printf("ERROR: destination path is too long.\n");
        return PauseAndReturn(1);
    }

    /* Validate the entire selected package and all fixed INF destinations
     * before the first copy or stale registry/cache cleanup. */
    if (!RcdSetupRequiredFile(srcBus) || !RcdSetupRequiredFile(srcPdr) ||
        !RcdSetupRequiredFile(srcBusInf) || !RcdSetupRequiredFile(srcPdrInf) ||
        RcdCacheIsOwnBusInf(srcBusInf) != 1 ||
        RcdCacheIsOwnPdrInf(srcPdrInf) != 1 ||
        !RcdCheckOwnDriverInfDestination(dstBusInf, 0) ||
        !RcdCheckOwnDriverInfDestination(dstPdrInf, 1)) {
        puts("ERROR: incomplete or invalid RetroCD driver package/INF destination.");
        return PauseAndReturn(1);
    }
    if (win95 && (!JoinPath(win95Cache, sizeof(win95Cache), win,
                            "\\INF\\OTHER\\RetroCDRcdPrt.inf") ||
                  !RcdCheckOwnDriverInfDestination(win95Cache, 1)))
        return PauseAndReturn(1);

    if (win95) {
        /* The old Uninstall 0.71/0.72 and even 0.73B can leave the PCI
         * IOS Bridge devnode with DeviceDesc=0.71.  If RCDBUS has already
         * been removed, delete only identified RetroCD PDR instances
         * before Win95 discovers its child again. */
        stalePdrEnumRemoved = 0;
        if (!Rcd95PurgeOfflineIosEnum(&stalePdrEnumRemoved)) {
            printf("ERROR: old Win95 RetroCD IOS registry binding remains.\n");
            printf("       No new driver binding was started.\n");
            return PauseAndReturn(1);
        }
        if (stalePdrEnumRemoved)
            printf("Removed %d old Win95 RetroCD IOS registry binding(s).\n",
                   stalePdrEnumRemoved);

        /* First upgrade after an old Uninstall.exe: before ROOT\RCDBUS is
         * created, discard only RetroCD's separately cached PDR INFs.
         * Otherwise Win95 can select the previous IOS Bridge description
         * even though the new RcdPrt.pdr has been copied to IOSUBSYS. */
        oldCachedInfs = 0;
        if (!RcdPurgeCachedPdrInfs95(win, &oldCachedInfs)) {
            printf("ERROR: obsolete Win95 RetroCD IOS INF cache was not cleared.\n");
            printf("       No new driver binding was started.\n");
            return PauseAndReturn(1);
        }
        if (oldCachedInfs)
            printf("Replaced %d cached RetroCD IOS driver INF(s).\n",
                   oldCachedInfs);
    }

    gRcdInstallStage = "copying driver files";
    if (gRcdInstallVerbose) printf("Copying driver files...\n");
    if (!RcdCopyFreshDriverFile(srcBus, dstBus) ||
        !RcdCopyFreshDriverFile(srcPdr, dstPdr) ||
        !RcdCopyOwnDriverInf(srcBusInf, dstBusInf, 0) ||
        !RcdCopyOwnDriverInf(srcPdrInf, dstPdrInf, 1)) {
        return PauseAndReturn(1);
    }
    if (gRcdInstallVerbose) printf("Driver files copied.\n");

    if (win95) {
        gRcdInstallStage = "Win95 IOS Bridge INF pre-stage";
        if (!RcdPrestagePdrInf95(win, dstPdrInf))
            return PauseAndReturn(3);
        if (gRcdInstallVerbose)
            printf("Installing Win95 RCDBUS binding...\n");
        gRcdInstallStage = "Win95 WDM binding";
        if (!InstallBusWin95(dstBusInf, &needRestart)) {
            return PauseAndReturn(3);
        }
        /* On Win95 the native PnP wizard may already be installing
         * the PCI\RCDPRT child after RCDBUS registration. A second
         * SetupDiInstallDevice here races that wizard and can fail
         * while its normal installation eventually succeeds.
         * Check the real registry binding without changing the child.
         * A pending binding is a staged install, not a driver failure. */
        gRcdInstallStage = "Win95 IOS Bridge INF binding";
        gRcdWin95IosPending = !RcdWaitNativePdrBinding95(20000UL);
        if (gRcdWin95IosPending) {
            if (gRcdInstallVerbose)
                printf("Win95 IOS Bridge binding may finish after restart.\n");
        } else if (gRcdInstallVerbose) {
            printf("Windows 95 IOS Bridge is already bound to RcdPrt.pdr.\n");
        }
    } else {
        if (gRcdInstallVerbose)
            printf("Registering Win98/ME RCDBUS binding...\n");
        gRcdInstallStage = "Win98/ME WDM registration";
        if (!InstallBusWin98(&freshBus)) {
            return PauseAndReturn(3);
        }
        if (winme) {
            /* Windows ME can defer PnP binding until reboot, even if a
             * previous interrupted installer already created ROOT\\RCDBUS.
             * On fresh installs and retries do not block waiting for the
             * *RCDPRT child, or run SetupAPI against an incomplete device.
             * Preserve a working bridge; copied updates still need reboot. */
            gRcdMeHardwarePending = !RcdIsWorkingBridge98();
            if (gRcdMeHardwarePending) {
                printf("Windows ME: device registration is staged.\n");
                printf("Restart Windows ME to finish IOS Bridge and CD-ROM setup.\n");
                printf("Complete any hardware wizard after reboot if requested.\n");
            } else if (gRcdInstallVerbose) {
                printf("Windows ME: existing IOS Bridge is operational; restart to update drivers.\n");
            }
        } else if (freshBus) {
            /* On a clean Win98 installation, native PnP may finish binding
             * *RCDPRT after our root devnode is created.  D49 succeeded
             * even when SetupAPI's ten-second lookup timed out.  Do not
             * issue another SetupDiInstallDevice while it is starting. */
            printf("Initializing RetroCD virtual CD-ROM...\n");
            gRcdInstallStage = "Win98 initial IOS Bridge and CD-ROM startup";
            if (!RcdWaitInitialCdrom(previousDrives, &temporaryLetter)) {
                if (!RcdIsWorkingBridge98()) {
                    puts("ERROR: IOS Bridge startup not confirmed. Restart Windows and verify; uninstall before retrying setup.");
                    return PauseAndReturn(3);
                }
                /* Never remove a bootstrap target before its letter arrives. */
                gRcdWin98CleanupPending = 1;
                puts("WARNING: temporary CD-ROM arrival not confirmed; restart Windows 98.");
            } else {
                if (gRcdInstallVerbose)
                    printf("IOS Bridge initialized; removing temporary CD-ROM...\n");
                gRcdInstallStage = "Win98 temporary drive cleanup";
                if (!RcdRemoveInitialDrive()) {
                    /* The control handshake already proved WDM/PDR came up.
                     * If the bridge remains functional, failure to remove the
                     * bootstrap target must not be reported as driver failure. */
                    if (!RcdIsWorkingBridge98())
                        return PauseAndReturn(3);
                    gRcdWin98CleanupPending = 1;
                    needRestart = 1;
                    printf("WARNING: temporary CD-ROM cleanup was not confirmed.\n");
                    printf("         Restart Windows 98 to finish setup.\n");
                } else if (!RcdWaitInitialCdromGone(temporaryLetter, 20000UL)) {
                    /* The kernel accepted REMOVE, but Win98's logical-drive
                     * enumeration may lag behind IOS notification. */
                    if (!RcdIsWorkingBridge98())
                        return PauseAndReturn(3);
                    gRcdWin98CleanupPending = 1;
                    needRestart = 1;
                    printf("WARNING: temporary %c: remains visible to Windows.\n",
                           (int)('A' + temporaryLetter));
                    printf("         Restart Windows 98 to finish setup.\n");
                } else if (gRcdInstallVerbose) {
                    printf("Temporary drive removed.\n");
                }
            }
        } else {
            if (RcdIsWorkingBridge98()) {
                /* Already operational. The copied SYS/PDR files become
                 * active after reboot; do not break a working binding. */
                needRestart=1;
                if (gRcdInstallVerbose)
                    printf("Existing RetroCD IOS Bridge is operational; rebind skipped.\n");
            } else {
                if (gRcdInstallVerbose)
                    printf("Binding RetroCD IOS Bridge...\n");
                gRcdInstallStage = "Win98 IOS Bridge INF binding";
                if (!InstallPdrWin98(dstPdrInf, &needRestart)) {
                    /* The native hardware wizard may have bound the PDR
                     * between our first handshake check and SetupAPI call.
                     * Confirm live WDM/PDR before treating that race as a
                     * failure; never accept success on device presence alone. */
                    if (!RcdIsWorkingBridge98()) {
                        printf("ERROR: RetroCD IOS Bridge could not be verified.\n");
                        return PauseAndReturn(3);
                    }
                    printf("WARNING: Windows reported a setup error, but RetroCD is operational.\n");
                    needRestart = 1;
                }
            }
        }
    }

    printf("\nRetroCD " RCD_VERSION_STRING " driver installation completed.\n");
    /* 0.68: quiet automatic scan; preserve physical CD/DVD AutoRun
     * without listing every free, fixed, or network drive letter. */
    if (RcdArAutoConfigure(0)) {
        if (gRcdInstallVerbose)
            printf("AutoRun disabled (restart Windows/Explorer to apply).\n");
    } else {
        printf("WARNING: AutoRun setup failed; run RETROCD AUTORUN AUTO.\n");
    }

    printf("Restart Windows for correct operation of RetroCD.\n");
    gRcdInstallSucceeded=1;
    gRcdInstallNeedsRestart=1;
    return PauseAndReturn(0);
}

