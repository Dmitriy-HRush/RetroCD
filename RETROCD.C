/* RetroCD CLI (Win95/98/ME and NT4). */

#include "RCD_RELEASE.H"
#include "GENERAL/RCD_VERSION.H"
#include <windows.h>
#include <winioctl.h>
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <io.h>
#include "GENERAL/GUI_COMMAND_LINE.H"
#include "GENERAL/CLI_COMMAND.H"
#define RCD_CFG9X_ENABLE_REMOVE
#include "CONTROL\CONFIG_MANAGER_9X.H"
#include "RCDDISC.H"
#include "AUDIO\CDDA_PLAYER.H"
#include "CONTROL\AUTORUN_POLICY.H"
#include "CONTROL\AUTORUN_SCAN.H"
#include "AUDIO\CDDA_DEFAULT_DRIVE.H"
#define RCD_TRAY_STARTUP_CLI
#include "GENERAL\TRAY_STARTUP.H"
#include "FORMATS\MDX\CRYPTO.H"
#include "FORMATS/MDX/BYTES.H"
#include "FORMATS\MDX\INFLATE.H"
#include "FORMATS\MDX\MOUNT_PACKET.H"
#include "FORMATS\MDX\DPM_DESCRIPTOR.H"
#include "FORMATS\MDX\MULTITRACK_MOUNT.H"
#include "FORMATS\MDX\MULTI_METADATA.H"
#include "FORMATS\MDX\AUDIO_CACHE.H"
#if !RCD_RELEASE_BUILD
#include "FORMATS\MDX\SECTOR_EDC_MARKS.H"
#endif

#include "GENERAL\RCD_CONTROL_CODES.H"
#include "CONTROL\NT_RUNTIME.H"
#include "BUSNT/DRIVER/CONTROL_ABI.H"
#include "BUSNT/FORMATS/CUE_CONTROL.H"
#include "BUSNT/FORMATS/MDX_CONTROL.H"
#define RCD04_WORKER
#include "BUSNT/DRIVER/AUDIO_BRIDGE.H"
#undef RCD04_WORKER
static int gRcdNtAudioWorker;
static DWORD gRcdNtAudioSequence;
static DWORD gRcdNtAudioSlots;


#define RCD_FIRST_LETTER   4               /* E: */
#define RCD_LAST_LETTER    25              /* Z: */
/* D24: Win9x named auto-reset event, no new kernel imports or driver ABI. */
#define RCD_D24_UNITS_EVENT    "RetroCD_068_D24_AudioUnitsChanged"
#define RCD_D24_SCAN_MS        5000UL
/* Win98/ME: allow rapid CD-DA track changes, then release idle DirectSound. */
#define RCD_D9_DS_IDLE_RELEASE_MS 1500UL
/* DirectSound allocation error used for normal worker status handling. */
#define RCD_D12_DSERR_ALLOCATED 0x8878000AUL



#define RCD_ROOT_DEVNODE "ROOT\\RCDBUS\\0000"


#define RCD_CUE_MAX_FILES   99
#define RCD_CUE_MAX_TRACKS  99
#define RCD_CUE_MODE_LEN    32
#define RCD_CUE_TYPE_LEN    16
#define RCD_CUE_LINE_MAX    1024
#define RCD_CUE_TIME_NONE   0xFFFFFFFFUL

typedef struct _RCD_CUE_FILE {
    CHAR Name[RCD_MAX_PATH];
    CHAR FullPath[RCD_MAX_PATH];
    CHAR Type[RCD_CUE_TYPE_LEN];
    DWORD SizeLow;
    DWORD SizeHigh;
} RCD_CUE_FILE;

typedef struct _RCD_CUE_TRACK {
    DWORD Number;
    DWORD FileIndex;
    CHAR Mode[RCD_CUE_MODE_LEN];
    DWORD Index00;
    DWORD Index01;
    DWORD Pregap;
    DWORD Postgap;
    DWORD HaveIndex00;
    DWORD HaveIndex01;
    DWORD HavePregap;
    DWORD HavePostgap;
} RCD_CUE_TRACK;

typedef struct _RCD_CUE_DISC {
    CHAR CuePath[RCD_MAX_PATH];
    DWORD FileCount;
    DWORD TrackCount;
    RCD_CUE_FILE Files[RCD_CUE_MAX_FILES];
    RCD_CUE_TRACK Tracks[RCD_CUE_MAX_TRACKS];
} RCD_CUE_DISC;

typedef struct _RCD_MOUNT_REQUEST {
    DWORD Target;
    WCHAR Path[RCD_MAX_PATH];

    /* Win95-only trailing extension. BUS98 safely ignores it. */
    CHAR AnsiPath[RCD_MAX_PATH];
} RCD_MOUNT_REQUEST;

#include "GENERAL\RCD_UNIT_ABI.H"
#include "GENERAL/UNIT_DISPLAY_LETTER.H"


static int RcdMountCueImage(HANDLE h, int haveLetter, DWORD requestedLetter, const char *cuePath);

static HANDLE OpenRetroCD(void)
{
    return CreateFile("\\\\.\\RetroCDDiag",
                      GENERIC_READ | GENERIC_WRITE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE,
                      NULL,
                      OPEN_EXISTING,
                      0,
                      NULL);
}

static void PrintWinError(const char *what)
{
    DWORD e;

    /* Console output is always ASCII, regardless of Windows locale. */
    e = GetLastError();
    printf("%s failed: error %lu\n", what, e);
}

/* Common mount/unmount messages for Win9x and NT. */
static void RcdPrintImageNotFound(const char *path)
{
    printf("Image file not found: %s\n", path);
}

/* Shared preflight for both CLI backends and secondary image files.
 * Distinguish missing files from access errors and directories. */
static int RcdCheckImagePath(const char *path)
{
    DWORD attr,error;
    SetLastError(ERROR_SUCCESS);
    attr=GetFileAttributesA(path);
    if(attr==0xFFFFFFFFUL){
        error=GetLastError();
        if(error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND)
            RcdPrintImageNotFound(path);
        else {SetLastError(error);PrintWinError("open image path");}
        return 0;
    }
    if(attr&FILE_ATTRIBUTE_DIRECTORY){
        printf("Image path is a directory, not an image file: %s\n",path);
        return 0;
    }
    return 1;
}
static void RcdPrintImageOpenFailure(const char *path)
{
    if(RcdCheckImagePath(path))
        printf("Cannot open image file: %s\n",path);
}
static int RcdResolveImagePath(const char *path,char *full,DWORD capacity)
{
    DWORD n=GetFullPathNameA(path,capacity,full,NULL);
    if(!n || n>=capacity){
        puts("Invalid or too long image path.");
        return 0;
    }
    return RcdCheckImagePath(full);
}

static void RcdPrintNoMountedImage(void)
{
    printf("No mounted RetroCD image was found.\n");
}

static void RcdPrintIsoMountError(DWORD error, const char *path)
{
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
        RcdPrintImageNotFound(path);
    } else if (error == ERROR_INVALID_PARAMETER || error == ERROR_INVALID_DATA) {
        printf("Invalid or unsupported ISO image or image path: %s\n", path);
    } else {
        SetLastError(error);
        PrintWinError("mount image");
    }
}

static int IsWindows95Runtime(void)
{
    OSVERSIONINFOA vi;

    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (!GetVersionExA(&vi))
        return 0;

    return vi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
           vi.dwMajorVersion == 4 &&
           vi.dwMinorVersion == 0;
}

/* Set by the successful mount path using already parsed track metadata.
 * ISO and the legacy single-track data MDX path leave this clear. */
static int gRcdMountedHasAudio;

/* Give Win98/ME time to process media-arrival messages before the CLI
 * returns. This mitigates the DDHELP/DirectSound lock inversion; it is
 * not a notification-completion barrier. No driver handle is held here. */
static void RcdPostMountDelay98(void)
{
    OSVERSIONINFOA vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (GetVersionExA(&vi) &&
        vi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
        vi.dwMajorVersion == 4 &&
        (vi.dwMinorVersion == 10 || vi.dwMinorVersion == 90))
        Sleep(1000UL);
}

/* D61 controlled A/B: restore the exact D47 shell notification logic.
 * This isolates D55-D60's extra notifications from the otherwise stable
 * Win98 PDR/installer.  No media-change or AutoRun event is synthesized. */
/* D37/D46: On Win98/ME the first MOUNT after ADD can be readable by CDFS
 * (VOL and DIR return the disc label) while Explorer still displays the
 * empty-drive name.  The D34/D14 SCSI media-change contract is deliberately
 * unchanged.  Refresh only the shell item; do not synthesize another IOS
 * arrival or the stronger shell MEDIAINSERTED/AutoRun event.
 *
 * Resolve SHChangeNotify dynamically to avoid changing the old VC2/98DDK
 * link inputs.  Leave Win95's proven AutoRun behavior untouched.
 * D46: the drive root below is an ANSI char[], so SHCNF_PATHA (0x0001)
 * is mandatory.  D37 mistakenly passed SHCNF_PATHW (0x0005), causing
 * the shell to interpret the ANSI drive path as a wide-character string.
 */
#define RCD_SHELL_UPDATEITEM 0x00002000L
#define RCD_SHELL_PATH       0x0001U /* SHCNF_PATHA, not SHCNF_PATHW */
typedef VOID (WINAPI *RCD_PFN_SHELL_CHANGE_NOTIFY)(
    LONG EventId, UINT Flags, LPCVOID Item1, LPCVOID Item2);

static VOID RcdNotifyExplorerAfterMount98(DWORD letter)
{
    HMODULE shell;
    RCD_PFN_SHELL_CHANGE_NOTIFY notify;
    char root[4];

    if (letter >= 26 || IsWindows95Runtime())
        return;

    shell = LoadLibraryA("SHELL32.DLL");
    if (shell == NULL)
        return;

    notify = (RCD_PFN_SHELL_CHANGE_NOTIFY)
        GetProcAddress(shell, "SHChangeNotify");
    if (notify != NULL) {
        root[0] = (char)('A' + letter);
        root[1] = ':';
        root[2] = '\\';
        root[3] = 0;
        notify(RCD_SHELL_UPDATEITEM, RCD_SHELL_PATH, root, NULL);
    }

    FreeLibrary(shell);
}

static int RcdWin95ReenumerateRoot(void)
{
    HANDLE vxd;
    DEVINST dev;
    CONFIGRET cr;

    vxd = RcdCfg9xOpen();
    if (vxd == INVALID_HANDLE_VALUE)
        return 0;

    dev = 0;
    cr = RcdCfg9xLocateDevNodeA(vxd, &dev, (DEVINSTID_A)RCD_ROOT_DEVNODE, 0);
    if (cr == CR_SUCCESS)
        cr = RcdCfg9xReenumerateDevNode(vxd, dev, 0);
    CloseHandle(vxd);
    return cr == CR_SUCCESS;
}


static int RcdWin95RemoveAdapterChild(void)
{
    HANDLE vxd;
    DEVINST root;
    DEVINST child;
    DEVINST probe;
    CONFIGRET cr;
    int i;

    vxd = RcdCfg9xOpen();
    if (vxd == INVALID_HANDLE_VALUE)
        return 0;

    root = 0;
    cr = RcdCfg9xLocateDevNodeA(vxd, &root, (DEVINSTID_A)RCD_ROOT_DEVNODE, 0);
    if (cr != CR_SUCCESS) {
        CloseHandle(vxd);
        return 0;
    }

    child = 0;
    cr = RcdCfg9xGetChild(vxd, &child, root, 0);
    if (cr != CR_SUCCESS) {
        CloseHandle(vxd);
        return 1;
    }

    /*
     * Win95 can return a non-success CONFIGRET here even though IOS starts
     * dismantling the SCSI/CD-ROM stack. Preserve the existing refresh
     * sequence and wait for the ConfigMgr child, not for PDO deletion.
     */
    (void)RcdCfg9xQueryRemoveSubTree(vxd, child, 0);
    (void)RcdCfg9xRemoveSubTree(vxd, child, 0);

    for (i = 0; i < 20; i++) {
        probe = 0;
        cr = RcdCfg9xGetChild(vxd, &probe, root, 0);
        if (cr != CR_SUCCESS)
            break;
        Sleep(50);
    }

    CloseHandle(vxd);
    return 1;
}


static int RcdWin95FinishRefresh(HANDLE h)
{
    DWORD got;

    if (!IsWindows95Runtime())
        return 1;

    /*
     * Phase 1: remove the current IOS/SCSIAdapter devnode.  This may make the
     * current logical CD-ROM disappear immediately.
     */
    if (!RcdWin95RemoveAdapterChild()) {
        printf("Windows 95 could not request an IOS adapter refresh.\n");
        return 0;
    }

    /*
     * Phase 2: tell RCDBUS to expose the same persistent PDO again.  Unlike
     * Runtime_1..4, this does NOT wait for IRP_MN_REMOVE_DEVICE.
     */
    got = 0;
    if (!DeviceIoControl(h,
                         IOCTL_RCD_REFRESH_FINISH,
                         NULL,
                         0,
                         NULL,
                         0,
                         &got,
                         NULL)) {
        PrintWinError("finish Windows 95 adapter refresh");
        return 0;
    }

    /*
     * Re-enumerate the parent.  BusRelations now returns the same PDO with the
     * updated active-target table, so IOS reloads/reconfigures the adapter.
     */
    if (!RcdWin95ReenumerateRoot()) {
        printf("Windows 95 RCDBUS re-enumeration failed (create phase).\n");
        return 0;
    }

    return 1;
}


#if !RCD_RELEASE_BUILD
static int ParseDrive(const char *text, DWORD *letter)
{
    unsigned long parsed;
    if (!letter || !RcdCliParseDrive(text,&parsed)) return 0;
    *letter = (DWORD)parsed;
    return 1;
}
#endif

static void FormatDrive(DWORD letter, char *out)
{
    if (letter < 26) {
        out[0] = (char)('A' + letter);
        out[1] = ':';
        out[2] = 0;
    } else {
        out[0] = '?';
        out[1] = ':';
        out[2] = 0;
    }
}

static int QueryUnitTable(HANDLE h, RCD_UNIT_TABLE *table)
{
    DWORD got;

    if (table == NULL)
        return 0;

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

    if (got < sizeof(*table)) {
        SetLastError(ERROR_INVALID_DATA);
        return 0;
    }
    return 1;
}

/* D24: notify the independently running Audio Worker after a successful
 * ADD/REMOVE/MOUNT/UNMOUNT. OpenEvent (not CreateEvent) makes a notification
 * a no-op if the worker has not started yet. Its initial table snapshot will
 * discover already-mounted drives. The worker also refreshes every 5 s to
 * recover from missed events or mount changes from an older RetroCD.exe. */
static void RcdD24NotifyUnitsChanged(void)
{
    HANDLE eventHandle;
    eventHandle=OpenEventA(EVENT_MODIFY_STATE,FALSE,RCD_D24_UNITS_EVENT);
    if (eventHandle!=NULL) {
        SetEvent(eventHandle);
        CloseHandle(eventHandle);
    }
}

/* Discover only units with both an existing drive and mounted media.
 * Must consult the bus table, not a stale round-robin target ID. */
static int RcdD24ReadMountedMask(HANDLE h,DWORD *maskOut)
{
    RCD_UNIT_TABLE table;
    DWORD mask=0;
    DWORD i;
    if(gRcdNtAudioWorker){
        RCD_AUDIO_MESSAGE msg;DWORD got,target;
        if(!maskOut)return 0;
        for(target=0;target<RCD04_SLOT_COUNT;++target)if(gRcdNtAudioSlots&(1UL<<target)){
            ZeroMemory(&msg,sizeof(msg));msg.Version=RCD_AUDIO_BRIDGE_VERSION;msg.Target=target;
            if(!DeviceIoControl(h,IOCTL_RCD_AUDIO_POLL,&msg,sizeof(msg),
                &msg,sizeof(msg),&got,NULL) || got!=sizeof(msg))return 0;
            if(msg.MediaPresent)mask|=1UL<<target;
        }
        *maskOut=mask;return 1;
    }
    if (!maskOut || !QueryUnitTable(h,&table)) return 0;
    for (i=0;i<RCD_MAX_UNITS;i++) {
        if (table.Units[i].Active && table.Units[i].Present &&
            table.Units[i].Target<RCD_MAX_UNITS)
            mask|=1UL<<table.Units[i].Target;
    }
    *maskOut=mask;
    return 1;
}

/* Return the next mounted target, optionally excluding the playing drive.
 * No POLL is ever issued for a target outside mountedMask. */
static DWORD RcdD24NextMounted(DWORD mountedMask,DWORD *roundRobin)
{
    DWORD n,target;
    if (!roundRobin) return 0xFFFFFFFFUL;
    for (n=0;n<RCD_MAX_UNITS;n++) {
        target=(*roundRobin+n)&7UL;
        if (mountedMask & (1UL<<target)) {
            *roundRobin=(target+1UL)&7UL;
            return target;
        }
    }
    return 0xFFFFFFFFUL;
}

static void ReportLetterChanges(const RCD_UNIT_TABLE *before,
                                const RCD_UNIT_TABLE *after,
                                DWORD removedTarget)
{
    int i;
    DWORD oldLetter;
    DWORD newLetter;
    char oldDrive[3];
    char newDrive[3];

    if (before == NULL || after == NULL)
        return;

    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if ((DWORD)i == removedTarget)
            continue;
        if (!before->Units[i].Active || !after->Units[i].Active)
            continue;

        oldLetter = RcdUnitDisplayLetter(&before->Units[i]);
        newLetter = RcdUnitDisplayLetter(&after->Units[i]);
        if (oldLetter < 26 && newLetter < 26 && oldLetter != newLetter) {
            FormatDrive(oldLetter, oldDrive);
            FormatDrive(newLetter, newDrive);
            printf("Windows reassigned RetroCD target %d: %s -> %s.\n",
                   i, oldDrive, newDrive);
        }
    }
}

static int FirstActiveTarget(const RCD_UNIT_TABLE *table,
                             DWORD *target,
                             DWORD *letter)
{
    int i;
    int best;
    DWORD l;
    DWORD bestLetter;

    if (table == NULL || target == NULL)
        return 0;

    /*
     * "First drive" means the first logical RetroCD letter (normally E:),
     * not the lowest SCSI target.  Target IDs remain stable while Win98 may
     * compact drive letters after a remove/rescan.
     */
    best = -1;
    bestLetter = RCD_LETTER_AUTO;

    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if (!table->Units[i].Active)
            continue;

        l = RcdUnitDisplayLetter(&table->Units[i]);
        if (best < 0 ||
            (l < 26 && (bestLetter >= 26 || l < bestLetter))) {
            best = i;
            bestLetter = l;
        }
    }

    if (best < 0)
        return 0;

    *target = table->Units[best].Target;
    if (letter != NULL)
        *letter = bestLetter;
    return 1;
}

/* 0.68: a bare REMOVE / -r removes the LAST drive by its current
 * logical letter. This avoids shifting remaining Win9x drive letters.
 * A row awaiting letter assignment is selected only if no lettered
 * RetroCD drive is active; among those rows, use the highest target.
 * MOUNT and UNMOUNT retain their existing first-drive semantics.
 */
static int LastActiveTarget(const RCD_UNIT_TABLE *table,
                            DWORD *target,
                            DWORD *letter)
{
    int i;
    int best;
    DWORD l;
    DWORD bestLetter;

    if (table == NULL || target == NULL)
        return 0;

    best = -1;
    bestLetter = RCD_LETTER_AUTO;
    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if (!table->Units[i].Active)
            continue;
        l = RcdUnitDisplayLetter(&table->Units[i]);
        if (best < 0 ||
            (l < 26 && (bestLetter >= 26 || l > bestLetter)) ||
            (l >= 26 && bestLetter >= 26 &&
             table->Units[i].Target > table->Units[best].Target)) {
            best = i;
            bestLetter = l;
        }
    }
    if (best < 0)
        return 0;

    *target = table->Units[best].Target;
    if (letter != NULL)
        *letter = bestLetter;
    return 1;
}

static int FirstMountedTarget(const RCD_UNIT_TABLE *table,
                              DWORD *target,
                              DWORD *letter)
{
    int i;
    int best;
    DWORD l;
    DWORD bestLetter;

    if (table == NULL || target == NULL)
        return 0;

    best = -1;
    bestLetter = RCD_LETTER_AUTO;

    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if (!table->Units[i].Active || !table->Units[i].Present)
            continue;

        l = RcdUnitDisplayLetter(&table->Units[i]);
        if (best < 0 ||
            (l < 26 && (bestLetter >= 26 || l < bestLetter))) {
            best = i;
            bestLetter = l;
        }
    }

    if (best < 0)
        return 0;

    *target = table->Units[best].Target;
    if (letter != NULL)
        *letter = bestLetter;
    return 1;
}

static int FindTargetByLetter(const RCD_UNIT_TABLE *table,
                              DWORD letter,
                              DWORD *target)
{
    int i;
    if (table == NULL || target == NULL || letter >= 26)
        return 0;

    /* Prefer IOS' actual association. */
    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if (table->Units[i].Active &&
            table->Units[i].ActualLetter == letter) {
            *target = table->Units[i].Target;
            return 1;
        }
    }

    /*
     * During the short PnP window before IOS publishes a letter, the desired
     * letter is useful.  Never use it when IOS already reports a different
     * actual letter: 0.45c could otherwise address stale F: after Win98 had
     * reassigned that target to E:.
     */
    for (i = 0; i < RCD_MAX_UNITS; i++) {
        if (table->Units[i].Active &&
            table->Units[i].ActualLetter >= 26 &&
            table->Units[i].DesiredLetter == letter) {
            *target = table->Units[i].Target;
            return 1;
        }
    }

    return 0;
}

static int ResolveExistingDrive(HANDLE h,
                                int haveLetter,
                                DWORD requestedLetter,
                                DWORD *target,
                                DWORD *actualLetter)
{
    RCD_UNIT_TABLE table;
    int i;

    if (!QueryUnitTable(h, &table)) {
        PrintWinError("query RetroCD drives");
        return 0;
    }

    if (haveLetter) {
        if (!FindTargetByLetter(&table, requestedLetter, target)) {
            printf("RetroCD drive %c: not found.\n", (int)('A' + requestedLetter));
            return 0;
        }
        if (actualLetter != NULL)
            *actualLetter = requestedLetter;
        return 1;
    }

    if (!FirstActiveTarget(&table, target, actualLetter)) {
        printf("No RetroCD drives are present.\n");
        return 0;
    }

    /* If IOS has not published the letter yet, try it directly from the row. */
    if (actualLetter != NULL && *actualLetter >= 26) {
        for (i = 0; i < RCD_MAX_UNITS; i++) {
            if (table.Units[i].Active && table.Units[i].Target == *target) {
                *actualLetter = RcdUnitDisplayLetter(&table.Units[i]);
                break;
            }
        }
    }
    return 1;
}

static int FirstFreeDriveLetter(DWORD *letter)
{
    DWORD mask;
    DWORD i;

    if (letter == NULL)
        return 0;

    mask = GetLogicalDrives();
    if (mask == 0) {
        PrintWinError("GetLogicalDrives");
        return 0;
    }

    for (i = RCD_FIRST_LETTER; i <= RCD_LAST_LETTER; i++) {
        if ((mask & (1UL << i)) == 0) {
            *letter = i;
            return 1;
        }
    }

    printf("No free drive letter is available in E:..Z:.\n");
    return 0;
}

static int DriveLetterIsFree(DWORD letter)
{
    DWORD mask;

    if (letter >= 26)
        return 0;

    mask = GetLogicalDrives();
    if (mask == 0) {
        PrintWinError("GetLogicalDrives");
        return 0;
    }

    return (mask & (1UL << letter)) == 0;
}

/* D15: explicit per-letter AutoRun policy. Do not modify policy on MOUNT.
 * All-letter OFF applies to active RetroCD drives only; all-letter ON
 * restores only values recorded as changed by RetroCD.
 */
static int CmdAutoRun(HANDLE h, const char *action,
                      int haveLetter, DWORD selectedLetter)
{
    RCD_UNIT_TABLE table;
    DWORD mask;
    DWORD owner;
    DWORD letter;
    DWORD unusedTarget;
    int i;
    int off;
    int on;

    off = (_stricmp(action, "off") == 0);
    on = (_stricmp(action, "on") == 0);
    if (!haveLetter && _stricmp(action, "scan") == 0) {
        DWORD planned, protected;
        return RcdArScan(&planned, &protected, 1) ? 0 : 3;
    }
    if (!haveLetter && _stricmp(action, "auto") == 0)
        return RcdArAutoConfigure(1) ? 0 : 3;
    if (!off && !on && _stricmp(action, "status") != 0) return 1;

    if (!QueryUnitTable(h, &table)) {
        PrintWinError("query RetroCD drives");
        return 3;
    }
    if (_stricmp(action, "status") == 0) {
        if (!RcdArStatus()) return 3;
        return 0;
    }

    mask = 0;
    if (haveLetter) {
        if (off && !FindTargetByLetter(&table, selectedLetter, &unusedTarget)) {
            printf("AutoRun: %c: is not an active RetroCD drive.\n",
                   (int)('A' + selectedLetter));
            return 2;
        }
        mask = (1UL << selectedLetter);
    } else if (off) {
        for (i = 0; i < RCD_MAX_UNITS; i++) {
            if (!table.Units[i].Active) continue;
            letter = RcdUnitDisplayLetter(&table.Units[i]);
            if (letter >= 26) {
                printf("AutoRun: wait for RetroCD drive enumeration, then retry.\n");
                return 2;
            }
            mask |= (1UL << letter);
        }
        if (!mask) {
            printf("AutoRun: no active RetroCD drives found.\n");
            return 2;
        }
    } else {
        /* ON without a letter restores all bits this utility has owned,
         * including letters released since policy was enabled.
         */
        if (!RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                            &owner, NULL)) return 3;
        mask = owner;
    }
    if (!RcdArChange(mask, off, 1)) return 3;
    return 0;
}

#include "CONTROL/WIN98_ADD.H"

static int CmdAdd(HANDLE h, int haveLetter, DWORD requestedLetter)
{
    RCD_DRIVE_REQUEST req;
    RCD_CDA_ADD_CONTEXT cdaCtx;
    RCD_UNIT_TABLE cdaBeforeTable;
    int cdaHadActive;
    RCD_UNIT_TABLE table;
    DWORD got;
    DWORD letter;
    DWORD mask;
    int i;
    char drive[3];

    /* Save MCI default before the ADD changes the set/order of CD drives. */
    ZeroMemory(&cdaCtx, sizeof(cdaCtx));
    if (QueryUnitTable(h, &cdaBeforeTable)) {
        cdaHadActive=0;
        for (i=0;i<RCD_MAX_UNITS;i++) {
            if (cdaBeforeTable.Units[i].Active) {
                cdaHadActive=1;
                break;
            }
        }
        RcdCdaBeforeAdd(&cdaCtx,cdaHadActive);
    }

    if (haveLetter) {
        letter = requestedLetter;
        if (!DriveLetterIsFree(letter)) {
            printf("Drive %c: is already in use.\n", (int)('A' + letter));
            return 2;
        }
    } else {
        if (!FirstFreeDriveLetter(&letter))
            return 2;
    }

    ZeroMemory(&req, sizeof(req));
    req.Target = RCD_TARGET_DEFAULT;
    req.Letter = letter;
    got = 0;

    if (!IsWindows95Runtime()) {
        /* IOS registration has to be confirmed, not inferred from a
         * newly visible Win32 letter. Never invoke legacy ADD on Win98. */
        if (!RcdAddDrive98(h, &req, sizeof(req))) {
            PrintWinError("add RetroCD drive");
            return 3;
        }
        /* DCB is confirmed; allow Win32 shell visibility to catch up
         * before MCI/default-drive reconciliation. No alternate letter. */
        for (i = 0; i < 100; ++i) {
            char root[4];
            root[0] = (char)('A' + letter);
            root[1] = ':';
            root[2] = '\\';
            root[3] = 0;
            if ((GetLogicalDrives() & (1UL << letter)) &&
                GetDriveType(root) == DRIVE_CDROM) {
                FormatDrive(letter, drive);
                printf("RetroCD drive %s added.\n", drive);
                RcdCdaAfterAdd(&cdaCtx, letter);
                return 0;
            }
            Sleep(100);
        }
        FormatDrive(letter, drive);
        printf("IOS registered %s, but Win32 did not publish the drive within 10 seconds.\n",
               drive);
        return 4;
    }

    if (!DeviceIoControl(h,
                         IOCTL_RCD_DRIVE_ADD,
                         &req,
                         sizeof(req),
                         &req,
                         sizeof(req),
                         &got,
                         NULL)) {
        DWORD addError;

        addError = GetLastError();

        /*
         * A failed Runtime_1/2 refresh could leave the target committed in
         * RCDBUS while no CD-ROM letter was enumerated.  A second ADD then
         * returns ERROR_ALREADY_EXISTS (183).  On Win95 recover that target
         * and perform the fixed adapter refresh instead of making the user
         * uninstall/reboot merely to clear the stale state.
         */
        if (IsWindows95Runtime() && addError == ERROR_ALREADY_EXISTS) {
            RCD_UNIT_TABLE recoverTable;
            DWORD recoverTarget;
            int foundRecover;

            foundRecover = 0;
            recoverTarget = 0;

            if (QueryUnitTable(h, &recoverTable)) {
                for (recoverTarget = 0;
                     recoverTarget < RCD_MAX_UNITS;
                     recoverTarget++) {
                    if (recoverTable.Units[recoverTarget].Active &&
                        recoverTable.Units[recoverTarget].DesiredLetter == letter) {
                        req.Target = recoverTarget;
                        foundRecover = 1;
                        break;
                    }
                }
            }

            if (!foundRecover) {
                SetLastError(addError);
                PrintWinError("add RetroCD drive");
                return 3;
            }

            printf("Recovering pending RetroCD target %lu for drive %c:.\n",
                   req.Target, (int)('A' + letter));
        } else {
            SetLastError(addError);
            PrintWinError("add RetroCD drive");
            return 3;
        }
    }

    if (!RcdWin95FinishRefresh(h)) {
        return 4;
    }

    /*
     * BusRelations enumeration is asynchronous.  The drive letter becomes
     * visible to Win32 before the PDR-side DCB callback necessarily reports
     * DCB_drive_lttr_equiv.  0.45d therefore waited the full timeout even
     * though Explorer already showed the new CD-ROM.
     *
     * The requested letter was verified free before ADD and is pinned into
     * DCB_user_drvlet for this target.  Treat the requested Win32 CD-ROM
     * letter becoming visible as successful enumeration; use the unit table
     * only to detect a genuine different-letter assignment.
     */
    for (i = 0; i < 100; i++) {
        char root[4];

        mask = GetLogicalDrives();
        root[0] = (char)('A' + letter);
        root[1] = ':';
        root[2] = '\\';
        root[3] = 0;

        if ((mask & (1UL << letter)) != 0 &&
            GetDriveType(root) == DRIVE_CDROM) {
            FormatDrive(letter, drive);
            printf("RetroCD drive %s added.\n", drive);
            RcdCdaAfterAdd(&cdaCtx,letter);
            return 0;
        }

        if (QueryUnitTable(h, &table) &&
            req.Target < RCD_MAX_UNITS &&
            table.Units[req.Target].Active) {
            DWORD actualLetter;

            actualLetter = table.Units[req.Target].ActualLetter;
            if (actualLetter < 26 && actualLetter != letter) {
                char actualDrive[3];
                FormatDrive(actualLetter, actualDrive);
                FormatDrive(letter, drive);
                printf("RetroCD target %lu was requested as %s but Windows assigned %s.\n",
                       req.Target, drive, actualDrive);
                printf("RetroCD drive %s added.\n", actualDrive);
                RcdCdaAfterAdd(&cdaCtx,actualLetter);
                return 0;
            }
        }
        Sleep(100);
    }

    FormatDrive(letter, drive);
    printf("RetroCD target %lu did not acquire requested drive %s within 10 seconds.\n",
           req.Target, drive);
    return 4;
}

#include "CONTROL/WIN9X_CLI_MEDIA.H"
#include "CONTROL/WIN9X_REMOVE.H"

static int CmdRemove(HANDLE h, int haveLetter, DWORD requestedLetter)
{
    RCD_DRIVE_REQUEST req;
    RCD_UNIT_TABLE beforeTable;
    RCD_UNIT_TABLE table;
    DWORD target;
    DWORD letter;
    char drive[3];

    letter = RCD_LETTER_AUTO;
    if (!QueryUnitTable(h, &beforeTable)) {
        PrintWinError("query RetroCD drives");
        return 3;
    }
    if (haveLetter) {
        if (!FindTargetByLetter(&beforeTable, requestedLetter, &target)) {
            printf("RetroCD drive %c: not found.\n",
                   (int)('A' + requestedLetter));
            return 2;
        }
        letter = requestedLetter;
    } else if (!LastActiveTarget(&beforeTable, &target, &letter)) {
        printf("No RetroCD drives are present.\n");
        return 2;
    }

    ZeroMemory(&req, sizeof(req));
    req.Target = target;
    req.Letter = letter;
    if (!RcdRemoveDrive9x(h, &req, sizeof(req))) {
        PrintWinError("remove RetroCD drive");
        return 3;
    }

    if (!RcdWin95FinishRefresh(h)) {
        return 4;
    }

    if (!RcdWin9xWaitRemoved(h,target)) {
        puts("RetroCD drive removal was not confirmed within 10 seconds. Check RETROCD STATUS.");
        return 4;
    }

    /* D16: keep AutoRun policy across transient drive REMOVE/ADD. */

    if (letter < 26) {
        FormatDrive(letter, drive);
        printf("RetroCD drive %s removed (target %lu).\n", drive, target);
    } else {
        printf("RetroCD target %lu removed.\n", target);
    }

    if (QueryUnitTable(h, &table))
        ReportLetterChanges(&beforeTable, &table, target);

    return 0;
}


static char *RcdCueSkipSpace(char *p)
{
    while (*p != 0 && isspace((unsigned char)*p))
        p++;
    return p;
}

static void RcdCueTrimRight(char *p)
{
    size_t n;

    n = strlen(p);
    while (n != 0 && isspace((unsigned char)p[n - 1])) {
        p[n - 1] = 0;
        n--;
    }
}

static int RcdCueKeyword(const char *line, const char *keyword)
{
    size_t n;

    n = strlen(keyword);
    if (_strnicmp(line, keyword, n) != 0)
        return 0;
    if (line[n] == 0 || isspace((unsigned char)line[n]))
        return 1;
    return 0;
}

static int RcdCueParseTime(const char *text, DWORD *frames)
{
    unsigned long mm;
    unsigned long ss;
    unsigned long ff;
    char extra;

    if (sscanf(text, "%lu:%lu:%lu%c", &mm, &ss, &ff, &extra) != 3)
        return 0;
    if (ss >= 60 || ff >= 75)
        return 0;
    /* Include seconds and frames in the 32-bit overflow bound. */
    if (mm > (0xFFFFFFFFUL - ss * 75UL - ff) / 4500UL)
        return 0;

    *frames = (DWORD)(mm * 60UL * 75UL + ss * 75UL + ff);
    return 1;
}

static int RcdCueIsAbsolutePath(const char *path)
{
    if (path[0] == '\\' && path[1] == '\\')
        return 1;
    if (isalpha((unsigned char)path[0]) && path[1] == ':')
        return 1;
    return 0;
}

static int RcdCueResolveFile(const char *cueFull,
                             const char *fileName,
                             char *out,
                             DWORD outSize)
{
    char temp[MAX_PATH * 2];
    char base[MAX_PATH];
    char *slash;
    DWORD n;
    size_t need;

    if (RcdCueIsAbsolutePath(fileName)) {
        n = GetFullPathNameA(fileName, outSize, out, NULL);
        return n != 0 && n < outSize;
    }

    strncpy(base, cueFull, sizeof(base) - 1);
    base[sizeof(base) - 1] = 0;
    slash = strrchr(base, '\\');
    if (slash == NULL)
        slash = strrchr(base, '/');
    if (slash != NULL)
        slash[1] = 0;
    else
        base[0] = 0;

    need = strlen(base) + strlen(fileName) + 1;
    if (need > sizeof(temp))
        return 0;
    strcpy(temp, base);
    strcat(temp, fileName);

    n = GetFullPathNameA(temp, outSize, out, NULL);
    return n != 0 && n < outSize;
}

static int RcdCueReadFileInfo(RCD_CUE_FILE *f)
{
    HANDLE h;
    DWORD low;
    DWORD high;

    h = CreateFileA(f->FullPath,
                    GENERIC_READ,
                    FILE_SHARE_READ,
                    NULL,
                    OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL,
                    NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;

    SetLastError(ERROR_SUCCESS);
    high = 0;
    low = GetFileSize(h, &high);
    if (low == 0xFFFFFFFFUL && GetLastError() != ERROR_SUCCESS) {
        CloseHandle(h);
        return 0;
    }

    f->SizeLow = low;
    f->SizeHigh = high;
    CloseHandle(h);
    return 1;
}

static int RcdCueParseFileDirective(char *p,
                                    char *name,
                                    DWORD nameSize,
                                    char *type,
                                    DWORD typeSize)
{
    char *start;
    char *end;
    size_t len;

    p = RcdCueSkipSpace(p);
    if (*p == '"') {
        p++;
        start = p;
        end = strchr(start, '"');
        if (end == NULL)
            return 0;
        len = (size_t)(end - start);
        if (len == 0 || len >= nameSize)
            return 0;
        memcpy(name, start, len);
        name[len] = 0;
        p = end + 1;
    } else {
        start = p;
        while (*p != 0 && !isspace((unsigned char)*p))
            p++;
        len = (size_t)(p - start);
        if (len == 0 || len >= nameSize)
            return 0;
        memcpy(name, start, len);
        name[len] = 0;
    }

    p = RcdCueSkipSpace(p);
    start = p;
    while (*p != 0 && !isspace((unsigned char)*p))
        p++;
    len = (size_t)(p - start);
    if (len == 0 || len >= typeSize)
        return 0;
    memcpy(type, start, len);
    type[len] = 0;
    return 1;
}

static int RcdParseCue(const char *cuePath, RCD_CUE_DISC *disc)
{
    FILE *fp;
    char cueFull[MAX_PATH];
    char line[RCD_CUE_LINE_MAX];
    char *p;
    char *q;
    DWORD lineNo;
    int currentFile;
    int currentTrack;
    DWORD n;

    ZeroMemory(disc, sizeof(*disc));

    n = GetFullPathNameA(cuePath, sizeof(cueFull), cueFull, NULL);
    if (n == 0 || n >= sizeof(cueFull)) {
        PrintWinError("resolve CUE path");
        return 0;
    }
    strncpy(disc->CuePath, cueFull, sizeof(disc->CuePath) - 1);
    disc->CuePath[sizeof(disc->CuePath) - 1] = 0;

    fp = fopen(cueFull, "rt");
    if (fp == NULL) {
        RcdPrintImageOpenFailure(cueFull);
        return 0;
    }

    lineNo = 0;
    currentFile = -1;
    currentTrack = -1;

    while (fgets(line, sizeof(line), fp) != NULL) {
        RCD_CUE_FILE *cf;
        RCD_CUE_TRACK *ct;
        char fileName[RCD_MAX_PATH];
        char fileType[RCD_CUE_TYPE_LEN];
        unsigned long number;
        char mode[RCD_CUE_MODE_LEN];
        char timeText[32];
        DWORD frames;

        lineNo++;
        RcdCueTrimRight(line);
        p = RcdCueSkipSpace(line);

        if (lineNo == 1 &&
            (unsigned char)p[0] == 0xEF &&
            (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF) {
            p += 3;
        }

        if (*p == 0 || *p == ';')
            continue;

        if (RcdCueKeyword(p, "REM") ||
            RcdCueKeyword(p, "TITLE") ||
            RcdCueKeyword(p, "PERFORMER") ||
            RcdCueKeyword(p, "SONGWRITER") ||
            RcdCueKeyword(p, "FLAGS") ||
            RcdCueKeyword(p, "ISRC") ||
            RcdCueKeyword(p, "CATALOG")) {
            continue;
        }

        if (RcdCueKeyword(p, "FILE")) {
            if (disc->FileCount >= RCD_CUE_MAX_FILES) {
                printf("CUE parse error at line %lu: too many FILE entries.\n", lineNo);
                fclose(fp);
                return 0;
            }

            if (!RcdCueParseFileDirective(p + 4,
                                          fileName, sizeof(fileName),
                                          fileType, sizeof(fileType))) {
                printf("CUE parse error at line %lu: invalid FILE directive.\n", lineNo);
                fclose(fp);
                return 0;
            }

            currentFile = (int)disc->FileCount;
            disc->FileCount++;
            currentTrack = -1;
            cf = &disc->Files[currentFile];
            strncpy(cf->Name, fileName, sizeof(cf->Name) - 1);
            strncpy(cf->Type, fileType, sizeof(cf->Type) - 1);
            cf->Name[sizeof(cf->Name) - 1] = 0;
            cf->Type[sizeof(cf->Type) - 1] = 0;

            if (!RcdCueResolveFile(cueFull,
                                   cf->Name,
                                   cf->FullPath,
                                   sizeof(cf->FullPath))) {
                printf("CUE parse error at line %lu: FILE path is too long or invalid.\n", lineNo);
                fclose(fp);
                return 0;
            }

            if (!RcdCueReadFileInfo(cf)) {
                RcdPrintImageOpenFailure(cf->FullPath);
                fclose(fp);
                return 0;
            }
            continue;
        }

        if (RcdCueKeyword(p, "TRACK")) {
            if (currentFile < 0) {
                printf("CUE parse error at line %lu: TRACK before FILE.\n", lineNo);
                fclose(fp);
                return 0;
            }
            if (disc->TrackCount >= RCD_CUE_MAX_TRACKS) {
                printf("CUE parse error at line %lu: too many TRACK entries.\n", lineNo);
                fclose(fp);
                return 0;
            }

            number = 0;
            mode[0] = 0;
            if (sscanf(p + 5, "%lu %31s", &number, mode) != 2 ||
                number == 0 || number > 99) {
                printf("CUE parse error at line %lu: invalid TRACK directive.\n", lineNo);
                fclose(fp);
                return 0;
            }

            if (disc->TrackCount != 0 &&
                disc->Tracks[disc->TrackCount - 1].Number == number) {
                printf("CUE parse error at line %lu: duplicate TRACK %02lu.\n",
                       lineNo, number);
                fclose(fp);
                return 0;
            }

            currentTrack = (int)disc->TrackCount;
            disc->TrackCount++;
            ct = &disc->Tracks[currentTrack];
            ZeroMemory(ct, sizeof(*ct));
            ct->Number = (DWORD)number;
            ct->FileIndex = (DWORD)currentFile;
            ct->Index00 = RCD_CUE_TIME_NONE;
            ct->Index01 = RCD_CUE_TIME_NONE;
            strncpy(ct->Mode, mode, sizeof(ct->Mode) - 1);
            ct->Mode[sizeof(ct->Mode) - 1] = 0;
            continue;
        }

        if (RcdCueKeyword(p, "INDEX")) {
            unsigned long indexNo;

            if (currentTrack < 0) {
                printf("CUE parse error at line %lu: INDEX before TRACK.\n", lineNo);
                fclose(fp);
                return 0;
            }

            indexNo = 0;
            timeText[0] = 0;
            if (sscanf(p + 5, "%lu %31s", &indexNo, timeText) != 2 ||
                !RcdCueParseTime(timeText, &frames)) {
                printf("CUE parse error at line %lu: invalid INDEX.\n", lineNo);
                fclose(fp);
                return 0;
            }

            ct = &disc->Tracks[currentTrack];
            if (indexNo == 0) {
                ct->Index00 = frames;
                ct->HaveIndex00 = 1;
            } else if (indexNo == 1) {
                ct->Index01 = frames;
                ct->HaveIndex01 = 1;
            } else {
                printf("CUE parse error at line %lu: INDEX %02lu is not supported in stage 1.\n",
                       lineNo, indexNo);
                fclose(fp);
                return 0;
            }
            continue;
        }

        if (RcdCueKeyword(p, "PREGAP") || RcdCueKeyword(p, "POSTGAP")) {
            int isPregap;

            if (currentTrack < 0) {
                printf("CUE parse error at line %lu: gap directive before TRACK.\n", lineNo);
                fclose(fp);
                return 0;
            }

            isPregap = RcdCueKeyword(p, "PREGAP");
            q = p + (isPregap ? 6 : 7);
            q = RcdCueSkipSpace(q);
            if (!RcdCueParseTime(q, &frames)) {
                printf("CUE parse error at line %lu: invalid %s time.\n",
                       lineNo, isPregap ? "PREGAP" : "POSTGAP");
                fclose(fp);
                return 0;
            }

            ct = &disc->Tracks[currentTrack];
            if (isPregap) {
                ct->Pregap = frames;
                ct->HavePregap = 1;
            } else {
                ct->Postgap = frames;
                ct->HavePostgap = 1;
            }
            continue;
        }

        printf("CUE parse error at line %lu: unsupported directive.\n", lineNo);
        fclose(fp);
        return 0;
    }

    fclose(fp);

    if (disc->FileCount == 0) {
        printf("Invalid CUE: no FILE entries.\n");
        return 0;
    }
    if (disc->TrackCount == 0) {
        printf("Invalid CUE: no TRACK entries.\n");
        return 0;
    }

    for (n = 0; n < disc->TrackCount; n++) {
        if (!disc->Tracks[n].HaveIndex01) {
            printf("Invalid CUE: TRACK %02lu has no INDEX 01.\n",
                   disc->Tracks[n].Number);
            return 0;
        }
    }

    return 1;
}

static DWORD RcdCueModeToDiscMode(const char *mode,
                                  DWORD *sectorSize,
                                  DWORD *payloadOffset,
                                  DWORD *payloadSize,
                                  DWORD *flags)
{
    *sectorSize = 0;
    *payloadOffset = 0;
    *payloadSize = 0;
    *flags = 0;

    if (_stricmp(mode, "MODE1/2048") == 0) {
        *sectorSize = 2048;
        *payloadSize = 2048;
        *flags = RCD_TRACK_FLAG_DATA;
        return RCD_TRACK_MODE_MODE1_2048;
    }
    if (_stricmp(mode, "MODE1/2352") == 0) {
        *sectorSize = 2352;
        *payloadOffset = 16;
        *payloadSize = 2048;
        *flags = RCD_TRACK_FLAG_DATA;
        return RCD_TRACK_MODE_MODE1_2352;
    }
    if (_stricmp(mode, "MODE2/2352") == 0) {
        *sectorSize = 2352;
        *payloadOffset = 24;
        *payloadSize = 0; /* XA Form 1/2 is sector-dependent. */
        *flags = RCD_TRACK_FLAG_DATA | RCD_TRACK_FLAG_VAR_PAYLOAD;
        return RCD_TRACK_MODE_MODE2_2352;
    }
    if (_stricmp(mode, "AUDIO") == 0) {
        *sectorSize = 2352;
        *payloadSize = 2352;
        *flags = RCD_TRACK_FLAG_AUDIO;
        return RCD_TRACK_MODE_AUDIO;
    }
    return RCD_TRACK_MODE_UNKNOWN;
}

static int RcdBuildDiscMap(const RCD_CUE_DISC *disc,
                           DWORD target,
                           BYTE **packetOut,
                           DWORD *bytesOut)
{
    DWORD bytes;
    BYTE *packet;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_FILE_DESC *files;
    RCD_DISC_TRACK_DESC *tracks;
    DWORD fileSector[RCD_CUE_MAX_FILES];
    DWORD fileFrames[RCD_CUE_MAX_FILES];
    DWORD fileBase[RCD_CUE_MAX_FILES];
    DWORD i;
    DWORD j;
    DWORD base;
    DWORD gapAdjust;

    *packetOut = NULL;
    *bytesOut = 0;

    if (disc->FileCount == 0 || disc->FileCount > RCD_DISC_MAP_MAX_FILES ||
        disc->TrackCount == 0 || disc->TrackCount > RCD_DISC_MAP_MAX_TRACKS) {
        printf("CUE map is outside RetroCD limits.\n");
        return 0;
    }

    ZeroMemory(fileSector, sizeof(fileSector));
    ZeroMemory(fileFrames, sizeof(fileFrames));
    ZeroMemory(fileBase, sizeof(fileBase));

    /* Determine one physical frame size for each BINARY FILE. */
    for (i = 0; i < disc->TrackCount; i++) {
        DWORD ss, po, ps, fl, mode;
        DWORD fi;
        mode = RcdCueModeToDiscMode(disc->Tracks[i].Mode, &ss, &po, &ps, &fl);
        if (mode == RCD_TRACK_MODE_UNKNOWN || ss == 0) {
            puts("CUE parse error: unsupported track mode.");
            return 0;
        }
        fi = disc->Tracks[i].FileIndex;
        if (fi >= disc->FileCount) {
            printf("Internal CUE map error: invalid FILE index.\n");
            return 0;
        }
        if (fileSector[fi] == 0)
            fileSector[fi] = ss;
        else if (fileSector[fi] != ss) {
            printf("Different physical sector sizes inside one FILE are not supported yet.\n");
            return 0;
        }
    }

    base = 0;
    for (i = 0; i < disc->FileCount; i++) {
        if (fileSector[i] == 0) {
            printf("CUE FILE %lu has no TRACK entries.\n", i);
            return 0;
        }
        if (disc->Files[i].SizeHigh != 0) {
            printf("CUE image files larger than 4 GiB are not supported yet.\n");
            return 0;
        }
        if ((disc->Files[i].SizeLow % fileSector[i]) != 0) {
            printf("CUE image size is not a multiple of its physical sector size:\n  %s\n",
                   disc->Files[i].FullPath);
            return 0;
        }
        fileFrames[i] = disc->Files[i].SizeLow / fileSector[i];
        fileBase[i] = base;
        base += fileFrames[i];
    }

    bytes = sizeof(RCD_DISC_MAP_HEADER) +
            disc->FileCount * sizeof(RCD_DISC_FILE_DESC) +
            disc->TrackCount * sizeof(RCD_DISC_TRACK_DESC);
    packet = (BYTE *)malloc(bytes);
    if (packet == NULL) {
        printf("Not enough memory to build CUE disc map.\n");
        return 0;
    }
    ZeroMemory(packet, bytes);

    hdr = (RCD_DISC_MAP_HEADER *)packet;
    files = (RCD_DISC_FILE_DESC *)(packet + sizeof(*hdr));
    tracks = (RCD_DISC_TRACK_DESC *)((BYTE *)files +
             disc->FileCount * sizeof(*files));

    hdr->Signature = RCD_DISC_MAP_SIGNATURE;
    hdr->Version = RCD_DISC_MAP_VERSION;
    hdr->TotalBytes = bytes;
    hdr->Target = target;
    hdr->ImageType = RCD_IMAGE_TYPE_CUE_BIN;
    hdr->FileCount = disc->FileCount;
    hdr->TrackCount = disc->TrackCount;
    strncpy(hdr->CuePath, disc->CuePath, sizeof(hdr->CuePath) - 1);

    for (i = 0; i < disc->FileCount; i++) {
        strncpy(files[i].Path, disc->Files[i].FullPath, sizeof(files[i].Path) - 1);
        strncpy(files[i].Type, disc->Files[i].Type, sizeof(files[i].Type) - 1);
        files[i].SizeLow = disc->Files[i].SizeLow;
        files[i].SizeHigh = disc->Files[i].SizeHigh;
        files[i].SectorSize = fileSector[i];
        files[i].FrameCount = fileFrames[i];
        files[i].DiscBaseLba = fileBase[i];
    }

    gapAdjust = 0;
    for (i = 0; i < disc->TrackCount; i++) {
        const RCD_CUE_TRACK *src;
        RCD_DISC_TRACK_DESC *dst;
        DWORD ss, po, ps, fl, mode;

        src = &disc->Tracks[i];
        dst = &tracks[i];
        mode = RcdCueModeToDiscMode(src->Mode, &ss, &po, &ps, &fl);

        if (src->HavePregap)
            gapAdjust += src->Pregap;

        dst->Number = src->Number;
        dst->FileIndex = src->FileIndex;
        dst->Mode = mode;
        dst->Flags = fl;
        dst->Index00 = src->HaveIndex00 ? src->Index00 : RCD_DISC_TIME_NONE;
        dst->Index01 = src->Index01;
        dst->Pregap = src->HavePregap ? src->Pregap : 0;
        dst->Postgap = src->HavePostgap ? src->Postgap : 0;
        dst->DiscStartLba = fileBase[src->FileIndex] + src->Index01 + gapAdjust;
        dst->SectorSize = ss;
        dst->PayloadOffset = po;
        dst->PayloadSize = ps;

        if (src->HavePostgap)
            gapAdjust += src->Postgap;
    }

    hdr->LeadOutLba = base + gapAdjust;

    /* Basic monotonicity check before crossing the kernel boundary. */
    for (j = 1; j < disc->TrackCount; j++) {
        if (tracks[j].DiscStartLba < tracks[j - 1].DiscStartLba) {
            printf("Invalid CUE map: TRACK start LBAs are not monotonic.\n");
            free(packet);
            return 0;
        }
    }

    *packetOut = packet;
    *bytesOut = bytes;
    return 1;
}

/* Optional MDF/MDS format reader. This compiles into the same Win9x CLI,
 * leaving the proven CUE map ABI and both kernel drivers unchanged. */
#include "FORMATS\MDS\MDS_PARSER.C"
#include "FORMATS\NRG\NRG_DISC_MAP.C"
#include "FORMATS\CCD\CCD_PARSER.C"

static int RcdQueryDiscMap(HANDLE h, DWORD target, RCD_DISC_MAP_DIAG *diag)
{
    RCD_DISC_MAP_QUERY q;
    DWORD got;

    ZeroMemory(&q, sizeof(q));
    q.Target = target;
    ZeroMemory(diag, sizeof(*diag));
    got = 0;
    return DeviceIoControl(h,
                           IOCTL_RCD_GET_DISC_MAP,
                           &q,
                           sizeof(q),
                           diag,
                           sizeof(*diag),
                           &got,
                           NULL) != 0 && got == sizeof(*diag);
}

/* D5 experimental user-mode worker: launch once, after successful CUE mount.
 * Keep resident audio outside kernel. Windows 95 supports DETACHED_PROCESS. */
static int RcdStartAudioWorker(void)
{
    char exe[MAX_PATH];
    char command[MAX_PATH+32];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD n;
    n=GetModuleFileNameA(NULL,exe,sizeof(exe));
    if (!n || n>=sizeof(exe)-1) return 0;
    sprintf(command,"\"%s\" AUDIOWORKER",exe);
    ZeroMemory(&si,sizeof(si));
    ZeroMemory(&pi,sizeof(pi));
    si.cb=sizeof(si);
    si.dwFlags=STARTF_USESHOWWINDOW;
    si.wShowWindow=SW_HIDE;
    if (!CreateProcessA(exe,command,NULL,NULL,FALSE,DETACHED_PROCESS,NULL,NULL,&si,&pi))
        return 0;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

static int RcdMountCueImage(HANDLE h,
                     int haveLetter,
                     DWORD requestedLetter,
                     const char *cuePath)
{
    RCD_CUE_DISC *disc;
    BYTE *packet;
    DWORD bytes;
    DWORD target;
    DWORD letter;
    DWORD got;
    char drive[3];
    int ok;

    letter = RCD_LETTER_AUTO;
    if (!ResolveExistingDrive(h, haveLetter, requestedLetter, &target, &letter))
        return 2;

    disc = (RCD_CUE_DISC *)malloc(sizeof(*disc));
    if (disc == NULL) {
        printf("Not enough memory for CUE parser.\n");
        return 2;
    }

    packet = NULL;
    bytes = 0;
    ok = RcdParseCue(cuePath, disc);
    if (ok)
        ok = RcdBuildDiscMap(disc, target, &packet, &bytes);

    if (!ok) {
        free(disc);
        return 2;
    }

    got = 0;
    if (!DeviceIoControl(h,
                         IOCTL_RCD_MOUNT_DISC_MAP,
                         packet,
                         bytes,
                         NULL,
                         0,
                         &got,
                         NULL)) {
        PrintWinError("mount CUE/BIN image");
        free(packet);
        free(disc);
        return 3;
    }

    RcdNotifyExplorerAfterMount98(letter);

    if (letter < 26) {
        FormatDrive(letter, drive);
        /* FormatDrive already returns "E:": do not append another colon. */
        printf("CUE/BIN image mounted in %s %s\n", drive, cuePath);
    } else {
        printf("CUE/BIN image mounted in target %lu: %s\n", target, cuePath);
    }

    {
        DWORD t;
        int haveAudio=0;
        for (t=0; t<disc->TrackCount; t++)
            if (_stricmp(disc->Tracks[t].Mode,"AUDIO")==0) haveAudio=1;
        gRcdMountedHasAudio = haveAudio;
        if (haveAudio) {
            if (!RcdStartAudioWorker()) {
                printf("Warning: CDDA worker could not start (PLAY unavailable).\n");
            }
        }
    }
    free(packet);
    free(disc);
    return 0;
}

/* CloneCD v3 uses the proven CUE/BIN disc-map ABI. IMG is a single
 * raw 2352-byte BINARY file, streamed without any conversion. */
static int RcdMountCcdImage(HANDLE h, int haveLetter,
                           DWORD requestedLetter, const char *ccdPath)
{
    RCD_CUE_DISC *disc;
    RCD_CCD_METADATA metadata;
    BYTE *packet;
    DWORD bytes, target, letter, got, i;
    char drive[3];
    int ok, haveAudio;

    letter = RCD_LETTER_AUTO;
    if (!ResolveExistingDrive(h, haveLetter, requestedLetter, &target, &letter))
        return 2;
    disc = (RCD_CUE_DISC *)malloc(sizeof(*disc));
    if (disc == NULL) {
        puts("Not enough memory for CCD parser.");
        return 2;
    }
    packet = NULL;
    bytes = 0;
    ZeroMemory(&metadata, sizeof(metadata));
    ok = RcdParseCcdEx(ccdPath, disc, &metadata);
    if (ok)
        ok = RcdBuildCcdDiscMap(disc, &metadata, target, &packet, &bytes);
    free(metadata.Entries);
    if (!ok) {
        free(disc);
        return 2;
    }
    got = 0;
    if (!DeviceIoControl(h, IOCTL_RCD_MOUNT_DISC_MAP,
                         packet, bytes, NULL, 0, &got, NULL)) {
        PrintWinError("mount CCD/IMG image");
        free(packet);
        free(disc);
        return 3;
    }
    RcdNotifyExplorerAfterMount98(letter);
    if (letter < 26) {
        FormatDrive(letter, drive);
        printf("CCD/IMG image mounted in %s %s\n", drive, ccdPath);
    } else {
        printf("CCD/IMG image mounted in target %lu: %s\n", target, ccdPath);
    }
    haveAudio = 0;
    for (i = 0; i < disc->TrackCount; ++i)
        if (_stricmp(disc->Tracks[i].Mode, "AUDIO") == 0)
            haveAudio = 1;
    gRcdMountedHasAudio = haveAudio;
    if (haveAudio && !RcdStartAudioWorker())
        puts("Warning: CDDA worker could not start (PLAY unavailable).");
    free(packet);
    free(disc);
    return 0;
}

static int RcdMountMdsImage(HANDLE h, int haveLetter,
                           DWORD requestedLetter, const char *mdsPath)
{
    BYTE *packet;
    DWORD bytes, target, letter, got;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_TRACK_DESC *tr;
    DWORD i;
    int audio;
    char drive[3];

    letter=RCD_LETTER_AUTO;
    if (!ResolveExistingDrive(h,haveLetter,requestedLetter,&target,&letter))
        return 2;
    packet=NULL;
    bytes=0;
    if (!RcdBuildMdsDiscMap(mdsPath,target,&packet,&bytes))
        return 2;
    got=0;
    if (!DeviceIoControl(h,IOCTL_RCD_MOUNT_DISC_MAP,
                         packet,bytes,NULL,0,&got,NULL)) {
        PrintWinError("mount MDF/MDS image");
        free(packet);
        return 3;
    }
    RcdNotifyExplorerAfterMount98(letter);
    if (letter<26) {
        FormatDrive(letter,drive);
        printf("MDF/MDS image mounted in %s %s\n",drive,mdsPath);
    } else {
        printf("MDF/MDS image mounted in target %lu: %s\n",target,mdsPath);
    }
    hdr=(RCD_DISC_MAP_HEADER *)packet;
    tr=(RCD_DISC_TRACK_DESC *)(packet+sizeof(*hdr)+
                               hdr->FileCount*sizeof(RCD_DISC_FILE_DESC));
    audio=0;
    for (i=0;i<hdr->TrackCount;++i)
        if (tr[i].Mode==RCD_TRACK_MODE_AUDIO) audio=1;
    gRcdMountedHasAudio = audio;
    if (audio && !RcdStartAudioWorker())
        printf("Warning: CDDA worker could not start (PLAY unavailable).\n");
    free(packet);
    return 0;
}

static int RcdMountNrgImage(HANDLE h, int haveLetter,
                           DWORD requestedLetter, const char *nrgPath)
{
    BYTE *packet;
    DWORD bytes,target,letter,got,i;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_TRACK_DESC *tracks;
    int haveAudio;
    char drive[3];
    letter=RCD_LETTER_AUTO;
    if (!ResolveExistingDrive(h,haveLetter,requestedLetter,&target,&letter))
        return 2;
    packet=NULL;bytes=0;
    if (!RcdBuildNrgDiscMap(nrgPath,target,&packet,&bytes))
        return 2;
    got=0;
    if (!DeviceIoControl(h,IOCTL_RCD_MOUNT_DISC_MAP,
                         packet,bytes,NULL,0,&got,NULL)) {
        PrintWinError("mount NRG image (requires matching RetroCD drivers)");
        free(packet);
        return 3;
    }
    RcdNotifyExplorerAfterMount98(letter);
    if (letter<26) {
        FormatDrive(letter,drive);
        printf("NRG image mounted in %s %s\n",drive,nrgPath);
    } else
        printf("NRG image mounted in target %lu: %s\n",target,nrgPath);
    hdr=(RCD_DISC_MAP_HEADER *)packet;
    tracks=(RCD_DISC_TRACK_DESC *)(packet+sizeof(*hdr)+
              hdr->FileCount*sizeof(RCD_DISC_FILE_DESC));
    haveAudio=0;
    for (i=0;i<hdr->TrackCount;i++)
        if (tracks[i].Mode==RCD_TRACK_MODE_AUDIO) haveAudio=1;
    gRcdMountedHasAudio = haveAudio;
    if (haveAudio && !RcdStartAudioWorker())
        puts("Warning: CDDA worker could not start (PLAY unavailable).");
    free(packet);
    return 0;
}

static int RcdMdfFindDescriptor(const char *mdfPath, char *mdsPath)
{
    char *ext;
    DWORD attr;
    if (strlen(mdfPath)>=RCD_MAX_PATH) return 0;
    strcpy(mdsPath,mdfPath);
    ext=strrchr(mdsPath,'.');
    if (!ext || (size_t)(ext-mdsPath)+4>=RCD_MAX_PATH) return 0;
    strcpy(ext,".mds");
    attr=GetFileAttributesA(mdsPath);
    if (attr==0xFFFFFFFFUL || (attr & FILE_ATTRIBUTE_DIRECTORY)!=0) {
        strcpy(ext,".MDS");
        attr=GetFileAttributesA(mdsPath);
    }
    if (attr==0xFFFFFFFFUL || (attr & FILE_ATTRIBUTE_DIRECTORY)!=0)
        return 0;
    return 1;
}

static int RcdMdxCliReadAt(void *opaque, RCD_MDX_U32 offset,
                           RCD_MDX_U8 *buf, RCD_MDX_U32 bytes)
{
    FILE *fp = (FILE *)opaque;
    if (offset > 0x7fffffffU || fseek(fp,(long)offset,SEEK_SET)!=0)
        return 0;
    return fread(buf,1,bytes,fp)==bytes;
}

/* v3 is a separate ABI: legacy single-track requests still use v2.
 * Metadata is authenticated in user mode; the kernel re-validates the
 * complete range table and reads its own ISO PVD before publishing media. */
static int RcdNtExchangeRaw(HANDLE control,DWORD code,void *request,
                            DWORD requestBytes,RCD04_REPLY *reply,const char *image);
/* Probe a validated pure-audio candidate before any mount IOCTL.
 * Working buffers are temporary and bounded exactly as in the player. */
static int RcdMdxCliAudioProbe(FILE *fp,const RCD_MDX_MULTI_DISC *disc,
                               RCD_MDX_AUDIO_MAP *map)
{
    RCD_MDX_MULTI_READER reader;
    RCD_MDX_GROUP *groups=NULL;
    RCD_MDX_U8 *table=NULL,*packed=NULL,*cache=NULL,*compressed=NULL;
    RCD_MDX_U32 shift,i,ng=1,np=1,good,ignored;
    int rc;
    rc=RcdMdxAudioMapCandidate(disc,&shift);
    if(rc!=RCD_MDX_OK)return rc;
    for(i=0;i<disc->TrackCount;++i){
        const RCD_MDX_MULTI_TRACK *t=&disc->Tracks[i];
        if(t->Image.TableOffset){
            if(t->Image.GroupCount>ng)ng=t->Image.GroupCount;
            if(t->TableBytes>np)np=t->TableBytes;
        }
    }
    if(ng>16384U || np>65536U)return RCD_MDX_BOUNDS;
    groups=(RCD_MDX_GROUP*)malloc(ng*sizeof(*groups));
    table=(RCD_MDX_U8*)malloc(ng*2U);
    packed=(RCD_MDX_U8*)malloc(np);
    cache=(RCD_MDX_U8*)malloc(RCD_MDX_GROUP_BUFFER);
    compressed=(RCD_MDX_U8*)malloc(RCD_MDX_GROUP_BUFFER);
    rc=RCD_MDX_BOUNDS;
    if(groups && table && packed && cache && compressed){
        rc=RcdMdxMultiAttach(&reader,disc,groups,ng,table,ng*2U,packed,np,
                             cache,compressed,fp,RcdMdxCliReadAt,
                             RcdMdxInflateRaw,RcdMdxInflateZlib);
        if(rc==RCD_MDX_OK){
            rc=RcdMdxAudioMapProbe(&reader,map,&good,&ignored);
#if !RCD_RELEASE_BUILD
            printf("Pure audio MDX Q probe: code=%d valid=%lu ignored=%lu\n",
                   rc,(unsigned long)good,(unsigned long)ignored);
#endif
        }
    }
    free(groups);free(table);free(packed);free(cache);free(compressed);
    return rc;
}

static int RcdMountMdxMultiImage(HANDLE h,DWORD target,DWORD letter,
                                 const char *path,
                                 const RCD_MDX_MULTI_DISC *disc,
                                 const RCD_MDX_U8 *descriptor,
                                 RCD_MDX_U32 descBytes,
                                 RCD_MDX_U32 errorOffset,
                                 RCD_MDX_U32 errorCount,
                                 const RCD_MDX_DPM_VIEW *dpm,int nt,
                                 const RCD_MDX_AUDIO_MAP *audioMap,DWORD ntTarget)
{
    RCD_MDX_MULTI_MOUNT *req;
    RCD_MDX_U32 size,written,baseSize,i,dpmBytes;
    RCD_MDX_U8 *dpmWire=NULL;
    DWORD got;
    int rc,needsIndex=0;
    char drive[3];
    baseSize=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+
         disc->TrackCount*sizeof(RCD_MDX_MULTI_MOUNT_TRACK);
    for (i=0;i<disc->TrackCount;++i)
        if (disc->Tracks[i].DiscLba!=disc->Tracks[i].Index01Lba)
            needsIndex=1;
    dpmBytes=RcdMdxDpmBytes(dpm);
    if(audioMap){
        if(errorCount || dpmBytes || audioMap->Disc!=disc)return 2;
        size=baseSize+disc->TrackCount*4U+4U;
    }else
        size=baseSize+(needsIndex ? disc->TrackCount*4U : 0U)+
             (errorCount ? 4U+errorCount*4U : 0U)+dpmBytes;
    req=(RCD_MDX_MULTI_MOUNT *)malloc(size);
    if (!req) return 2;
    if (dpmBytes) {
        dpmWire=(RCD_MDX_U8 *)malloc(dpmBytes);
        if (!dpmWire) { free(req); return 2; }
        RcdMdxDpmWrite(dpmWire,dpm);
    }
    if(audioMap)
        rc=RcdMdxAudioBuildPacket(audioMap,target,path,req,size,&written);
    else {
        rc=RcdMdxMultiBuildPacket(disc,target,path,req,size,&written);
        if (rc==RCD_MDX_OK)
            rc=RcdMdxMultiAppendIndexes(req,size,&written,disc);
        if (rc==RCD_MDX_OK)
            rc=RcdMdxMultiAppendErrors(req,size,&written,descriptor,
                                       descBytes,errorOffset,errorCount);
        if (rc==RCD_MDX_OK && dpmBytes)
            rc=RcdMdxMultiAppendDpm(req,size,&written,dpmWire,dpmBytes);
    }
    free(dpmWire);
    if (rc==RCD_MDX_OK &&
        !MultiByteToWideChar(CP_ACP,0,path,-1,
            (LPWSTR)req->WidePath,RCD_MDX_MULTI_MOUNT_PATH))
        rc=RCD_MDX_BOUNDS;
    if (rc!=RCD_MDX_OK || written!=size) {
        printf("MDX multi-track packet invalid (code %d).\n",rc);
        free(req);
        return 2;
    }
    got=0;
    if(nt){
        RCD04_REPLY reply;
        rc=RcdNtExchangeRaw(h,RCD06_MDX_MULTI_IOCTL,req,size,&reply,path);
    }else{
        rc=DeviceIoControl(h,IOCTL_RCD_MOUNT_MDX_MULTI,req,size,
                           NULL,0,&got,NULL) ? 0 : 3;
        if(rc)PrintWinError("mount multi-track MDX (requires v3 Win9x driver)");
    }
    if(rc) {free(req);return rc;}
    else {
        /* AUDIOWORKER uses only stored-sector addresses for PCM reads.
         * Keep the legacy v3 prefix without the optional TOC indexes and
         * unreadable-LBA list; its cache remains binary-compatible. */
        if(!audioMap){
            req->Version=RCD_MDX_MULTI_MOUNT_VERSION;
            req->TotalBytes=baseSize;
        }
        if(nt)req->Target=ntTarget; /* endpoint selects slot; wire remains v2 Target 0 */
        if (!RcdMdxAudioCacheStore(req,req->TotalBytes))
            puts("Note: MDX audio cache unavailable; first PLAY may be slow.");
        if(nt){free(req);return 0;}
        RcdNotifyExplorerAfterMount98(letter);
        if (letter<26) {
            FormatDrive(letter,drive);
            printf("MDX mounted in %s (%lu tracks): %s\n",
                   drive,(unsigned long)disc->TrackCount,path);
        } else
            printf("MDX mounted in target %lu (%lu tracks): %s\n",
                   (unsigned long)target,(unsigned long)disc->TrackCount,path);
    }
    free(req);
    return rc;
}

#if !RCD_RELEASE_BUILD
/* MDX_DIAG1: bounded metadata-only diagnostics for unsupported images.
 * No change to accepted formats, driver ABI, or data path. */
static void RcdMdxDiagDescriptor(const RCD_MDX_U8 *desc,
                                 RCD_MDX_U32 bytes)
{
    RCD_MDX_U32 session, records, count, i, pos, footer;
    if (!desc || bytes < 0x60U) {
        puts("MDX DIAG1: descriptor too short for session metadata.");
        return;
    }
    session=RcdMdxLe32(desc+0x50);
    printf("MDX DIAG1: version=%u.%u, medium=0x%04lX, sessions=%lu, "
           "session-offset=0x%08lX\n",
           (unsigned)desc[16],(unsigned)desc[17],
           (unsigned long)RcdMdxLe16(desc+0x12),
           (unsigned long)RcdMdxLe16(desc+0x14),
           (unsigned long)session);
    if (session>bytes || bytes-session<0x20U) {
        puts("MDX DIAG1: session offset outside decrypted descriptor.");
        return;
    }
    count=desc[session+10];
    records=RcdMdxLe32(desc+session+0x14);
    printf("MDX DIAG1: records=%lu, track-table=0x%08lX\n",
           (unsigned long)count,(unsigned long)records);
    if (!count || records>bytes || count>(bytes-records)/0x50U) {
        puts("MDX DIAG1: track table outside decrypted descriptor.");
        return;
    }
    for (i=0;i<count && i<24U;++i) {
        pos=records+i*0x50U;
        footer=RcdMdxLe32(desc+pos+0x34);
        printf("MDX DIAG1: record[%lu] id=0x%02X mode=0x%02X "
               "sub=0x%02X sector=%lu lba=%lu base=0x%08lX "
               "footer=0x%08lX aux2C=0x%08lX "
               "aux30=0x%08lX aux3C=0x%08lX\n",
               (unsigned long)i,(unsigned)desc[pos+4],
               (unsigned)desc[pos],(unsigned)desc[pos+1],
               (unsigned long)RcdMdxLe16(desc+pos+0x10),
               (unsigned long)RcdMdxLe32(desc+pos+0x38),
               (unsigned long)RcdMdxLe32(desc+pos+0x28),
               (unsigned long)footer,
               (unsigned long)RcdMdxLe32(desc+pos+0x2c),
               (unsigned long)RcdMdxLe32(desc+pos+0x30),
               (unsigned long)RcdMdxLe32(desc+pos+0x3c));
        if (desc[pos+4]>=1U && desc[pos+4]<=99U &&
            footer<=bytes && bytes-footer>=0x20U) {
            printf("MDX DIAG1:   track %u footer flags=0x%02X "
                   "sectors=%lu group=%lu table-rel=0x%08lX\n",
                   (unsigned)desc[pos+4],(unsigned)desc[footer+4],
                   (unsigned long)RcdMdxLe32(desc+footer+0x10),
                   (unsigned long)RcdMdxLe32(desc+footer+0x0c),
                   (unsigned long)RcdMdxLe32(desc+footer+0x18));
        }
    }
    if (count>24U)
        printf("MDX DIAG1: %lu additional records omitted.\n",
               (unsigned long)(count-24U));
}

/* MDXMETA: metadata-only dump. This does not require a RetroCD driver,
 * does not mount the image and does not modify any image bytes. */
static void RcdMdxMetaHex(const char *name,const RCD_MDX_U8 *data,
                          RCD_MDX_U32 bytes,RCD_MDX_U32 base)
{
    RCD_MDX_U32 i,j;
    printf("MDXMETA %s: %lu bytes, offset=0x%08lX\n",
           name,(unsigned long)bytes,(unsigned long)base);
    for (i=0;i<bytes;i+=16U) {
        printf("%08lX:",(unsigned long)(base+i));
        for (j=0;j<16U;++j) {
            if (j<bytes-i) printf(" %02X",(unsigned)data[i+j]);
            else printf("   ");
        }
        printf("  |");
        for (j=0;j<16U && j<bytes-i;++j) {
            unsigned char c=data[i+j];
            putchar(c>=32U && c<=126U ? c : '.');
        }
        puts("|");
    }
}

static int CmdMdxMeta(const char *path,int sample,
                      RCD_MDX_U32 sampleLba)
{
    FILE *fp;
    long fileLength;
    RCD_MDX_U8 first[64], subchannel[96];
    RCD_MDX_U8 *decoded,*trailer;
    RCD_MDX_U32 imageBytes,descBytes,footerOffset,footerLen,rawBytes;
    RCD_MDX_U32 subOffset;
    RCD_MDX_IMAGE image;
    int rc,result;

    fp=fopen(path,"rb");
    if (!fp) {
        printf("MDXMETA: cannot open MDX: %s\n",path);
        return 2;
    }
    result=2;
    decoded=NULL;
    trailer=NULL;
    if (fseek(fp,0,SEEK_END)!=0 || (fileLength=ftell(fp))<0 ||
        fileLength>0x7fffffffL || fileLength<64L) {
        puts("MDXMETA: invalid image size (maximum supported: 2 GiB).");
        goto Done;
    }
    imageBytes=(RCD_MDX_U32)fileLength;
    if (!RcdMdxCliReadAt(fp,0,first,sizeof(first)) ||
        !RcdMdxHasMagic(first)) {
        puts("MDXMETA: invalid MDX signature or short header.");
        goto Done;
    }
    footerOffset=RcdMdxLe32(first+48);
    footerLen=RcdMdxLe32(first+56);
    printf("MDXMETA v1: image=%lu, version=%u.%u, "
           "footer=0x%08lX, footer-len=%lu\n",
           (unsigned long)imageBytes,(unsigned)first[16],
           (unsigned)first[17],(unsigned long)footerOffset,
           (unsigned long)footerLen);
    RcdMdxMetaHex("RAW_HEADER",first,sizeof(first),0);
    if (footerLen<80U || footerLen>2112U ||
        footerOffset>imageBytes || footerLen>imageBytes-footerOffset) {
        puts("MDXMETA: invalid footer bounds.");
        goto Done;
    }
    /* Compressed/encrypted descriptor plus the 512-byte key/header block.
     * The bounds here match RcdMdxDecodeDescriptor's v2.x layout. */
    rawBytes=footerLen-64U+512U;
    if (rawBytes>imageBytes-footerOffset) {
        puts("MDXMETA: footer/key block extends beyond the image.");
        goto Done;
    }
    decoded=(RCD_MDX_U8 *)malloc(32768U);
    trailer=(RCD_MDX_U8 *)malloc(rawBytes);
    if (!decoded || !trailer) {
        puts("MDXMETA: not enough memory for metadata.");
        goto Done;
    }
    descBytes=0;
    rc=RcdMdxDecodeDescriptor(RcdMdxCliReadAt,fp,imageBytes,
                              decoded,32768U,&descBytes);
    printf("MDXMETA: descriptor decode=%d, decoded-bytes=%lu\n",
           rc,(unsigned long)descBytes);
    if (rc==RCD_MDX_OK) {
        RcdMdxDiagDescriptor(decoded,descBytes);
        RcdMdxMetaHex("DECODED_DESCRIPTOR",decoded,descBytes,0);
    }
    if (!RcdMdxCliReadAt(fp,footerOffset,trailer,rawBytes)) {
        puts("MDXMETA: unable to read the raw metadata trailer.");
        goto Done;
    }
    RcdMdxMetaHex("RAW_TRAILER",trailer,rawBytes,footerOffset);
    if (sample) {
        rc=RcdMdxParsePlainDescriptor(decoded,descBytes,imageBytes,&image);
        if (rc==RCD_MDX_OK && !image.TableOffset &&
            image.RawSectorBytes==2144U && sampleLba<image.SectorCount &&
            image.BaseOffset<imageBytes &&
            sampleLba<=(imageBytes-image.BaseOffset)/2144U) {
            subOffset=image.BaseOffset+sampleLba*2144U+2048U;
            if (subOffset>imageBytes || 96U>imageBytes-subOffset ||
                !RcdMdxCliReadAt(fp,subOffset,subchannel,96U)) {
                puts("MDXMETA: unable to read sample subchannel.");
                goto Done;
            }
            printf("MDXMETA: sample LBA=%lu, subchannel follows "
                   "2048 cooked bytes\n",(unsigned long)sampleLba);
            RcdMdxMetaHex("SUBCHANNEL_96",subchannel,96U,subOffset);
        } else {
            printf("MDXMETA: sample LBA=%lu not available "
                   "in this single-track uncompressed 2144 layout.\n",
                   (unsigned long)sampleLba);
        }
    }
    result=0;
Done:
    if (decoded) free(decoded);
    if (trailer) free(trailer);
    fclose(fp);
    return result;
}

/* MDXMARKS reads each cooked 2048-byte payload of uncompressed MODE1/2144
 * MDX files. An optional original CCD .IMG is compared by the same LBA,
 * using the actual raw-sector EDC, without manufacturing any read errors.
 * Bounded buffers, sequential reads, no driver, no writes to either image. */
static void RcdMdxMarksPrintRun(RCD_MDX_U32 first,RCD_MDX_U32 last)
{
    if (first==last)
        printf("MDX55 LBA %lu\n",(unsigned long)first);
    else
        printf("MDX55 LBA %lu-%lu\n",(unsigned long)first,
               (unsigned long)last);
}

static int CmdMdxMarks(const char *mdxPath,const char *imgPath)
{
    enum { BATCH=16 };
    FILE *mdx,*raw;
    long mdxLen,rawLen;
    RCD_MDX_U8 *descriptor,*mdxBuf,*rawBuf;
    RCD_MDX_U32 descriptorBytes,base,remaining,count,i,lba;
    RCD_MDX_U32 marked,badEdc,matched,mdxOnly,imgOnly,unchecked,good;
    RCD_MDX_U32 runStart,runLast;
    RCD_MDX_IMAGE image;
    unsigned long edcTable[256];
    int haveRun,withImg,result,rc,mark,edc;

    mdx=NULL;
    raw=NULL;
    descriptor=NULL;
    mdxBuf=NULL;
    rawBuf=NULL;
    result=2;
    withImg=(imgPath!=NULL);
    mdx=fopen(mdxPath,"rb");
    if (!mdx) {
        printf("MDXMARKS: cannot open MDX: %s\n",mdxPath);
        goto Done;
    }
    if (fseek(mdx,0,SEEK_END)!=0 || (mdxLen=ftell(mdx))<64L ||
        mdxLen>0x7fffffffL) {
        puts("MDXMARKS: invalid MDX length or file too large.");
        goto Done;
    }
    descriptor=(RCD_MDX_U8 *)malloc(32768U);
    mdxBuf=(RCD_MDX_U8 *)malloc((size_t)BATCH*2144U);
    if (!descriptor || !mdxBuf) {
        puts("MDXMARKS: not enough memory.");
        goto Done;
    }
    descriptorBytes=0;
    rc=RcdMdxDecodeDescriptor(RcdMdxCliReadAt,mdx,
                              (RCD_MDX_U32)mdxLen,
                              descriptor,32768U,&descriptorBytes);
    if (rc!=RCD_MDX_OK ||
        RcdMdxParsePlainDescriptor(descriptor,descriptorBytes,
                                   (RCD_MDX_U32)mdxLen,&image)!=RCD_MDX_OK ||
        image.TableOffset!=0 || image.RawSectorBytes!=2144U ||
        image.PayloadOffset!=0) {
        printf("MDXMARKS: unsupported MDX (descriptor decode=%d); "
               "requires uncompressed single-track MODE1/2144.\n",rc);
        goto Done;
    }
    if (withImg) {
        if (image.SectorCount>0x7fffffffUL/2352UL) {
            puts("MDXMARKS: original IMG would exceed 2 GiB.");
            goto Done;
        }
        raw=fopen(imgPath,"rb");
        if (!raw) {
            printf("MDXMARKS: cannot open original IMG: %s\n",imgPath);
            goto Done;
        }
        if (fseek(raw,0,SEEK_END)!=0 || (rawLen=ftell(raw))<0 ||
            (unsigned long)rawLen!=
                    (unsigned long)image.SectorCount*2352UL ||
            fseek(raw,0,SEEK_SET)!=0) {
            printf("MDXMARKS: IMG length must be exactly %lu bytes "
                   "(2352 x MDX sector count, aligned at LBA 0).\n",
                   (unsigned long)image.SectorCount*2352UL);
            goto Done;
        }
        rawBuf=(RCD_MDX_U8 *)malloc((size_t)BATCH*2352U);
        if (!rawBuf) {
            puts("MDXMARKS: not enough memory for raw IMG buffer.");
            goto Done;
        }
        RcdMdxMarksEdcTable(edcTable);
    }
    if (fseek(mdx,(long)image.BaseOffset,SEEK_SET)!=0) {
        puts("MDXMARKS: cannot seek to first MDX sector.");
        goto Done;
    }
    printf("MDXMARKS v1: sectors=%lu, mode=2048+96, original-IMG=%s\n",
           (unsigned long)image.SectorCount,withImg?"YES":"NO");
    puts("MDX55 lines show runs of cooked sectors entirely filled with 55h.");
    marked=badEdc=matched=mdxOnly=imgOnly=unchecked=good=0;
    haveRun=0;
    runStart=runLast=0;
    for (base=0;base<image.SectorCount;base+=count) {
        remaining=image.SectorCount-base;
        count=(remaining<BATCH)?remaining:BATCH;
        if (fread(mdxBuf,2144U,(size_t)count,mdx)!=(size_t)count ||
            (withImg && fread(rawBuf,2352U,(size_t)count,raw)!=
                        (size_t)count)) {
            printf("MDXMARKS: I/O error at LBA %lu\n",(unsigned long)base);
            goto Done;
        }
        for (i=0;i<count;++i) {
            lba=base+i;
            mark=RcdMdxDev31Bad55(&image,mdxBuf+i*2144U);
            if (mark) {
                ++marked;
                if (!haveRun) {
                    runStart=runLast=lba;
                    haveRun=1;
                } else if (lba==runLast+1U) {
                    runLast=lba;
                } else {
                    RcdMdxMarksPrintRun(runStart,runLast);
                    runStart=runLast=lba;
                }
            }
            if (withImg) {
                edc=RcdMdxMarksMode1Edc(rawBuf+i*2352U,edcTable);
                if (edc==RCD_MDX_MARKS_UNCHECKED) ++unchecked;
                else if (edc==RCD_MDX_MARKS_BAD_EDC) ++badEdc;
                else ++good;
                if (mark && edc==RCD_MDX_MARKS_BAD_EDC) ++matched;
                else if (mark) {
                    ++mdxOnly;
                    if (mdxOnly<=32U)
                        printf("MISMATCH: MDX55 at LBA %lu, "
                               "IMG EDC status=%d\n",
                               (unsigned long)lba,edc);
                } else if (edc==RCD_MDX_MARKS_BAD_EDC) {
                    ++imgOnly;
                    if (imgOnly<=32U)
                        printf("MISMATCH: IMG BAD_EDC at LBA %lu, "
                               "MDX not all-55\n",(unsigned long)lba);
                }
            }
        }
    }
    if (haveRun) RcdMdxMarksPrintRun(runStart,runLast);
    printf("MDXMARKS RESULT: MDX55=%lu, scanned=%lu\n",
           (unsigned long)marked,(unsigned long)image.SectorCount);
    if (withImg) {
        printf("IMG EDC: bad=%lu, good=%lu, unchecked=%lu\n",
               (unsigned long)badEdc,(unsigned long)good,
               (unsigned long)unchecked);
        printf("MAP COMPARE: match=%lu, only-MDX55=%lu, "
               "only-IMG-BAD_EDC=%lu\n",
               (unsigned long)matched,(unsigned long)mdxOnly,
               (unsigned long)imgOnly);
        if (!mdxOnly && !imgOnly && !unchecked)
            puts("MAP COMPARE: EXACT MATCH for all checked sectors.");
        else
            puts("MAP COMPARE: NOT EXACT / incomplete; inspect mismatches.");
        if (mdxOnly>32U || imgOnly>32U)
            puts("MAP COMPARE: mismatch listing truncated at 32 per class.");
    }
    result=0;
Done:
    if (mdx) fclose(mdx);
    if (raw) fclose(raw);
    if (descriptor) free(descriptor);
    if (mdxBuf) free(mdxBuf);
    if (rawBuf) free(rawBuf);
    return result;
}

#endif /* !RCD_RELEASE_BUILD: standalone MDX tests */

 /* MDX 4Dh: 2336-byte main channel + 96-byte PW subchannel.
  * Validate payload position using ISO9660 PVD on mount. */
static int RcdMdxResolve2432Layout(FILE *fp,RCD_MDX_MULTI_DISC *disc)
{
    RCD_MDX_MULTI_TRACK *t;
    RCD_MDX_U32 base;
    RCD_MDX_U8 probe[16];
    int direct,xa;
    if (!disc || !disc->TrackCount) return 0;
    t=&disc->Tracks[0];
    if (t->Image.RawSectorBytes!=2432U) return 1;
    if (t->Audio || t->DiscLba!=0U || t->Image.TableOffset ||
        t->Image.SectorCount<=16U ||
        t->Image.BaseOffset>disc->FooterOffset ||
        16U*2432U+sizeof(probe)>disc->FooterOffset-t->Image.BaseOffset)
        return 0;
    base=t->Image.BaseOffset+16U*2432U;
    if (!RcdMdxCliReadAt(fp,base,probe,sizeof(probe))) return 0;
    direct=(probe[0]==1U && memcmp(probe+1U,"CD001",5U)==0);
    xa=(probe[8]==1U && memcmp(probe+9U,"CD001",5U)==0);
    if (direct==xa) return 0;
    t->Image.PayloadOffset=xa?8U:0U;
    return 1;
}

/* NT transport is implemented later with the other NT CLI commands.
 * Both platforms use the same descriptor, table and mount builders. */
static int RcdNtExchangeRaw(HANDLE control,DWORD code,void *request,
                            DWORD requestBytes,RCD04_REPLY *reply,const char *image);
static int RcdMountMdxImage(HANDLE h, int haveLetter,
                            DWORD requestedLetter, const char *path,int nt,DWORD ntTarget)
{
    FILE *fp;
    long len;
    RCD_MDX_U8 *descriptor;
    RCD_MDX_MULTI_DISC *multiDisc;
    RCD_MDX_U32 descBytes, tableBytes, packetBytes, dpmBytes;
    RCD_MDX_DPM_VIEW dpm;
    int dpmStatus;
    RCD_MDX_IMAGE img;
    RCD_MDX_MOUNT *req;
    RCD_MDX_GROUP *index;
    RCD_MDX_U8 *compressed;
    DWORD target, letter, got;
    int rc, result, decoded;
    char drive[3];

    letter = RCD_LETTER_AUTO;
    target=0;
    if (!nt && !ResolveExistingDrive(h,haveLetter,requestedLetter,&target,&letter))
        return 2;
    fp = fopen(path,"rb");
    if(!fp){RcdPrintImageOpenFailure(path);return 2;}
    if(fseek(fp,0,SEEK_END)!=0 || (len=ftell(fp))<0){
        fclose(fp);
        printf("Cannot determine image file size (or file larger than 2 GiB): %s\n",path);
        return 2;
    }
    /* 99 tracks require more than the old 4096-byte local array.
     * Use heap storage, never a 32-KiB Win9x stack frame. */
    descriptor=(RCD_MDX_U8 *)malloc(32768U);
    if (!descriptor) {
        fclose(fp);
        return 2;
    }
    descBytes=0;
    decoded=RcdMdxDecodeDescriptor(RcdMdxCliReadAt,fp,(RCD_MDX_U32)len,
                                    descriptor,32768U,&descBytes);
    rc=decoded;
    if (rc==RCD_MDX_OK)
        rc = RcdMdxParsePlainDescriptor(descriptor,descBytes,
                                        (RCD_MDX_U32)len,&img);
    dpmStatus=0;
    if (decoded==RCD_MDX_OK && rc==RCD_MDX_OK)
        dpmStatus=RcdMdxDpmExtract(descriptor,descBytes,
                                   img.SectorCount,&dpm);
    if (dpmStatus<0) {
        puts("MDX: invalid DPM block; mount rejected.");
        free(descriptor);
        fclose(fp);
        return 2;
    }
    if (rc!=RCD_MDX_OK) {
        RCD_MDX_U8 front[64];
        RCD_MDX_U32 footer;
        int multiCode,mapCode;
        int frontValid,pureAudio=0;
        RCD_MDX_AUDIO_MAP audioMap;
        RCD_MDX_U32 errorOffset,errorCount;
        multiDisc=(RCD_MDX_MULTI_DISC *)malloc(sizeof(*multiDisc));
        footer=0;
        multiCode=RCD_MDX_BAD_FORMAT;
        frontValid=RcdMdxCliReadAt(fp,0,front,sizeof(front));
        if (decoded==RCD_MDX_OK && multiDisc && frontValid) {
            footer=(RCD_MDX_U32)front[48] |
                   ((RCD_MDX_U32)front[49]<<8) |
                   ((RCD_MDX_U32)front[50]<<16) |
                   ((RCD_MDX_U32)front[51]<<24);
            multiCode=RcdMdxMultiParse(descriptor,descBytes,
                                       (RCD_MDX_U32)len,footer,multiDisc);
            if(multiCode!=RCD_MDX_OK &&
               RcdMdxMultiParseAudio(descriptor,descBytes,
                                    (RCD_MDX_U32)len,footer,multiDisc)==RCD_MDX_OK){
                multiCode=RcdMdxCliAudioProbe(fp,multiDisc,&audioMap);
                if(multiCode==RCD_MDX_OK)pureAudio=1;
                else printf("Pure audio MDX alignment rejected (code %d).\n",multiCode);
            }
        }
        /* The generalized track parser also accepts ONE track. The old
         * >1 filter discarded valid MDX descriptors that the legacy
         * single-track parser did not recognize, including DPM MDX. */
        if (multiCode==RCD_MDX_OK && multiDisc->TrackCount>=1) {
            if(pureAudio){
                fclose(fp);
                result=RcdMountMdxMultiImage(h,target,letter,path,multiDisc,
                                      NULL,0,0,0,NULL,nt,&audioMap,ntTarget);
                free(descriptor);free(multiDisc);
                if(!result){
                    gRcdMountedHasAudio=1;
                    if(!RcdStartAudioWorker())
                        puts("Warning: CDDA worker did not start (PLAY unavailable).");
                }
                return result;
            }
            if (!RcdMdxResolve2432Layout(fp,multiDisc)) {
                puts("MDX: 2432-byte sector payload unsupported "
                     "(ISO9660 PVD not found at +0 or +8).");
                fclose(fp); free(descriptor); free(multiDisc);
                return 2;
            }
            mapCode=RcdMdxMultiMetadata(descriptor,descBytes,multiDisc,
                                      &errorOffset,&errorCount,&dpm,&dpmStatus);
            if (mapCode!=RCD_MDX_OK) {
                printf("MDX error-sector table invalid (code %d).\n",mapCode);
                fclose(fp);
                free(descriptor);
                free(multiDisc);
                return 2;
            }
            if (dpmStatus<0) {
                puts("MDX: invalid DPM block; mount rejected.");
                fclose(fp); free(descriptor); free(multiDisc);
                return 2;
            }
            fclose(fp);
            result=RcdMountMdxMultiImage(h,target,letter,path,multiDisc,
                                 descriptor,descBytes,errorOffset,errorCount,
                                 dpmStatus ? &dpm : NULL,nt,NULL,ntTarget);
            free(descriptor);
            if (!result) {
                RCD_MDX_U32 t;
                for (t = 0; t < multiDisc->TrackCount; ++t) {
                    if (multiDisc->Tracks[t].Audio) {
                        gRcdMountedHasAudio = 1;
                        break;
                    }
                }
            }
            if (!result && (!nt || gRcdMountedHasAudio) && !RcdStartAudioWorker())
                puts("Warning: CDDA worker did not start (PLAY unavailable).");
            free(multiDisc);
            return result;
        }
        puts("Invalid or unsupported MDX image.");
        free(descriptor);
        fclose(fp);
        if (multiDisc) free(multiDisc);
        return 2;
    }
    if (img.TableOffset && img.GroupCount>RCD_MDX_MOUNT_MAX_GROUPS) {
        puts("MDX group table exceeds supported limits.");
        free(descriptor);
        fclose(fp);
        return 2;
    }
    tableBytes = img.TableOffset ? img.GroupCount*2U : 0;
    dpmBytes=dpmStatus ? RcdMdxDpmBytes(&dpm) : 0;
    packetBytes = RCD_MDX_MOUNT_HEAD_BYTES + tableBytes + dpmBytes;
    req = (RCD_MDX_MOUNT *)malloc(packetBytes+1);
    index = NULL;
    compressed = NULL;
    if (!req) {
        free(descriptor);
        fclose(fp);
        return 2;
    }
    ZeroMemory(req,packetBytes+1);
    req->Signature = RCD_MDX_MOUNT_SIGNATURE;
    req->Version = dpmBytes ? RCD_MDX_MOUNT_DPM_VERSION :
                               RCD_MDX_MOUNT_VERSION;
    req->TotalBytes = packetBytes;
    req->Target = target;
    req->ImageBytes = img.ImageBytes;
    req->BaseOffset = img.BaseOffset;
    req->SectorCount = img.SectorCount;
    req->GroupSectors = img.GroupSectors;
    req->GroupCount = img.GroupCount;
    req->TableOffset = img.TableOffset;
    req->RawSectorBytes = img.RawSectorBytes;
    req->PayloadOffset = img.PayloadOffset;
    strncpy(req->AnsiPath,path,RCD_MDX_MOUNT_PATH-1);
    if (!MultiByteToWideChar(CP_ACP,0,path,-1,
            (LPWSTR)req->WidePath,RCD_MDX_MOUNT_PATH)) {
        PrintWinError("MDX path conversion");
        free(req);
        free(descriptor);
        fclose(fp);
        return 2;
    }
    rc = RCD_MDX_OK;
    if (dpmBytes)
        RcdMdxDpmWrite(((RCD_MDX_U8 *)req)+
                       RCD_MDX_MOUNT_HEAD_BYTES+tableBytes,&dpm);
    free(descriptor);
    if (tableBytes) {
        index = (RCD_MDX_GROUP *)malloc(img.GroupCount*sizeof(*index));
        compressed = (RCD_MDX_U8 *)malloc(65536U);
        if (!index || !compressed)
            rc = RCD_MDX_BOUNDS;
        if (rc==RCD_MDX_OK)
            rc = RcdMdxDecodeGroupTable(RcdMdxCliReadAt,fp,&img,
                                         req->Table,tableBytes,
                                         compressed,65536U);
        if (rc==RCD_MDX_OK)
            rc = RcdMdxBuildIndex(&img,req->Table,tableBytes,
                                   index,img.GroupCount);
    }
    fclose(fp);
    free(index);
    free(compressed);
    if (rc!=RCD_MDX_OK) {
        printf("MDX compression group table invalid (code %d).\n",rc);
        free(req);
        return 2;
    }
    if(nt){
        RCD04_REPLY reply;
        result=RcdNtExchangeRaw(h,RCD06_MDX_IOCTL,req,packetBytes,&reply,path);
        free(req);return result;
    }
    got = 0;
    result = DeviceIoControl(h,IOCTL_RCD_MOUNT_MDX,req,packetBytes,
                             NULL,0,&got,NULL) ? 0 : 3;
    if (result)
        PrintWinError("mount MDX image (Win95/98/ME driver)");
    else {
        RcdNotifyExplorerAfterMount98(letter);
        if (letter<26) {
            FormatDrive(letter,drive);
            printf("MDX mounted in %s %s\n",drive,path);
        } else
            printf("MDX mounted in target %lu: %s\n",target,path);
    }
    free(req);
    return result;
}

#define RCD_IMAGE_FORMAT_UNKNOWN 0
#define RCD_IMAGE_FORMAT_ISO     1
#define RCD_IMAGE_FORMAT_CUE     2
#define RCD_IMAGE_FORMAT_BIN     3
#define RCD_IMAGE_FORMAT_IMG     4
#define RCD_IMAGE_FORMAT_NRG     5
#define RCD_IMAGE_FORMAT_MDF     6
#define RCD_IMAGE_FORMAT_MDS     7
#define RCD_IMAGE_FORMAT_MDX     8
#define RCD_IMAGE_FORMAT_CCD     9

static int RcdDetectImageFormat(const char *path)
{
    const char *ext;

    if (path == NULL)
        return RCD_IMAGE_FORMAT_UNKNOWN;

    ext = strrchr(path, '.');
    if (ext == NULL || ext[1] == 0)
        return RCD_IMAGE_FORMAT_UNKNOWN;

    if (_stricmp(ext, ".iso") == 0)
        return RCD_IMAGE_FORMAT_ISO;
    if (_stricmp(ext, ".cue") == 0)
        return RCD_IMAGE_FORMAT_CUE;
    if (_stricmp(ext, ".bin") == 0)
        return RCD_IMAGE_FORMAT_BIN;
    if (_stricmp(ext, ".img") == 0)
        return RCD_IMAGE_FORMAT_IMG;
    if (_stricmp(ext, ".nrg") == 0)
        return RCD_IMAGE_FORMAT_NRG;
    if (_stricmp(ext, ".mdf") == 0)
        return RCD_IMAGE_FORMAT_MDF;
    if (_stricmp(ext, ".mds") == 0)
        return RCD_IMAGE_FORMAT_MDS;
    if (_stricmp(ext, ".mdx") == 0)
        return RCD_IMAGE_FORMAT_MDX;
    if (_stricmp(ext, ".ccd") == 0)
        return RCD_IMAGE_FORMAT_CCD;

    return RCD_IMAGE_FORMAT_UNKNOWN;
}

/* Keep path, descriptor and format errors identical across backends. */
static int RcdPrepareMountImage(const char *path,char *full,DWORD capacity,
                                int *format)
{
    char mdsPath[RCD_MAX_PATH];
    if(!RcdResolveImagePath(path,full,capacity))return 0;
    *format=RcdDetectImageFormat(full);
    if(*format==RCD_IMAGE_FORMAT_MDF){
        if(!RcdMdfFindDescriptor(full,mdsPath)){
            printf("MDF requires a matching .MDS descriptor beside the image: %s\n",full);
            return 0;
        }
        if(strlen(mdsPath)>=capacity){
            puts("Invalid or too long image path.");return 0;
        }
        strcpy(full,mdsPath);
        *format=RCD_IMAGE_FORMAT_MDS;
    }
    if(*format==RCD_IMAGE_FORMAT_BIN){
        printf("BIN image needs its CUE descriptor. Mount the .CUE file instead: %s\n",full);
        return 0;
    }
    if(*format==RCD_IMAGE_FORMAT_IMG){
        printf("IMG image needs its CCD descriptor. Mount the .CCD file instead: %s\n",full);
        return 0;
    }
    if(*format!=RCD_IMAGE_FORMAT_ISO && *format!=RCD_IMAGE_FORMAT_CUE &&
       *format!=RCD_IMAGE_FORMAT_CCD && *format!=RCD_IMAGE_FORMAT_MDS &&
       *format!=RCD_IMAGE_FORMAT_MDX && *format!=RCD_IMAGE_FORMAT_NRG){
        printf("Unsupported or unknown image format: %s\n",full);
        return 0;
    }
    return 1;
}

static int CmdMount(HANDLE h,
                    int haveLetter,
                    DWORD requestedLetter,
                    const char *path)
{
    char full[MAX_PATH];
    char drive[3];
    RCD_MOUNT_REQUEST req;
    DWORD target;
    DWORD letter;
    DWORD got;
    DWORD n;
    BOOL ok;
    DWORD mountError;
    int imageFormat;

    gRcdMountedHasAudio = 0;

    if(!RcdPrepareMountImage(path,full,sizeof(full),&imageFormat))return 2;
    if (imageFormat == RCD_IMAGE_FORMAT_CUE)
        return RcdMountCueImage(h, haveLetter, requestedLetter, full);
    if (imageFormat == RCD_IMAGE_FORMAT_CCD)
        return RcdMountCcdImage(h, haveLetter, requestedLetter, full);
    if (imageFormat == RCD_IMAGE_FORMAT_MDS)
        return RcdMountMdsImage(h,haveLetter,requestedLetter,full);
    if (imageFormat == RCD_IMAGE_FORMAT_MDX)
        return RcdMountMdxImage(h,haveLetter,requestedLetter,full,0,0);
    if (imageFormat == RCD_IMAGE_FORMAT_NRG)
        return RcdMountNrgImage(h,haveLetter,requestedLetter,full);

    letter = RCD_LETTER_AUTO;
    if (!ResolveExistingDrive(h,
                              haveLetter,
                              requestedLetter,
                              &target,
                              &letter)) {
        return 2;
    }

    ZeroMemory(&req, sizeof(req));
    req.Target = target;
    n = MultiByteToWideChar(CP_ACP, 0, full, -1,
                            req.Path, RCD_MAX_PATH);
    if (n == 0) {
        PrintWinError("MultiByteToWideChar");
        return 2;
    }

    strncpy(req.AnsiPath, full, RCD_MAX_PATH - 1);
    req.AnsiPath[RCD_MAX_PATH - 1] = 0;

    /*
     * Stable ISO path from 0.65.  On Win95 the bus opens the image through
     * the locked RCDPRT/IFSMgr bridge and keeps only a ring-0 file handle.
     * No ISO data is uploaded into RAM.
     */
    got = 0;
    ok = DeviceIoControl(h,
                         IOCTL_RCD_MOUNT_ISO,
                         &req,
                         sizeof(req),
                         NULL,
                         0,
                         &got,
                         NULL);
    mountError = ok ? ERROR_SUCCESS : GetLastError();

    if (!ok) {
        RcdPrintIsoMountError(mountError, full);
        return 3;
    }

    RcdNotifyExplorerAfterMount98(letter);

    if (letter < 26) {
        FormatDrive(letter, drive);
        printf("Image mounted in %s %s\n", drive, full);
    } else {
        printf("Image mounted in target %lu: %s\n", target, full);
    }
    return 0;
}

static int CmdUnmount(HANDLE h, int haveLetter, DWORD requestedLetter)
{
    char drive[3];
    RCD_DRIVE_REQUEST req;
    DWORD target;
    DWORD letter;
    DWORD got;

    letter = RCD_LETTER_AUTO;
    if (haveLetter) {
        if (!ResolveExistingDrive(h,
                                  1,
                                  requestedLetter,
                                  &target,
                                  &letter)) {
            return 2;
        }
    } else {
        RCD_UNIT_TABLE table;

        if (!QueryUnitTable(h, &table)) {
            PrintWinError("query RetroCD drives");
            return 3;
        }
        if (!FirstMountedTarget(&table, &target, &letter)) {
            RcdPrintNoMountedImage();
            return 2;
        }
    }

    ZeroMemory(&req, sizeof(req));
    req.Target = target;
    req.Letter = letter;
    got = 0;

    if (!DeviceIoControl(h,
                         IOCTL_RCD_UNMOUNT,
                         &req,
                         sizeof(req),
                         NULL,
                         0,
                         &got,
                         NULL)) {
        PrintWinError("unmount image");
        return 3;
    }

    if (letter < 26) {
        FormatDrive(letter, drive);
        printf("Image unmounted from %s.\n", drive);
    } else {
        printf("Image unmounted from target %lu.\n", target);
    }
    return 0;
}

static int CmdStatus(HANDLE h)
{
    RCD_UNIT_TABLE table;
    RCD_UNIT_INFO *u;
    char path[MAX_PATH * 2];
    char drive[3];
    DWORD letter;
    int i;

    if (!QueryUnitTable(h, &table)) {
        PrintWinError("status");
        return 3;
    }

    printf("RetroCD " RCD_VERSION_STRING " - drives: %lu\n", table.ActiveUnits);

    for (i = 0; i < RCD_MAX_UNITS; i++) {
        u = &table.Units[i];
        if (!u->Active)
            continue;

        letter = RcdUnitDisplayLetter(u);
        if (letter < 26)
            FormatDrive(letter, drive);
        else
            strcpy(drive, "?:");

        u->Path[RCD_MAX_PATH-1] = 0;
        if (!u->Present)
            strcpy(path,"<empty>");
        else if (!u->Path[0] ||
                 !WideCharToMultiByte(CP_ACP,0,u->Path,-1,
                                      path,sizeof(path),NULL,NULL))
            strcpy(path,"<mounted>");
        printf("  %s  %s\n", drive, path);
    }


    return 0;
}

/* Per-unit Q diagnostics do not alter CD data or SCSI commands. A zero
 * request count means CDmax has not issued a full format-1 42h query yet. */
#if !RCD_RELEASE_BUILD /* Diagnostic command handlers. */
static void RcdPrintQStatus(const RCD_Q_STATUS *value,const char *drive,DWORD i)
{
    RCD_Q_STATUS q=*value;
    const char *source;
    source = q.LastSource == RCD_Q_SOURCE_SUB ? "SUB" :
             (q.LastSource == RCD_Q_SOURCE_CCD ? "synthetic" : "none");
    printf("\nQ-channel diagnostics for %s (target %lu)\n", drive, i);
    printf("  CCD mounted      : %s\n", q.CcdMounted ? "yes" : "no");
    printf("  SUB present      : %s\n", q.SubPresent ? "yes" : "no");
    printf("  Position requests: %lu\n", q.PositionRequests);
    printf("  SUB read attempts: %lu\n", q.SubReadAttempts);
    printf("  SUB read failures: %lu\n", q.SubReadFailures);
    printf("  Valid Q frames   : %lu\n", q.ValidQ);
    printf("  CRC errors       : %lu\n", q.CrcErrors);
    printf("  Position errors  : %lu\n", q.PositionErrors);
    printf("  Other Q errors   : %lu\n", q.OtherQErrors);
    printf("  Synthetic fallbacks    : %lu\n", q.CcdFallbacks);
    if (q.PositionRequests != 0)
        printf("  Last LBA/track/index: %lu / %lu / %lu  source=%s\n",
               q.LastLba, q.LastTrack, q.LastIndex, source);
    else
        puts("  No full READ SUB-CHANNEL position requests observed yet.");
}

static int CmdQStatus(HANDLE h)
{
    RCD_UNIT_TABLE table;
    RCD_Q_STATUS q;
    DWORD i, got, letter;
    char drive[3];
    if (!QueryUnitTable(h, &table)) {
        PrintWinError("qstatus: unit table");
        return 3;
    }
    if (table.ActiveUnits == 0) {
        puts("Q-channel diagnostics: no RetroCD drives.");
        return 0;
    }
    for (i = 0; i < RCD_MAX_UNITS; ++i) {
        if (!table.Units[i].Active) continue;
        ZeroMemory(&q, sizeof(q));
        q.Version = RCD_Q_STATUS_VERSION;
        q.Target = i;
        got = 0;
        if (!DeviceIoControl(h, IOCTL_RCD_Q_STATUS, &q, sizeof(q),
                             &q, sizeof(q), &got, NULL) ||
            got != sizeof(q) || q.Version != RCD_Q_STATUS_VERSION ||
            q.Target != i) {
            PrintWinError("qstatus (requires diagnostic RcdBus.sys)");
            return 3;
        }
        letter = RcdUnitDisplayLetter(&table.Units[i]);
        if (letter < 26) FormatDrive(letter, drive);
        else strcpy(drive, "?:");
        RcdPrintQStatus(&q,drive,i);
    }
    return 0;
}

static int CmdQClear(HANDLE h)
{
    RCD_UNIT_TABLE table;
    RCD_Q_STATUS q;
    DWORD i, got;
    if (!QueryUnitTable(h, &table)) {
        PrintWinError("qclear: unit table");
        return 3;
    }
    for (i = 0; i < RCD_MAX_UNITS; ++i) {
        if (!table.Units[i].Active) continue;
        ZeroMemory(&q, sizeof(q));
        q.Target = i;
        got = 0;
        if (!DeviceIoControl(h, IOCTL_RCD_Q_CLEAR, &q, sizeof(q),
                             NULL, 0, &got, NULL)) {
            PrintWinError("qclear (requires diagnostic RcdBus.sys)");
            return 3;
        }
    }
    puts("Q-channel diagnostics cleared.");
    return 0;
}

/* DEV17: opt-in CCD profiling. Unlike SCICLEAR, this does not change
 * cooked EDC/ECC selection, read mode or SCSI completion. */
static int CmdCcdPerf(HANDLE h, DWORD code, int argc, char **argv)
{
    RCD_UNIT_TABLE table;
    RCD_CCD_PROFILE p;
    DWORD target, letter, requestedLetter, got;
    char drive[3];
    double utilization;

    if (!QueryUnitTable(h, &table)) {
        PrintWinError("CCD performance: unit table");
        return 3;
    }
    if (argc == 3) {
        if (!ParseDrive(argv[2], &requestedLetter)) {
            puts("Invalid drive. Use E:..Z:.");
            return 1;
        }
        if (!ResolveExistingDrive(h, 1, requestedLetter,
                                  &target, &letter))
            return 2;
    } else {
        if (!FirstMountedTarget(&table, &target, &letter)) {
            puts("No mounted RetroCD image was found.");
            return 2;
        }
    }
    ZeroMemory(&p, sizeof(p));
    p.Version = RCD_CCD_PROFILE_VERSION;
    p.Target = target;
    got = 0;
    if (!DeviceIoControl(h, code, &p, sizeof(p),
                         code == IOCTL_RCD_CCD_PERF_STATUS ? &p : NULL,
                         code == IOCTL_RCD_CCD_PERF_STATUS ?
                             sizeof(p) : 0, &got, NULL) ||
        (code == IOCTL_RCD_CCD_PERF_STATUS &&
         (got != sizeof(p) ||
          p.Version != RCD_CCD_PROFILE_VERSION ||
          p.Target != target))) {
        PrintWinError("CCD performance (requires matching dev17 driver and mounted CCD)");
        return 3;
    }
    if (letter < 26) FormatDrive(letter, drive);
    else strcpy(drive, "?:");
    if (code == IOCTL_RCD_CCD_PERF_CLEAR) {
        printf("CCD profiler cleared and armed on %s (target %lu).\n",
               drive, target);
        puts("Run the installer. SCICLEAR is NOT needed.");
        return 0;
    }
    if (code == IOCTL_RCD_CCD_PERF_STOP) {
        puts("CCD profiler stopped; counters retained. Run PERFSTATUS.");
        return 0;
    }
    utilization = p.WindowBlocks != 0 ?
                  100.0 * (double)p.WindowUsed /
                  (double)p.WindowBlocks : 0.0;
    printf("CCD cache profile %s (target %lu): %s\n",
           drive, target, p.Enabled ? "armed" : "stopped");
    printf("  CCD mounted          : %s\n",
           p.CcdMounted ? "yes" : "no");
    printf("  Cache hits           : %lu (sync %lu; worker %lu)\n",
           p.Hits, p.SyncHits,
           p.Hits >= p.SyncHits ? p.Hits - p.SyncHits : 0UL);
    printf("  Worker misses        : %lu\n", p.Misses);
    printf("  Filled windows       : %lu\n", p.Fills);
    printf("  Prefetched sectors   : %lu\n", p.WindowBlocks);
    printf("  Distinct sectors used: %lu (%.1f%%)\n",
           p.WindowUsed, utilization);
    printf("  Evictions            : %lu\n", p.Evictions);
    printf("  Unused on eviction   : %lu sectors\n", p.EvictedUnused);
    printf("  Unused still cached  : %lu sectors\n", p.ResidentUnused);
    printf("  Fallbacks            : %lu\n", p.Fallbacks);
    printf("  Backing file reads   : %lu calls, %lu bytes requested\n",
           p.FileReadCalls, p.FileReadBytes);
    puts("  Win98 CCD counts aligned IFSMgr reads (4..32 KiB).");
    puts("  Win95 counts raw window chunks.");
    return 0;
}

/* DEV18 diagnostic baseline: Win98/Pentium elapsed TSC cycles only.
 * Do not interpret these counters as actual CPU utilization: IRQs and
 * scheduler stalls may contribute to a measured interval. */
static int CmdCpuPerf(HANDLE h, DWORD code, int argc, char **argv)
{
    RCD_UNIT_TABLE table;
    RCD_CPU_PROFILE p;
    DWORD target, letter, requestedLetter, got;
    char drive[3];
    double total, file, nonFile, maximum, edc, copy, track, other;
    const char *formatName;

    if (!QueryUnitTable(h, &table)) {
        PrintWinError("CPU performance: unit table");
        return 3;
    }
    if (argc == 3) {
        if (!ParseDrive(argv[2], &requestedLetter)) {
            puts("Invalid drive. Use E:..Z:.");
            return 1;
        }
        if (!ResolveExistingDrive(h, 1, requestedLetter, &target, &letter))
            return 2;
    } else if (!FirstMountedTarget(&table, &target, &letter)) {
        puts("No mounted RetroCD image was found.");
        return 2;
    }
    ZeroMemory(&p, sizeof(p));
    p.Version = RCD_CPU_PROFILE_VERSION;
    p.Target = target;
    got = 0;
    if (!DeviceIoControl(h, code, &p, sizeof(p),
                         code == IOCTL_RCD_CPU_STATUS ? &p : NULL,
                         code == IOCTL_RCD_CPU_STATUS ? sizeof(p) : 0,
                         &got, NULL) ||
        (code == IOCTL_RCD_CPU_STATUS &&
         (got != sizeof(p) || p.Version != RCD_CPU_PROFILE_VERSION ||
          p.Target != target))) {
        PrintWinError("CPU profile (requires dev27 bus and Pentium TSC)");
        return 3;
    }
    if (letter < 26) FormatDrive(letter, drive);
    else strcpy(drive, "?:");
    if (code == IOCTL_RCD_CPU_CLEAR) {
        printf("CPU profiling armed on %s (target %lu).\n", drive, target);
        puts("Pentium RDTSC only; run test without SCICLEAR.");
        return 0;
    }
    if (code == IOCTL_RCD_CPU_STOP) {
        puts("CPU profiling stopped; counters retained. Run CPUSTATUS.");
        return 0;
    }
    total = (double)p.TotalCyclesHi * 4294967296.0 + p.TotalCyclesLo;
    file = (double)p.FileCyclesHi * 4294967296.0 + p.FileCyclesLo;
    maximum = (double)p.MaxWorkCyclesHi * 4294967296.0 + p.MaxWorkCyclesLo;
    edc = (double)p.EdcCyclesHi * 4294967296.0 + p.EdcCyclesLo;
    copy = (double)p.CopyCyclesHi * 4294967296.0 + p.CopyCyclesLo;
    track = (double)p.TrackCyclesHi * 4294967296.0 + p.TrackCyclesLo;
    nonFile = total > file ? total - file : 0;
    other = nonFile > edc + copy + track ?
            nonFile - edc - copy - track : 0;
    formatName = p.ImageType == RCD_IMAGE_TYPE_CUE_BIN ? "CUE/BIN" :
                 p.ImageType == RCD_IMAGE_TYPE_NRG ? "NRG" :
                 p.ImageType == RCD_IMAGE_TYPE_CCD ? "CCD" : "unknown";
    printf("%s %s CPU elapsed profile %s (target %lu): %s\n",
           IsWindows95Runtime() ? "Win95" : "Win98",
           formatName, drive, target, p.Enabled ? "armed" : "stopped");
    printf("  Pentium TSC supported : %s\n", p.TscSupported ? "yes" : "no");
    printf("  Deferred work items   : %lu\n", p.WorkItems);
    printf("  Requested sectors     : %lu\n", p.RequestedSectors);
    printf("  Decoded mapped frames : %lu\n", p.DecodedFrames);
    printf("  IFSMgr I/O calls      : %lu\n", p.FileCalls);
    printf("  EDC check calls       : %lu\n", p.EdcCalls);
    printf("  Copy calls / bytes    : %lu / %lu\n", p.CopyCalls, p.CopyBytes);
    printf("  Track lookups         : %lu\n", p.TrackLookups);
    printf("  Sector window hit/miss/fill : %lu / %lu / %lu\n",
           p.WindowHits, p.WindowMisses, p.WindowFills);
    if (!IsWindows95Runtime()) {
        printf("  Aligned batch hit/fill/bytes: %lu / %lu / %lu\n",
               p.BatchHits, p.BatchFills, p.BatchReadBytes);
        printf("  Legacy 4-KiB fallbacks: %lu\n", p.FallbackReads);
    } else {
        printf("  Short-window fallbacks: %lu\n", p.FallbackReads);
    }
    printf("  Total work elapsed    : %.0f TSC ticks\n", total);
    printf("  IFSMgr callback time  : %.0f TSC ticks\n", file);
    printf("  EDC validation time   : %.0f TSC ticks\n", edc);
    printf("  Buffer copy time      : %.0f TSC ticks\n", copy);
    printf("  Track map lookup time : %.0f TSC ticks\n", track);
    printf("  Other elapsed         : %.0f TSC ticks\n", other);
    printf("  Non-IFSMgr / frame    : %.1f TSC ticks\n",
           p.DecodedFrames ? nonFile / p.DecodedFrames : 0.0);
    printf("  Maximum work item     : %.0f TSC ticks\n", maximum);
    puts("  NOTE: TSC is elapsed (not CPU-busy) time; spans include stalls/IRQs.");
    puts("  Copy counts cover the cooked worker, not SRB completion.");
    if (IsWindows95Runtime()) {
        puts("  Win95: synchronous IOS cache-hit copies are not TSC-timed.");
        puts("  Track timing covers window-map preparation only.");
        puts("  Work items and EDC calls include worker read-ahead frames.");
    } else {
        puts("  4-KiB fallback activity is not fully included in IFSMgr/copy sums.");
    }
    puts("  Run CPU profiling separately from PERFCLEAR and elapsed-time tests.");
    return 0;
}

/* Win98-only, bounded SCSI probe: no disk accesses or transport changes. */
static int CmdSciClear(HANDLE h, DWORD code)
{
    DWORD got = 0;
    if (!DeviceIoControl(h, code, NULL, 0, NULL, 0, &got, NULL)) {
        PrintWinError("SCSI probe control (requires 0.79-dev5 Win98 bus)");
        return 3;
    }
    if (code == IOCTL_RCD_SCSI_ARM)
        puts("SCSI probe cleared and armed. Now launch the game.");
    else
        puts("SCSI probe stopped; counters retained.");
    return 0;
}

static int CmdSciStatus(HANDLE h)
{
    RCD_SCSI_PROBE probe;
    RCD_SCSI_PROBE_ENTRY *e;
    DWORD got = 0;
    DWORD count, first, i, j, index, sequence;
    ZeroMemory(&probe, sizeof(probe));
    if (!DeviceIoControl(h, IOCTL_RCD_SCSI_PROBE, NULL, 0,
                         &probe, sizeof(probe), &got, NULL) ||
        got != sizeof(probe) || probe.Version != RCD_SCSI_PROBE_VERSION) {
        PrintWinError("scistatus (requires 0.79-dev5 Win98 bus)");
        return 3;
    }
    printf("RetroCD Win98 SCSI probe: %s\n",
           probe.Enabled ? "armed" : "stopped");
    printf("  SCSI commands      : %lu\n", probe.TotalCommands);
    printf("  READ(10) 28h       : %lu\n", probe.Read10);
    printf("  READ(12) A8h       : %lu\n", probe.Read12);
    printf("  READ CD BEh        : %lu\n", probe.ReadCd);
    printf("  READ CD MSF B9h    : %lu\n", probe.ReadCdMsf);
    printf("  READ SUB-CH 42h    : %lu\n", probe.ReadSubChannel);
    printf("  Other commands     : %lu\n", probe.OtherCommands);
    printf("  READ10 at 2352     : %lu\n", probe.Read10Raw2352);
    printf("  READ10 at 2048     : %lu\n", probe.Read10Cooked2048);
    if (probe.Read10OtherMode)
        printf("  READ10 other mode  : %lu\n", probe.Read10OtherMode);
    puts("  Opcode histogram (includes failed requests):");
    for (i = 0; i < 256UL; ++i) {
        if (probe.OpcodeCounts[i])
            printf("    %02lX : %lu\n", i, probe.OpcodeCounts[i]);
    }
    count = probe.SpecialCommands;
    if (count > RCD_SCSI_PROBE_SPECIAL_SLOTS)
        count = RCD_SCSI_PROBE_SPECIAL_SLOTS;
    first = probe.SpecialCommands - count;
    printf("  TOC/MODE SENSE CDBs: %lu; newest %lu retained\n",
           probe.SpecialCommands, count);
    for (i = 0; i < count; ++i) {
        RCD_SCSI_PROBE_SPECIAL_ENTRY *special;
        sequence = first + i + 1UL;
        index = (sequence - 1UL) % RCD_SCSI_PROBE_SPECIAL_SLOTS;
        special = &probe.Special[index];
        if (special->Sequence != sequence) continue;
        printf("    #%lu target=%lu CDB:", sequence, special->Target);
        for (j = 0; j < special->CdbLength &&
                    j < RCD_SCSI_PROBE_CDB_BYTES; ++j)
            printf(" %02X", (unsigned)special->Cdb[j]);
        putchar('\n');
    }
    printf("  Synchronous errors : %lu\n", probe.SyncFailures);
    printf("  Deferred read errors: %lu\n", probe.AsyncFailures);
    printf("  Bad EDC detections : %lu (includes speculative prefetch)\n",
           probe.BadEdcDetections);
    if (probe.BadEdcDetections)
        printf("  Last bad EDC LBA   : %lu\n", probe.LastBadEdcLba);
    puts("  0.80-dev3 media-read diagnostics:");
    printf("    Raw integrity checks   : %lu (bad EDC=%lu, ECC=%lu, unchecked=%lu)\n",
           probe.CheckedRaw,probe.BadEdcRaw,probe.BadEccRaw,
           probe.UncheckedRaw);
    printf("    Cooked integrity checks: %lu (bad EDC=%lu, ECC=%lu, unchecked=%lu)\n",
           probe.CheckedCooked,probe.BadEdcCooked,probe.BadEccCooked,
           probe.UncheckedCooked);
    printf("    MDS error-table hits   : %lu\n",probe.MdsErrorMapHits);
    printf("    Legacy batch reads     : %lu\n",probe.LegacyBatchReads);
    printf("    Medium errors delivered: %lu\n",probe.ReturnedMediumErrors);
    if (probe.ReturnedMediumErrors)
        printf("    Last delivered bad LBA : %lu\n",probe.LastReturnedBadLba);
    count = probe.TotalFailures;
    if (count > RCD_SCSI_PROBE_SLOTS) count = RCD_SCSI_PROBE_SLOTS;
    first = probe.TotalFailures - count;
    printf("  SCSI failures      : %lu; newest %lu retained\n",
           probe.TotalFailures, count);
    for (i = 0; i < count; ++i) {
        sequence = first + i + 1UL;
        index = (sequence - 1UL) % RCD_SCSI_PROBE_SLOTS;
        e = &probe.Failures[index];
        if (e->Sequence != sequence) continue;
        printf("  #%lu target=%lu opcode=%02X LBA=",
               sequence, e->Target, (unsigned)e->Cdb[0]);
        if (e->Lba == 0xFFFFFFFFUL) printf("n/a");
        else printf("%lu", e->Lba);
        printf(" NT=%08lX SRB=%02lX SCSI=%02lX CDB:",
               e->NtStatus, e->SrbStatus, e->ScsiStatus);
        for (j = 0; j < e->CdbLength &&
                    j < RCD_SCSI_PROBE_CDB_BYTES; ++j)
            printf(" %02X", (unsigned)e->Cdb[j]);
        putchar('\n');
        if (e->CdbLength >= 6 && e->Cdb[0] == 0x15) {
            printf("      MODE SELECT data-out (%lu bytes captured):",
                   e->ParameterLength);
            for (j = 0; j < e->ParameterLength &&
                        j < RCD_SCSI_PROBE_PARAM_BYTES; ++j)
                printf(" %02X", (unsigned)e->Parameters[j]);
            putchar('\n');
        }
    }
    return 0;
}

/* DEV25: human-readable snapshot of bounded READ(10)/MODE SELECT
 * sequence, independent from the established SCISTATUS ABI. */
static void RcdPrintReadTraceEntry(const RCD_READ_TRACE_ENTRY *e)
{
    DWORD j;
    printf("  #%lu op=%02X target=%u", e->Sequence,
           (unsigned)e->Opcode, (unsigned)e->Target);
    if (e->Opcode == 0x28)
        printf(" LBA=%lu blocks=%lu", e->Lba, e->Blocks);
    else if (e->RequestedMode != 0xFFFFFFFFUL)
        printf(" requested=%lu", e->RequestedMode);
    else
        printf(" requested=other");
    printf(" mode=%lu->%lu phase=%s", e->ModeBefore, e->ModeAfter,
           e->Phase == 2 ? "deferred" :
           e->Phase == 1 ? "sync" : "issued");
    if (e->Phase != 0) {
        printf(" NT=%08lX SRB=%02X SCSI=%02X",
               e->NtStatus, (unsigned)e->SrbStatus,
               (unsigned)e->ScsiStatus);
        if (e->SrbStatus != 1 || e->ScsiStatus != 0) {
            printf(" sense=%02X/%02X/%02X",
                   (unsigned)e->SenseKey, (unsigned)e->SenseAsc,
                   (unsigned)e->SenseAscq);
            if (e->FailureLba != 0xFFFFFFFFUL)
                printf(" badLBA=%lu", e->FailureLba);
        }
    }
    printf(" CDB:");
    for (j = 0; j < RCD_READ_TRACE_CDB_BYTES; ++j)
        printf(" %02X", (unsigned)e->Cdb[j]);
    putchar('\n');
}

static int CmdSciTrace(HANDLE h)
{
    RCD_READ_TRACE trace;
    DWORD got, count, first, i, seq, index;
    RCD_READ_TRACE_ENTRY *e;
    got = 0;
    ZeroMemory(&trace, sizeof(trace));
    if (!DeviceIoControl(h, IOCTL_RCD_SCSI_READTRACE, NULL, 0,
                         &trace, sizeof(trace), &got, NULL) ||
        got != sizeof(trace) || trace.Version != RCD_READ_TRACE_VERSION) {
        PrintWinError("scitrace (requires DEV25 Win98 bus)");
        return 3;
    }
    printf("RetroCD Win98 DEV25 READ sequence: %s\n",
           trace.Enabled ? "armed" : "stopped");
    printf("  Events=%lu READ10=%lu MODE SELECT=%lu raw2352=%lu cooked2048=%lu other=%lu\n",
           trace.TotalEvents, trace.TotalRead10,
           trace.TotalModeSelect, trace.Raw2352Reads,
           trace.Cooked2048Reads, trace.OtherReads);
    printf("  Completed=%lu lost=%lu failures=%lu\n",
           trace.Completed, trace.LostCompletions, trace.TotalFailures);
    count = trace.TotalEvents;
    if (count > RCD_READ_TRACE_SLOTS) count = RCD_READ_TRACE_SLOTS;
    first = trace.TotalEvents - count;
    printf("  Chronological command window: newest %lu of %lu\n",
           count, trace.TotalEvents);
    for (i = 0; i < count; ++i) {
        seq = first + i + 1UL;
        index = (seq - 1UL) % RCD_READ_TRACE_SLOTS;
        e = &trace.Events[index];
        if (e->Sequence == seq) RcdPrintReadTraceEntry(e);
    }
    count = trace.TotalFailures;
    if (count > RCD_READ_TRACE_FAILURE_SLOTS)
        count = RCD_READ_TRACE_FAILURE_SLOTS;
    first = trace.TotalFailures - count;
    printf("  Separate failed-command window: newest %lu of %lu\n",
           count, trace.TotalFailures);
    for (i = 0; i < count; ++i) {
        seq = first + i + 1UL;
        index = (seq - 1UL) % RCD_READ_TRACE_FAILURE_SLOTS;
        e = &trace.Failures[index];
        if (e->Sequence) RcdPrintReadTraceEntry(e);
    }
    return 0;
}

/* Names for the Win95 read-only SCSI command trace. */
static const char *RcdAudioOpcodeName(unsigned char op)
{
    switch (op) {
    case 0x15: return "MODE SELECT(6)";
    case 0x1A: return "MODE SENSE(6)";
    case 0x1B: return "START STOP UNIT";
    case 0x2B: return "SEEK(10)";
    case 0x42: return "READ SUB-CHANNEL";
    case 0x43: return "READ TOC";
    case 0x44: return "READ HEADER";
    case 0x45: return "PLAY AUDIO(10)";
    case 0x46: return "GET CONFIGURATION";
    case 0x47: return "PLAY AUDIO MSF";
    case 0x48: return "PLAY TRACK/INDEX";
    case 0x4A: return "GET EVENT STATUS";
    case 0x4B: return "PAUSE/RESUME";
    case 0x4E: return "STOP PLAY/SCAN";
    case 0x5A: return "MODE SENSE(10)";
    case 0xA5: return "PLAY AUDIO(12)";
    case 0xB9: return "READ CD MSF";
    case 0xBE: return "READ CD";
    default:   return "UNKNOWN";
    }
}


/* Win95 CDDA test: read-only bounded audio CDB diagnostic commands. */
static int CmdAudioLog(HANDLE h)
{
    RCD_AUDIO_CDB_LOG logData;
    DWORD got;
    DWORD count;
    DWORD first;
    DWORD i;
    DWORD slot;
    DWORD j;
    RCD_AUDIO_CDB_ENTRY *entry;

    ZeroMemory(&logData, sizeof(logData));
    got = 0;
    if (!DeviceIoControl(h, IOCTL_RCD_AUDIO_LOG,
                         NULL, 0, &logData, sizeof(logData), &got, NULL)) {
        PrintWinError("audiolog (requires diagnostic driver)");
        return 3;
    }
    if (got != sizeof(logData) || logData.Version != RCD_AUDIO_LOG_VERSION) {
        printf("Unsupported audio CDB log format/version.\n");
        return 3;
    }

    count = logData.TotalSeen;
    if (count > RCD_AUDIO_LOG_SLOTS) count = RCD_AUDIO_LOG_SLOTS;
    first = logData.TotalSeen - count;
    printf("RetroCD CD-Audio CDB trace: total=%lu retained=%lu\n",
           logData.TotalSeen, count);
    if (count == 0)
        printf("No CD-Audio-related SCSI commands recorded.\n");

    for (i = 0; i < count; i++) {
        slot = (first + i) % RCD_AUDIO_LOG_SLOTS;
        entry = &logData.Entries[slot];
        if (entry->Sequence != first + i + 1UL)
            continue;
        printf("#%lu target=%lu opcode=%02X %-22s CDB:",
               entry->Sequence, entry->Target,
               (unsigned)entry->Cdb[0], RcdAudioOpcodeName(entry->Cdb[0]));
        for (j = 0; j < entry->CdbLength && j < RCD_AUDIO_CDB_MAX; j++)
            printf(" %02X", (unsigned)entry->Cdb[j]);
        printf("\n");
        if (!entry->Completed) {
            printf("    result: not completed/captured\n");
            continue;
        }
        printf("    result: NTSTATUS=%08lX SRB=%02lX SCSI=%02lX bytes=%lu\n",
               entry->NtStatus, entry->SrbStatus, entry->ScsiStatus,
               entry->TransferLength);
        for (j = 0; j < entry->ReplyLength && j < RCD_AUDIO_REPLY_MAX; j++) {
            if ((j % 16UL) == 0)
                printf("    reply+%02lX:", j);
            printf(" %02X", (unsigned)entry->Reply[j]);
            if ((j % 16UL) == 15UL || j + 1UL == entry->ReplyLength)
                printf("\n");
        }
    }
    return 0;
}

static int CmdAudioClear(HANDLE h)
{
    DWORD got;
    got = 0;
    if (!DeviceIoControl(h, IOCTL_RCD_AUDIO_CLEAR,
                         NULL, 0, NULL, 0, &got, NULL)) {
        PrintWinError("audioclear (requires diagnostic driver)");
        return 3;
    }
    printf("CD-Audio CDB trace cleared.\n");
    return 0;
}

/* D10: independent, decimated READ SUB-CHANNEL trace. */
static DWORD RcdSubBe32(const unsigned char *p)
{
    return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) |
           ((DWORD)p[2] << 8) | (DWORD)p[3];
}

static int CmdSubLog(HANDLE h)
{
    RCD_SUB_TRACE_LOG logData;
    RCD_SUB_TRACE_ENTRY *e;
    DWORD got, count, first, i, slot, j;
    ZeroMemory(&logData, sizeof(logData));
    got = 0;
    if (!DeviceIoControl(h, IOCTL_RCD_SUB_TRACE_LOG,
                         NULL, 0, &logData, sizeof(logData), &got, NULL)) {
        PrintWinError("sublog (requires D10 RcdBus.sys)");
        return 3;
    }
    if (got != sizeof(logData) || logData.Version != RCD_SUB_TRACE_VERSION) {
        printf("Unsupported SUBLOG format; check RcdBus.sys and RetroCD.exe versions.\n");
        return 3;
    }
    count = logData.TotalCaptured;
    if (count > RCD_SUB_TRACE_SLOTS) count = RCD_SUB_TRACE_SLOTS;
    first = logData.TotalCaptured - count;
    printf("RetroCD D10 READ SUB-CHANNEL trace: seen=%lu recorded=%lu retained=%lu skipped=%lu\n",
           logData.TotalRequests, logData.TotalCaptured, count, logData.TotalSkipped);
    if (logData.TotalRequests == 0) printf("No READ SUB-CHANNEL requests received.\n");
    for (i = 0; i < count; ++i) {
        slot = (first + i) % RCD_SUB_TRACE_SLOTS;
        e = &logData.Entries[slot];
        if (e->Sequence != first + i + 1UL) continue;
        printf("#%lu req=%lu target=%lu CDB:",
               e->Sequence, e->RequestNumber, e->Target);
        for (j = 0; j < RCD_SUB_CDB_BYTES; ++j) printf(" %02X", (unsigned)e->Cdb[j]);
        printf("\n");
        printf("    result NT=%08lX SRB=%02lX SCSI=%02lX reply=%lu",
               e->NtStatus,e->SrbStatus,e->ScsiStatus,e->ReplyLength);
        for (j = 0; j < e->ReplyLength && j < RCD_SUB_REPLY_BYTES; ++j)
            printf(" %02X",(unsigned)e->Reply[j]);
        printf("\n");
        printf("    worker seq=%lu cmd=%lu status=%02lX current=%lu range=%lu..%lu\n",
               e->SnapshotSequence,e->SnapshotCommand,e->SnapshotAudioStatus,
               e->SnapshotCurrentLba,e->SnapshotStartLba,e->SnapshotEndLba);
        if (e->ReplyLength >= 4)
            printf("    sub audio=%02X sublen=%lu position-request=%s MSF=%s\n",
                   (unsigned)e->Reply[1],
                   (DWORD)e->Reply[2] * 256UL + (DWORD)e->Reply[3],
                   (e->Cdb[2]&0x40) ? "yes" : "no",
                   (e->Cdb[1]&0x02) ? "yes" : "no");
        if (e->ReplyLength >= 16) {
            printf("    sub adr/control=%02X track=%u index=%u",
                   (unsigned)e->Reply[5], (unsigned)e->Reply[6],
                   (unsigned)e->Reply[7]);
            if (e->Cdb[1]&0x02) {
                printf(" abs=%02u:%02u:%02u rel=%02u:%02u:%02u\n",
                       (unsigned)e->Reply[9],(unsigned)e->Reply[10],
                       (unsigned)e->Reply[11],(unsigned)e->Reply[13],
                       (unsigned)e->Reply[14],(unsigned)e->Reply[15]);
            } else {
                printf(" absLba=%lu relLba=%lu\n",
                       RcdSubBe32(e->Reply+8),RcdSubBe32(e->Reply+12));
            }
        }
    }
    return 0;
}

static int CmdSubClear(HANDLE h)
{
    DWORD got=0;
    if (!DeviceIoControl(h,IOCTL_RCD_SUB_TRACE_CLEAR,
                         NULL,0,NULL,0,&got,NULL)) {
        PrintWinError("subclear (requires D10 RcdBus.sys)");
        return 3;
    }
    printf("READ SUB-CHANNEL trace cleared.\n");
    return 0;
}

#endif /* !RCD_RELEASE_BUILD */

#if RCD_RELEASE_BUILD
#define RcdWorkEvent(Line) ((void)0)
#define RcdWorkEventIo(Event,Target,Sequence,Error) ((void)0)
#define RcdWorkPlayerSnapshot(Event,Target,Sequence,AudioStatus) ((void)0)
#else
/* Stage 5: opt-in AudioWorker event timing. OFF unless RETROCD_WORKLOG=1.
 * This helps distinguish repeated PLAY requests, MDX PBKDF2 setup, and
 * DirectSound's 288-sector prefill without touching the IOS/PDR path. */
/* D25 release: WORKLOG file I/O is OFF by default. To enable it,
 * set RETROCD_WORKLOG=1 before MOUNT (AUDIOWORKER inherits environment),
 * or compile with /DRCD_WORKLOG_DEFAULT=1. Kernel AUDIOLOG/SUBLOG are
 * unaffected and can still be read explicitly with CLI commands. */
#ifndef RCD_WORKLOG_DEFAULT
#define RCD_WORKLOG_DEFAULT 0
#endif
static int RcdWorkLogEnabled(void)
{
    static int enabled=-1;
    char opt[16];
    DWORD n;
    if (enabled>=0) return enabled;
    enabled=RCD_WORKLOG_DEFAULT ? 1 : 0;
    opt[0]=0;
    n=GetEnvironmentVariableA("RETROCD_WORKLOG",opt,sizeof(opt));
    if (n && n<sizeof(opt)) {
        if (strcmp(opt,"1")==0 || _stricmp(opt,"ON")==0 ||
            _stricmp(opt,"YES")==0) enabled=1;
        else if (strcmp(opt,"0")==0 || _stricmp(opt,"OFF")==0 ||
                 _stricmp(opt,"NO")==0) enabled=0;
    }
    return enabled;
}

/* D19 retains D18/D17 user-mode diagnostics. No driver ABI changes.
 * D17 user-mode only diagnostics. No driver ABI or on-disc format changes.
 * RCDWORK.LOG is next to RetroCD.exe. One append per significant event,
 * never one write per 20ms pump or 100ms mailbox poll. */
static int RcdWorkLogPath(char *path, DWORD capacity)
{
    char *a,*b,*sep;
    DWORD len;
    len=GetModuleFileNameA(NULL,path,capacity);
    if (!len || len>=capacity) return 0;
    a=strrchr(path,'\\');
    b=strrchr(path,'/');
    sep=(!a || (b && b>a)) ? b : a;
    if (!sep) return 0;
    if ((DWORD)(sep-path)+1UL+sizeof("RCDWORK.LOG")>capacity) return 0;
    strcpy(sep+1,"RCDWORK.LOG");
    return 1;
}
static void RcdWorkEvent(const char *line)
{
    char path[MAX_PATH];
    char prefix[80];
    HANDLE file;
    DWORD got;
    if (!RcdWorkLogEnabled()) return;
    if (!RcdWorkLogPath(path,sizeof(path))) return;
    file=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return;
    if (SetFilePointer(file,0,NULL,FILE_END)!=0xFFFFFFFFUL) {
        sprintf(prefix,"tick=%lu pid=%lu ",GetTickCount(),GetCurrentProcessId());
        WriteFile(file,prefix,(DWORD)strlen(prefix),&got,NULL);
        WriteFile(file,line,(DWORD)strlen(line),&got,NULL);
        WriteFile(file,"\r\n",2,&got,NULL);
    }
    CloseHandle(file);
}
static void RcdWorkEventIo(const char *event,DWORD target,DWORD seq,DWORD err)
{
    char line[180];
    if (!RcdWorkLogEnabled()) return;
    sprintf(line,"%s target=%lu seq=%lu winerr=%lu",event,target,seq,err);
    RcdWorkEvent(line);
}
/* Never log each 20ms pump or each IOCTL. These are cheap in-memory
 * aggregate timing statistics, emitted only on significant events. */
typedef struct RCD_WORK_IO_TIMING {
    DWORD PollCount, PollMaxMs, PollTotalMs;
    DWORD ReportCount, ReportMaxMs, ReportTotalMs;
    DWORD OtherMaxMs;
    DWORD MapMaxMs, StartMaxMs, StartLastMs;
    DWORD WorkerLoopMaxMs, WorkerLoopLastMs;
    DWORD WorkerLoopLate500;
    DWORD SleepMaxMs, SleepTotalMs, SleepCalls;
} RCD_WORK_IO_TIMING;
static RCD_WORK_IO_TIMING gRcdWorkIo;

static void RcdWorkPlayerSnapshot(const char *event,DWORD target,DWORD seq,
                                  DWORD audioStatus)
{
    RCD_PLAYER_DIAG d;
    char line[1700];
    if (!RcdWorkLogEnabled()) return;
    RcdPlayerGetDiag(&d);
    sprintf(line,
      "%s target=%lu seq=%lu audio=%02lX firstfail=%s hr=%08lX winerr=%lu "
      "warn=%s warnhr=%08lX maxgap_ms=%lu lastgap_ms=%lu late500=%lu "
      "pumps=%lu cursor=%lu writecursor=%lu passed=%lu serviced=%lu "
      "sectors=%lu lastread=%lu readfails=%lu uptime_ms=%lu",
      event,target,seq,audioStatus,RcdPlayerStageName(d.ErrorStage),
      d.HResult,d.Win32Error,RcdPlayerStageName(d.WarningStage),
      d.WarningHResult,d.MaxPumpGapMs,d.LastPumpGapMs,d.LatePumpCount,
      d.PumpCalls,d.LastPlayCursor,d.LastWriteCursor,d.LastPassedBlocks,
      d.ServicedBlocks,d.PlayedSectors,d.LastReadSector,d.ReadFailures,
      GetTickCount()-d.StartTick);
    /* D18: measures of actual blocking calls and ring recovery. All timing
     * measurements are coarse Win95 GetTickCount values in milliseconds. */
    sprintf(line+strlen(line),
       " D18 recovery=%lu recfail=%lu recrecentms=%lu recmaxms=%lu "
       "recgapms=%lu inferwrap_events=%lu resyncsector_delta=%lu "
       "pumpmaxms=%lu pumplastms=%lu readmaxms=%lu readtotalms=%lu "
       "readcalls=%lu seekmaxms=%lu lockmaxms=%lu unlockmaxms=%lu "
       "fillmaxms=%lu restored=%lu pollmaxms=%lu polltotalms=%lu "
       "reportmaxms=%lu reporttotalms=%lu mapmaxms=%lu "
       "startmaxms=%lu loopmaxms=%lu looplate500=%lu "
       "sleepmaxms=%lu sleeptotalms=%lu sleepcalls=%lu "
       "pollcalls=%lu reportcalls=%lu",
       d.Recoveries,d.RecoveryFailures,d.LastRecoveryMs,d.MaxRecoveryMs,
       d.LastRecoveryGapMs,d.InferredFullLoops,d.TotalResyncSectors,
       d.MaxPumpWorkMs,d.LastPumpWorkMs,d.MaxReadMs,d.TotalReadMs,
       d.ReadCalls,d.MaxSeekMs,d.MaxLockMs,d.MaxUnlockMs,
       d.MaxFillMs,d.BufferRestores,gRcdWorkIo.PollMaxMs,gRcdWorkIo.PollTotalMs,
       gRcdWorkIo.ReportMaxMs,gRcdWorkIo.ReportTotalMs,
       gRcdWorkIo.MapMaxMs,gRcdWorkIo.StartMaxMs,
       gRcdWorkIo.WorkerLoopMaxMs,gRcdWorkIo.WorkerLoopLate500,
       gRcdWorkIo.SleepMaxMs,gRcdWorkIo.SleepTotalMs,
       gRcdWorkIo.SleepCalls,gRcdWorkIo.PollCount,
       gRcdWorkIo.ReportCount);
    /* D21 timing: device/buffer reuse and each distinct startup stage.
     * This is a single event line, not a hot-path per-pump log. */
    sprintf(line+strlen(line),
       " D21 reused_ds=%lu reused_buf=%lu dllms=%lu wndms=%lu "
       "dsms=%lu coopms=%lu bufms=%lu fillms=%lu posms=%lu "
       "playms=%lu startlastms=%lu mdxopenms=%lu",
       d.D21ReuseDevice,d.D21ReuseBuffer,d.D21LoadDllMs,
       d.D21WindowMs,d.D21CreateDsMs,d.D21CoopMs,
       d.D21CreateBufferMs,d.D21InitialFillMs,d.D21SetPositionMs,
       d.D21PlayMs,gRcdWorkIo.StartLastMs,d.D75MdxOpenMs);
    sprintf(line+strlen(line),
       " D76 filems=%lu filemaxms=%lu filecalls=%lu "
       "inflatems=%lu inflatemaxms=%lu inflatecalls=%lu inflatebytes=%lu "
       "tablems=%lu tablecalls=%lu D77 fastgroups=%lu fallback=%lu",
       d.D76MdxFileReadMs,d.D76MdxFileReadMaxMs,d.D76MdxFileReadCalls,
       d.D76MdxRawInflateMs,d.D76MdxRawInflateMaxMs,
       d.D76MdxRawInflateCalls,d.D76MdxRawInflateBytes,
       d.D76MdxTableInflateMs,d.D76MdxTableInflateCalls,
       d.D77MdxZlibGroups,d.D77MdxPuffFallbacks);
    RcdWorkEvent(line);
}
#endif /* !RCD_RELEASE_BUILD */

/* Hidden AUDIOWORKER mode uses the existing CUE parser to build exactly
 * the same descriptor layout as MOUNT; it does not parse text in kernel. */
/* D20: CUE virtual gaps are logical disc sectors, not bytes in BIN.
 * Assemble a sequential map of physical FILE spans and synthetic silence
 * intervals; the same CUE parser/map builder is used by MOUNT. */
typedef struct RCD_AUDIO_GAP_EVENT {
    DWORD Physical;
    DWORD Length;
} RCD_AUDIO_GAP_EVENT;

#include "AUDIO/SOURCE_RUN.H"

#include "FORMATS\MDS\V2_CDDA_SOURCE.H"

static int RcdAudioPhysicalRuns(const RCD_DISC_FILE_DESC *files,
                                DWORD fileCount,DWORD *cursor,
                                DWORD physicalBegin,DWORD physicalEnd,
                                RCD_CDDA_SOURCE *dst)
{
    DWORD fi,physical,limit,take;
    physical=physicalBegin;
    while (physical<physicalEnd) {
        for (fi=0;fi<fileCount;fi++) {
            if (physical>=files[fi].DiscBaseLba &&
                physical-files[fi].DiscBaseLba<files[fi].FrameCount)
                break;
        }
        if (fi==fileCount) return 0;
        limit=files[fi].DiscBaseLba+files[fi].FrameCount;
        if (limit<physical || limit<files[fi].DiscBaseLba) return 0;
        take=physicalEnd-physical;
        if (take>limit-physical) take=limit-physical;
        if (!take || *cursor>0xFFFFFFFFUL-take) return 0;
        /* 2048-byte files cannot be streamed to 2352-byte CDDA buffers.
         * Such ranges (usually a data track) are returned as silence. */
        if (!RcdAudioAddRun(dst,*cursor,take,
                            (files[fi].SectorSize==2352UL ||
                             files[fi].SectorSize==2448UL) ? fi :
                            RCD_CDDA_SOURCE_GAP,
                            physical-files[fi].DiscBaseLba)) return 0;
        *cursor+=take;
        physical+=take;
    }
    return 1;
}

static int RcdBuildAudioSource(const RCD_DISC_MAP_HEADER *head,
                               const RCD_DISC_FILE_DESC *files,
                               const RCD_DISC_TRACK_DESC *tracks,
                               RCD_CDDA_SOURCE *dst)
{
    RCD_AUDIO_GAP_EVENT gaps[RCD_DISC_MAP_MAX_TRACKS*2];
    RCD_AUDIO_GAP_EVENT tmp;
    DWORD count,i,j,physical,logical,base,postPos;
    ZeroMemory(dst,sizeof(*dst));
    if (!head->FileCount || head->FileCount>RCD_CDDA_SOURCE_MAX_FILES ||
        head->TrackCount>RCD_DISC_MAP_MAX_TRACKS) return 0;
    dst->FileCount=head->FileCount;
    dst->LeadOutLba=head->LeadOutLba;
    base=0;
    for (i=0;i<head->FileCount;i++) {
        if (files[i].DiscBaseLba!=base ||
            base>0xFFFFFFFFUL-files[i].FrameCount) return 0;
        if (strlen(files[i].Path)>=RCD_CDDA_SOURCE_PATH) return 0;
        if (_stricmp(files[i].Type,"BINARY")!=0) return 0;
        strcpy(dst->Files[i].Path,files[i].Path);
        dst->Files[i].Frames=files[i].FrameCount;
        dst->Files[i].SectorSize=files[i].SectorSize;
        base+=files[i].FrameCount;
    }
    count=0;
    for (i=0;i<head->TrackCount;i++) {
        DWORD fi=tracks[i].FileIndex;
        if (fi>=head->FileCount ||
            tracks[i].Index01>files[fi].FrameCount) return 0;
        if (tracks[i].Mode==RCD_TRACK_MODE_AUDIO &&
            files[fi].SectorSize!=2352UL &&
            files[fi].SectorSize!=2448UL) return 0;
        physical=files[fi].DiscBaseLba+tracks[i].Index01;
        if (tracks[i].Pregap) {
            gaps[count].Physical=physical;
            gaps[count].Length=tracks[i].Pregap;
            ++count;
        }
        if (tracks[i].Postgap) {
            /* POSTGAP is outside the file: insert after the track's
             * physical audio, before INDEX 00 of the next track. */
            postPos=files[fi].DiscBaseLba+files[fi].FrameCount;
            if (i+1<head->TrackCount && tracks[i+1].FileIndex==fi) {
                if (tracks[i+1].Index00!=RCD_DISC_TIME_NONE)
                    postPos=files[fi].DiscBaseLba+tracks[i+1].Index00;
                else
                    postPos=files[fi].DiscBaseLba+tracks[i+1].Index01;
            }
            if (postPos<physical || postPos>base) return 0;
            gaps[count].Physical=postPos;
            gaps[count].Length=tracks[i].Postgap;
            ++count;
        }
    }
    /* 198 events maximum: insertion sort is small and C89-compatible. */
    for (i=1;i<count;i++) {
        tmp=gaps[i];
        j=i;
        while (j>0 && gaps[j-1].Physical>tmp.Physical) {
            gaps[j]=gaps[j-1];
            --j;
        }
        gaps[j]=tmp;
    }
    physical=0;
    logical=0;
    for (i=0;i<count;i++) {
        if (gaps[i].Physical<physical || gaps[i].Physical>base) return 0;
        if (!RcdAudioPhysicalRuns(files,head->FileCount,&logical,
                                   physical,gaps[i].Physical,dst)) return 0;
        if (!RcdAudioAddRun(dst,logical,gaps[i].Length,
                            RCD_CDDA_SOURCE_GAP,0)) return 0;
        logical+=gaps[i].Length;
        physical=gaps[i].Physical;
    }
    if (!RcdAudioPhysicalRuns(files,head->FileCount,&logical,
                               physical,base,dst)) return 0;
    if (logical!=head->LeadOutLba) return 0;
    /* Verify that INDEX 01 maps to the exact source sector advertised by
     * the driver, including cumulative gaps and multiple FILEs. */
    for (i=0;i<head->TrackCount;i++) {
        DWORD fi=tracks[i].FileIndex;
        int found=0;
        DWORD expected=files[fi].DiscBaseLba+tracks[i].Index01;
        for (j=0;j<dst->RunCount;j++) {
            const RCD_CDDA_SOURCE_RUN *r=&dst->Runs[j];
            if (tracks[i].DiscStartLba>=r->DiscBegin &&
                tracks[i].DiscStartLba<r->DiscEnd) {
                if ((files[fi].SectorSize==2352UL ||
                     files[fi].SectorSize==2448UL) &&
                    (r->FileIndex!=fi ||
                     files[fi].DiscBaseLba+r->FileBegin+
                      tracks[i].DiscStartLba-r->DiscBegin!=expected))
                    return 0;
                found=1;
                break;
            }
        }
        if (!found) return 0;
    }
    return 1;
}

/* NRG CDDA is direct, uncompressed PCM at per-track absolute byte offsets.
 * Never derive its physical positions from the CUE FileBegin*SectorSize
 * formula: mixed MODE1/2048 + AUDIO/2352 is not frame-aligned globally. */
#include "FORMATS/NRG/NRG_AUDIO_SOURCE.H"

/* Win9x reopens the existing parser/map builder and verifies the mounted
 * track geometry, as before. NT uses its already published RMAP below. */
static int RcdBuildNrgAudioSource(const RCD_DISC_MAP_DIAG *diag,
                                   DWORD start,DWORD end,
                                   RCD_CDDA_SOURCE *dst)
{
    BYTE *packet=NULL;
    DWORD bytes=0,i;
    const RCD_DISC_MAP_HEADER *head;
    const RCD_DISC_FILE_DESC *files;
    const RCD_DISC_TRACK_DESC *tracks;
    const RCD_DISC_NRG_OFFSET *offsets;
    int ok=0;
    if(!diag || !dst || !diag->CuePath[0])return 0;
    if(!RcdBuildNrgDiscMap(diag->CuePath,0,&packet,&bytes))return 0;
    head=(const RCD_DISC_MAP_HEADER*)packet;
    files=(const RCD_DISC_FILE_DESC*)(head+1);
    tracks=(const RCD_DISC_TRACK_DESC*)(files+head->FileCount);
    offsets=(const RCD_DISC_NRG_OFFSET*)(tracks+head->TrackCount);
    if(head->TrackCount==diag->TrackCount && head->LeadOutLba==diag->LeadOutLba){
        for(i=0;i<head->TrackCount;++i)
            if(tracks[i].DiscStartLba!=diag->Tracks[i].DiscStartLba ||
               tracks[i].Mode!=diag->Tracks[i].Mode)break;
        if(i==head->TrackCount)
            ok=RcdBuildNrgMapAudioSource(head,files,tracks,offsets,start,end,dst);
    }
    free(packet);return ok;
}

/* Shared MDX player source; track starts are the mounted TOC positions.
 * Actual PCM/gap reads remain in the existing MDX audio reader. */
static int RcdBuildMdxMapAudioSource(const char *path,DWORD leadout,DWORD count,
                                    const RCD_DISC_TRACK_DESC *tracks,
                                    DWORD start,DWORD end,RCD_CDDA_SOURCE *source)
{
    if(!path || !path[0] || strlen(path)>=RCD_CDDA_SOURCE_PATH ||
       !count || count>99 || start>=end || end>leadout)return 0;
    {
        DWORD begin=0,i;
        int found=0,pureAudio=1;
        for(i=0;i<count;++i)
            if(tracks[i].Mode!=RCD_TRACK_MODE_AUDIO)pureAudio=0;
        if(count<2 && !pureAudio)return 0;
        ZeroMemory(source,sizeof(*source));
        source->Kind=RCD_CDDA_SOURCE_KIND_MDX_MULTI;
        source->FileCount=1;
        source->LeadOutLba=leadout;
        strcpy(source->Files[0].Path,path);
        source->Files[0].Frames=leadout;
        source->Files[0].SectorSize=2352;
        for (i=0;i<count;++i) {
            const RCD_DISC_TRACK_DESC *t=&tracks[i];
            DWORD tEnd=(i+1<count) ?
                     tracks[i+1].DiscStartLba:leadout;
            DWORD tStart=pureAudio && i==0?0:t->DiscStartLba;
            if (tEnd<=t->DiscStartLba ||
                (i && t->DiscStartLba<begin)) return 0;
            if (t->Mode==RCD_TRACK_MODE_AUDIO) {
                if (!RcdAudioAddRun(source,tStart,
                                     tEnd-tStart,0,tStart)) return 0;
                if (start>=tStart && start<tEnd) found=1;
            } else if (end>t->DiscStartLba && start<tEnd) {
                /* A data run must not be treated as PCM. */
                return 0;
            }
            begin=tEnd;
        }
        return found && source->RunCount!=0;
    }
}

static int RcdNtAudioMapSource(HANDLE h,DWORD target,DWORD start,DWORD end,RCD_CDDA_SOURCE *source)
{
    RCD_AUDIO_MESSAGE msg;
    RCD06_CUE_REQUEST *r;
    RCD_DISC_MAP_HEADER header;
    RCD_DISC_FILE_DESC *files;
    DWORD got,i,error;
    int okPaths;
    BOOL ok=FALSE;
    int good=0;
    r=(RCD06_CUE_REQUEST*)malloc(sizeof(*r));
    if(!r)return 0;
    ZeroMemory(&msg,sizeof(msg));msg.Version=RCD_AUDIO_BRIDGE_VERSION;
    msg.Target=target;msg.Sequence=gRcdNtAudioSequence;msg.StartLba=start;msg.EndLba=end;
    for(i=0;i<20;++i){
        ok=DeviceIoControl(h,RCD06_AUDIO_MAP_IOCTL,&msg,sizeof(msg),r,sizeof(*r),&got,NULL);
        if(ok)break;
        error=GetLastError();
        if(error!=ERROR_BUSY && error!=ERROR_NOT_READY)break;
        Sleep(10);
    }
    if(ok && got==sizeof(*r) && r->Abi==RCD06_CUE_ABI &&
       r->TotalBytes==sizeof(*r) && r->Geometry.Layout==RCD06_AUDIO_MDX_MULTI){
        char path[RCD_CDDA_SOURCE_PATH];
        if(r->DescriptorPath[RCD04_PATH_CHARS-1]==0 &&
           WideCharToMultiByte(CP_ACP,0,r->DescriptorPath,-1,path,sizeof(path),NULL,NULL))
            good=RcdBuildMdxMapAudioSource(path,r->Geometry.LeadOutLba,
                   r->Geometry.TrackCount,r->Geometry.Tracks,start,end,source);
    }else if(ok && got==sizeof(*r) && Rcd06CueRequestValid(r)){
        ZeroMemory(&header,sizeof(header));
        header.FileCount=r->Geometry.FileCount;header.TrackCount=r->Geometry.TrackCount;
        header.LeadOutLba=r->Geometry.LeadOutLba;
        files=(RCD_DISC_FILE_DESC*)malloc(header.FileCount*sizeof(*files));
        if(files){
            ZeroMemory(files,header.FileCount*sizeof(*files));okPaths=1;
            for(i=0;i<header.FileCount;++i){
                files[i].SectorSize=r->Geometry.Files[i].SectorSize;
                files[i].FrameCount=r->Geometry.Files[i].FrameCount;
                files[i].SizeLow=r->Geometry.Files[i].FileBytes;
                files[i].DiscBaseLba=r->Geometry.Files[i].DiscBaseLba;
                strcpy(files[i].Type,"BINARY");
                if(!WideCharToMultiByte(CP_ACP,0,r->BackingPath[i],-1,
                    files[i].Path,sizeof(files[i].Path),NULL,NULL)){okPaths=0;break;}
            }
            if(okPaths){
                if(r->Geometry.Layout==RCD06_LAYOUT_NRG_ABS){
                    header.Version=RCD_DISC_MAP_VERSION_NRG;
                    header.ImageType=RCD_IMAGE_TYPE_NRG;
                    good=RcdBuildNrgMapAudioSource(&header,files,r->Geometry.Tracks,
                                                  r->Geometry.Offsets,start,end,source);
                }else if(r->Geometry.Layout==RCD06_LAYOUT_MDS_ABS){
                    header.Version=RCD_DISC_MAP_VERSION_MDS_V2_MULTI;
                    header.ImageType=RCD_IMAGE_TYPE_CUE_BIN;
                    good=RcdBuildMdsV2AudioSource(&header,files,r->Geometry.Tracks,
                                                 r->Geometry.Offsets,start,end,source);
                }else good=RcdBuildAudioSource(&header,files,r->Geometry.Tracks,source);
            }
            free(files);
        }
    }
    free(r);return good;
}

static int RcdAudioMapFile(HANDLE h,DWORD target,DWORD start,DWORD end,
                           RCD_CDDA_SOURCE *source)
{
    RCD_DISC_MAP_DIAG diag;
    RCD_CUE_DISC *disc;
    BYTE *bytes;
    DWORD mapSize,i;
    RCD_DISC_MAP_HEADER *head;
    RCD_DISC_FILE_DESC *files;
    RCD_DISC_TRACK_DESC *tracks;
    int good;
    if(gRcdNtAudioWorker)return RcdNtAudioMapSource(h,target,start,end,source);
    if (!source || !RcdQueryDiscMap(h,target,&diag) || !diag.Valid ||
        end<=start || end>diag.LeadOutLba) return 0;
    if (diag.ImageType==RCD_IMAGE_TYPE_NRG)
        return RcdBuildNrgAudioSource(&diag,start,end,source);
    if(diag.ImageType==RCD_IMAGE_TYPE_MDX_MULTI)
        return RcdBuildMdxMapAudioSource(diag.CuePath,diag.LeadOutLba,diag.TrackCount,
                                         diag.Tracks,start,end,source);
    if (diag.ImageType!=RCD_IMAGE_TYPE_CUE_BIN &&
        diag.ImageType!=RCD_IMAGE_TYPE_CCD) return 0;
    disc=NULL;
    bytes=NULL;mapSize=0;
    if (RcdDetectImageFormat(diag.CuePath)==RCD_IMAGE_FORMAT_MDS) {
        good=RcdBuildMdsDiscMap(diag.CuePath,target,&bytes,&mapSize);
    } else if (RcdDetectImageFormat(diag.CuePath)==RCD_IMAGE_FORMAT_CCD) {
        disc=(RCD_CUE_DISC*)malloc(sizeof(*disc));
        if (!disc) return 0;
        good=RcdParseCcd(diag.CuePath,disc);
        if (good) good=RcdBuildDiscMap(disc,target,&bytes,&mapSize);
    } else {
        disc=(RCD_CUE_DISC*)malloc(sizeof(*disc));
        if (!disc) return 0;
        good=RcdParseCue(diag.CuePath,disc);
        if (good) good=RcdBuildDiscMap(disc,target,&bytes,&mapSize);
    }
    if (good) {
        head=(RCD_DISC_MAP_HEADER*)bytes;
        files=(RCD_DISC_FILE_DESC*)(bytes+sizeof(*head));
        tracks=(RCD_DISC_TRACK_DESC*)((BYTE*)files+head->FileCount*sizeof(*files));
        if (head->FileCount!=diag.FileCount ||
            head->TrackCount!=diag.TrackCount ||
            head->LeadOutLba!=diag.LeadOutLba) good=0;
        for (i=0;good && i<head->TrackCount;i++) {
            if (tracks[i].DiscStartLba!=diag.Tracks[i].DiscStartLba ||
                tracks[i].Mode!=diag.Tracks[i].Mode ||
                tracks[i].FileIndex!=diag.Tracks[i].FileIndex ||
                tracks[i].Index01!=diag.Tracks[i].Index01 ||
                tracks[i].Pregap!=diag.Tracks[i].Pregap ||
                tracks[i].Postgap!=diag.Tracks[i].Postgap) good=0;
        }
        if (good && head->Version==RCD_DISC_MAP_VERSION_MDS_V2_MULTI) {
            const RCD_DISC_NRG_OFFSET *offsets=(const RCD_DISC_NRG_OFFSET *)
                ((const BYTE *)tracks+head->TrackCount*sizeof(*tracks));
            good=RcdBuildMdsV2AudioSource(head,files,tracks,offsets,
                                          start,end,source);
        } else if (good) {
            good=RcdBuildAudioSource(head,files,tracks,source);
        }
    }
    if (bytes) free(bytes);
    if (disc) free(disc);
    return good;
}

#if RCD_RELEASE_BUILD
static int RcdAudioBridgeIoctl(HANDLE h,DWORD code,
                               RCD_AUDIO_MESSAGE *msg,int withOut)
{
    DWORD got=0;
    int ok=DeviceIoControl(h,code,msg,sizeof(*msg),
             withOut ? msg : NULL,withOut ? sizeof(*msg) : 0,&got,NULL);
    return ok && (!withOut || got==sizeof(*msg));
}
static int RcdTimedAudioMap(HANDLE h,DWORD target,DWORD start,DWORD end,
                            RCD_CDDA_SOURCE *source)
{
    return RcdAudioMapFile(h,target,start,end,source);
}
static int RcdTimedPlayerStart(const RCD_CDDA_SOURCE *source,DWORD start,
                               DWORD sectors,const BYTE *channels,
                               const BYTE *volumes)
{
    return RcdPlayerStart(source,start,sectors,channels,volumes);
}
#else
static int RcdAudioBridgeIoctl(HANDLE h,DWORD code,
                               RCD_AUDIO_MESSAGE *msg,int withOut)
{
    DWORD got=0,t,ms;
    int ok;
    t=GetTickCount();
    {
        DWORD savedErr;
        ok=DeviceIoControl(h,code,msg,sizeof(*msg),
               withOut ? msg : NULL,withOut ? sizeof(*msg) : 0,&got,NULL);
        savedErr=ok ? 0 : GetLastError();
        ms=GetTickCount()-t;
        if (!ok) SetLastError(savedErr);
    }
    if (code==IOCTL_RCD_AUDIO_POLL) {
        ++gRcdWorkIo.PollCount;
        gRcdWorkIo.PollTotalMs+=ms;
        if (ms>gRcdWorkIo.PollMaxMs) gRcdWorkIo.PollMaxMs=ms;
    } else if (code==IOCTL_RCD_AUDIO_REPORT) {
        ++gRcdWorkIo.ReportCount;
        gRcdWorkIo.ReportTotalMs+=ms;
        if (ms>gRcdWorkIo.ReportMaxMs) gRcdWorkIo.ReportMaxMs=ms;
    } else if (ms>gRcdWorkIo.OtherMaxMs) gRcdWorkIo.OtherMaxMs=ms;
    return ok && (!withOut || got==sizeof(*msg));
}

static int RcdTimedAudioMap(HANDLE h,DWORD target,DWORD start,DWORD end,
                             RCD_CDDA_SOURCE *source)
{
    DWORD t=GetTickCount(),ms;
    int ok=RcdAudioMapFile(h,target,start,end,source);
    ms=GetTickCount()-t;
    if (ms>gRcdWorkIo.MapMaxMs) gRcdWorkIo.MapMaxMs=ms;
    return ok;
}
static int RcdTimedPlayerStart(const RCD_CDDA_SOURCE *source,DWORD start,DWORD sectors,
                               const BYTE *channels,const BYTE *volumes)
{
    DWORD t=GetTickCount(),ms;
    int ok=RcdPlayerStart(source,start,sectors,channels,volumes);
    ms=GetTickCount()-t;
    gRcdWorkIo.StartLastMs=ms;
    if (ms>gRcdWorkIo.StartMaxMs) gRcdWorkIo.StartMaxMs=ms;
    return ok;
}

#endif

/* D20 preserves D19 one-thread IO planning and 288-sector ring. */
/* D19: keep the single Win9x user-mode worker.  NEVER perform a sweep of
 * eight blocking IOCTLs between two DirectSound pumps.  Process at most one
 * regularly scheduled POLL or REPORT per loop, with the pump first.
 * Windows 95 / 86Box can take hundreds of milliseconds per IOCTL. */
#define RCD_D19_NO_TARGET        0xFFFFFFFFUL
#define RCD_D19_POLL_MS          100UL
#define RCD_D19_ACTIVE_POLL_MS   650UL
#define RCD_D19_OTHER_POLL_MS    900UL
#define RCD_D19_REPORT_MS        500UL
#include "AUDIO\AUDIO_POLL_PRIORITY.H"

/* D25: DirectSound's cooperative-level HWND belongs to this Audio Worker
 * thread. Win95 needs it to dispatch broadcast/window messages when a
 * full-screen DOS session ends. D22L3 A/B test confirmed that omitting
 * this bounded message pump leaves the shell black; with it, shell repaints.
 * Do not block: the DirectSound ring still needs regular servicing. */
static int RcdWorkerDispatchPendingMessages(void)
{
    MSG message;
    unsigned count=0;
    while (count<32U && PeekMessageA(&message,NULL,0,0,PM_REMOVE)) {
        if (message.message==WM_QUIT) return 0;
        TranslateMessage(&message);
        DispatchMessageA(&message);
        ++count;
    }
    return 1;
}

/* DEV12 diagnostic: try a single WaveOut open/close only if the normal
 * DirectSound CD-DA startup failed with DSERR_ALLOCATED on Win98/ME.
 * Resolve WINMM at runtime to avoid changing the known-good 98DDK link.
 * This deliberately queues no PCM data and never changes the player.
 * DWORD is appropriate for callback/instance values in this Win32 build. */
#if !RCD_RELEASE_BUILD
typedef MMRESULT (WINAPI *RCD_D12_WAVE_OPEN)(
    LPHWAVEOUT,UINT,const WAVEFORMATEX *,DWORD,DWORD,DWORD);
typedef MMRESULT (WINAPI *RCD_D12_WAVE_CLOSE)(HWAVEOUT);

static void RcdD12ProbeWaveOut(DWORD target,DWORD seq)
{
    HMODULE module;
    RCD_D12_WAVE_OPEN openFn;
    RCD_D12_WAVE_CLOSE closeFn;
    WAVEFORMATEX format;
    HWAVEOUT wave;
    MMRESULT opened,closed;
    DWORD startTick;
    char line[200];

    startTick=GetTickCount();
    module=LoadLibraryA("WINMM.DLL");
    if (!module) {
        sprintf(line,"D12_WAVE_LOAD_FAIL target=%lu seq=%lu winerr=%lu",
                target,seq,GetLastError());
        RcdWorkEvent(line);
        return;
    }
    openFn=(RCD_D12_WAVE_OPEN)GetProcAddress(module,"waveOutOpen");
    closeFn=(RCD_D12_WAVE_CLOSE)GetProcAddress(module,"waveOutClose");
    if (!openFn || !closeFn) {
        sprintf(line,"D12_WAVE_EXPORT_FAIL target=%lu seq=%lu winerr=%lu",
                target,seq,GetLastError());
        RcdWorkEvent(line);
        FreeLibrary(module);
        return;
    }
    ZeroMemory(&format,sizeof(format));
    format.wFormatTag=WAVE_FORMAT_PCM;
    format.nChannels=2;
    format.nSamplesPerSec=44100UL;
    format.wBitsPerSample=16;
    format.nBlockAlign=4;
    format.nAvgBytesPerSec=176400UL;
    wave=NULL;
    opened=openFn(&wave,WAVE_MAPPER,&format,0,0,CALLBACK_NULL);
    sprintf(line,"D12_WAVE_OPEN target=%lu seq=%lu mmresult=%lu elapsed_ms=%lu",
            target,seq,(DWORD)opened,GetTickCount()-startTick);
    RcdWorkEvent(line);
    if (opened==MMSYSERR_NOERROR && wave) {
        closed=closeFn(wave);
        sprintf(line,"D12_WAVE_CLOSE target=%lu seq=%lu mmresult=%lu elapsed_ms=%lu",
                target,seq,(DWORD)closed,GetTickCount()-startTick);
        RcdWorkEvent(line);
    } else if (opened==MMSYSERR_NOERROR) {
        sprintf(line,"D12_WAVE_OPEN_NO_HANDLE target=%lu seq=%lu",target,seq);
        RcdWorkEvent(line);
    }
    FreeLibrary(module);
}

#endif

/* Report the correct target and generation of the transport, clamping
 * the PCM cursor to the accepted PLAY range. */
static int RcdAudioReportPlayback(HANDLE h,RCD_AUDIO_MESSAGE *rep,
                                  DWORD target,DWORD seq,DWORD status,
                                  DWORD start,DWORD end,DWORD sectors)
{
    DWORD span=end-start;
    ZeroMemory(rep,sizeof(*rep));
    rep->Version=RCD_AUDIO_BRIDGE_VERSION;
    rep->Target=target;
    rep->Sequence=seq;
    rep->AudioStatus=status;
    rep->CurrentLba=start+(sectors<span?sectors:span);
    return RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REPORT,rep,0);
}

static void RcdAudioReleaseOwner(HANDLE h,HANDLE mutex)
{
    CloseHandle(h);
    if (mutex) CloseHandle(mutex);
}

/* Own the control handle through cleanup; closing it unregisters the
 * audio owner before a new process can acquire the singleton name. */
static int RcdAudioWorker(HANDLE h)
{
    HANDLE mutex,unitsEvent;
    RCD_AUDIO_MESSAGE msg,rep;
    DWORD lastSeq[8],lastVolSeq[8],target,curStatus,curSectors;
    DWORD activeTarget,activeSeq,activeStartLba,activeEndLba;
    DWORD retainedTarget; /* D21: owner of retained DirectSound after STOP */
    DWORD retainedIdleSince; /* DEV9: bound idle DirectSound retention */
    DWORD lastReport,emptySince,now,lastPoll,lastActivePoll,lastOtherPoll;
    DWORD reportErrorSeq,lastWorkerTick;
    DWORD presentMask,roundRobin,mediaBit;
    DWORD lastUnitScan,newMountedMask,otherMountedMask;
    DWORD eventResult;
    DWORD activePolls,otherPolls,activeStreak;
    RCD_CDDA_SOURCE *audioSource;
    int newRequest,anyMedia,didIo,donePlaying,isWin95,retainedIdleArmed;

    mutex=CreateMutexA(NULL,FALSE,"RetroCD_066A7_AudioWorker");
    if (!mutex) {
        RcdWorkEventIo("WORKER_MUTEX_FAIL",0,0,GetLastError()); RcdAudioReleaseOwner(h,NULL); return 3;
    }
    if (GetLastError()==ERROR_ALREADY_EXISTS) {RcdAudioReleaseOwner(h,mutex);return 0;}
    RcdWorkEvent("WORKER_START D24 shared NO_PREWARM + D12 wave probe");
#if !RCD_RELEASE_BUILD
    ZeroMemory(&gRcdWorkIo,sizeof(gRcdWorkIo));
#endif
    ZeroMemory(lastSeq,sizeof(lastSeq));
    ZeroMemory(lastVolSeq,sizeof(lastVolSeq));
    ZeroMemory(&msg,sizeof(msg));
    msg.Version=RCD_AUDIO_BRIDGE_VERSION;
    if (!RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REGISTER,&msg,0)) {
        RcdWorkEventIo("REGISTER_FAIL",0,0,GetLastError());
        RcdAudioReleaseOwner(h,mutex);
        return 3;
    }
    if(gRcdNtAudioWorker){
        DWORD slot;
        gRcdNtAudioSlots=1;
        for(slot=1;slot<RCD04_SLOT_COUNT;++slot){
            ZeroMemory(&msg,sizeof(msg));msg.Version=RCD_AUDIO_BRIDGE_VERSION;msg.Target=slot;
            if(RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REGISTER,&msg,0))gRcdNtAudioSlots|=1UL<<slot;
            else RcdWorkEventIo("NT_SLOT_REGISTER_FAIL",slot,0,GetLastError());
        }
    }
    RcdWorkEvent("REGISTER_OK");
    /* D24: create the units event before beginning the normal worker loop. */
    unitsEvent=CreateEventA(NULL,FALSE,FALSE,RCD_D24_UNITS_EVENT);
    /* If CreateEvent fails, periodic reconciliation still works. */
    /* 0.88: shared NO_PREWARM default for Win95/Win98/ME.
     * Do not acquire DirectSound during Audio Worker startup on ANY Win9x
     * platform. DirectSoundCreate, cooperative level and the PCM buffer
     * are initialized at first PLAY by the common RcdPlayerStart path.
     * Preserve the independent Win95/Win98 runtime distinction for later
     * idle retention and diagnostics; the kernel drivers are unchanged.
     * A DOS game which has acquired the sound card may prevent a later
     * DirectSoundCreate (DSERR_ALLOCATED), including on Win95. */
    isWin95=IsWindows95Runtime();
    activeTarget=RCD_D19_NO_TARGET;
    retainedTarget=RCD_D19_NO_TARGET;
    retainedIdleSince=0;
    retainedIdleArmed=0;
    activeSeq=0;
    activeStartLba=activeEndLba=0;
    reportErrorSeq=RCD_D19_NO_TARGET;
    emptySince=GetTickCount();
    lastPoll=emptySince-RCD_D19_POLL_MS;
    lastActivePoll=emptySince-RCD_D19_ACTIVE_POLL_MS;
    lastOtherPoll=emptySince-RCD_D19_OTHER_POLL_MS;
    lastReport=emptySince;
    lastWorkerTick=0;
    presentMask=0;
    roundRobin=0;
    lastUnitScan=GetTickCount()-RCD_D24_SCAN_MS;
    activePolls=otherPolls=activeStreak=0;
    audioSource=NULL;

    for (;;) {
        /* D25: dispatch messages of the DirectSound HWND before any
         * potentially blocking CD-ROM IOCTL, as validated in D22L3. */
        if (!RcdWorkerDispatchPendingMessages())
            goto finished;
        now=GetTickCount();
#if !RCD_RELEASE_BUILD
        if (lastWorkerTick) {
            DWORD dt=now-lastWorkerTick;
            gRcdWorkIo.WorkerLoopLastMs=dt;
            if (dt>gRcdWorkIo.WorkerLoopMaxMs) gRcdWorkIo.WorkerLoopMaxMs=dt;
            if (dt>500UL) ++gRcdWorkIo.WorkerLoopLate500;
        }
        lastWorkerTick=now;
#endif
        didIo=0;

        /* FIRST service the DirectSound ring, BEFORE any possibly slow IOCTL. */
        if (activeTarget!=RCD_D19_NO_TARGET) {
            DWORD elapsed;
            curSectors=0;
            curStatus=RcdPlayerPump(&curSectors);
            now=GetTickCount();
            donePlaying=(curStatus==RCD_AUDIO_ST_FINISHED ||
                         curStatus==RCD_AUDIO_ST_FAILED);
            elapsed=now-lastReport;
            /* Report at most every 500 ms, except immediately on final state.
             * Do NOT do another POLL to obtain the track range: it is cached
             * from the accepted PLAY. Kernel discards stale seq REPORT safely. */
            /* D79: Under disk contention, Pump may take longer than 500ms.
             * The previous report-first ordering then sent a REPORT on
             * EVERY iteration, set didIo=1 and starved AUDIO_POLL.  In the
             * Monkey MDX log that meant just one poll in 31 seconds.
             * Yield a periodic report to a due active-target poll if the
             * last report is newer than the last active-target poll.
             * A terminal report is NEVER deferred.  The existing pump-
             * first and one-control-IOCTL-per-loop rules remain intact. */
            if (donePlaying ||
                (elapsed>=RCD_D19_REPORT_MS &&
                 !((presentMask & (1UL<<activeTarget)) &&
                   RcdAudioReportYieldsToPoll(now,lastPoll,lastActivePoll,
                       lastReport,RCD_D19_POLL_MS,
                       RCD_D19_ACTIVE_POLL_MS)))) {
                if (!RcdAudioReportPlayback(h,&rep,activeTarget,activeSeq,curStatus,
                       activeStartLba,activeEndLba,curSectors) &&
                    reportErrorSeq!=activeSeq) {
                    reportErrorSeq=activeSeq;
                    RcdWorkEventIo("REPORT_FAIL",activeTarget,activeSeq,GetLastError());
                }
                lastReport=GetTickCount();
                didIo=1;
            }
            if (donePlaying) {
                RcdWorkPlayerSnapshot(curStatus==RCD_AUDIO_ST_FAILED ?
                                      "PUMP_FAILED" : "PLAY_FINISHED",
                                      activeTarget,activeSeq,curStatus);
                RcdPlayerStop();
                activeTarget=RCD_D19_NO_TARGET;
                activeStartLba=activeEndLba=0;
            }
        }

        /* D24: refresh the bus-mounted-target mask when a CLI command
         * signals ADD/REMOVE/MOUNT/UNMOUNT; also reconcile every 5 seconds
         * if another tool changed the bus, or a notification was lost.
         * This is ONE unit-table IOCTL, not a sweep of eight AUDIO_POLLs.
         * Preserve D19's pump-before-I/O and one-POLL-per-loop invariants. */
        now=GetTickCount();
        eventResult=unitsEvent ? WaitForSingleObject(unitsEvent,0) : WAIT_TIMEOUT;
        if (eventResult==WAIT_OBJECT_0 ||
            now-lastUnitScan>=RCD_D24_SCAN_MS) {
            if (RcdD24ReadMountedMask(h,&newMountedMask)) {
                presentMask=newMountedMask;
                /* An absent target will no longer be polled, so perform the
                 * old MEDIA_GONE cleanup here on UNMOUNT or REMOVE. */
                if (activeTarget!=RCD_D19_NO_TARGET &&
                    !(presentMask & (1UL<<activeTarget))) {
                    RcdPlayerShutdown();
                    retainedTarget=RCD_D19_NO_TARGET;
                    activeTarget=RCD_D19_NO_TARGET;
                    activeStartLba=activeEndLba=0;
                }
                if (retainedTarget!=RCD_D19_NO_TARGET &&
                    !(presentMask & (1UL<<retainedTarget))) {
                    RcdPlayerShutdown();
                    retainedTarget=RCD_D19_NO_TARGET;
                }
            }
            lastUnitScan=GetTickCount();
        }
        /* Only existing mounted drives are eligible for AUDIO_POLL.
         * When none is active, poll mounted drives in round-robin order.
         * When playing, keep D19's active/other polling rates unchanged. */
        now=GetTickCount();
        target=RCD_D19_NO_TARGET;
        if (!didIo && presentMask && now-lastPoll>=RCD_D19_POLL_MS) {
            if (activeTarget==RCD_D19_NO_TARGET) {
                target=RcdD24NextMounted(presentMask,&roundRobin);
            } else {
                otherMountedMask=presentMask & ~(1UL<<activeTarget);
                if (otherMountedMask && activeStreak>=1UL &&
                    now-lastOtherPoll>=RCD_D19_OTHER_POLL_MS) {
                    target=RcdD24NextMounted(otherMountedMask,&roundRobin);
                } else if (now-lastActivePoll>=RCD_D19_ACTIVE_POLL_MS) {
                    target=activeTarget;
                } else if (otherMountedMask &&
                           now-lastOtherPoll>=RCD_D19_OTHER_POLL_MS) {
                    target=RcdD24NextMounted(otherMountedMask,&roundRobin);
                }
            }
        }
        if (target!=RCD_D19_NO_TARGET) {
            lastPoll=now;
            if (target==activeTarget) {
                lastActivePoll=now;
                ++activePolls;
                ++activeStreak;
            } else {
                lastOtherPoll=now;
                ++otherPolls;
                activeStreak=0;
            }
            ZeroMemory(&msg,sizeof(msg));
            msg.Version=RCD_AUDIO_BRIDGE_VERSION;
            msg.Target=target;
            if (!RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_POLL,&msg,1)) {
                RcdWorkEventIo("POLL_FAIL_EXIT",target,activeSeq,GetLastError());
                goto finished;
            }
            mediaBit=1UL<<target;
            if (msg.MediaPresent) presentMask|=mediaBit;
            else presentMask&=~mediaBit;
            newRequest=(lastSeq[target]!=msg.Sequence);
            if (newRequest) {
                lastSeq[target]=msg.Sequence;
                if (msg.Command==RCD_AUDIO_CMD_PLAY) {
                    RcdWorkEventIo("PLAY_RECEIVED",target,msg.Sequence,0);
                    if (activeTarget!=RCD_D19_NO_TARGET) {
                        RcdWorkPlayerSnapshot("PLAY_INTERRUPTED",activeTarget,
                                              activeSeq,RCD_AUDIO_ST_PLAYING);
                        RcdPlayerStop();
                        if (activeTarget!=target) {
                            if (!RcdAudioReportPlayback(h,&rep,activeTarget,activeSeq,
                                   RCD_AUDIO_ST_IDLE,activeStartLba,activeEndLba,curSectors))
                                RcdWorkEventIo("REPORT_FAIL",activeTarget,activeSeq,GetLastError());
                        }
                    }
                    activeTarget=target;
                    activeSeq=msg.Sequence;
                    if(gRcdNtAudioWorker)gRcdNtAudioSequence=activeSeq;
                    activeStartLba=msg.StartLba;
                    activeEndLba=msg.EndLba;
                    lastActivePoll=now;
                    activeStreak=0;
                    lastReport=GetTickCount();
                    reportErrorSeq=RCD_D19_NO_TARGET;
                    /* Track-local stats reset as in D18. */
#if !RCD_RELEASE_BUILD
                    ZeroMemory(&gRcdWorkIo,sizeof(gRcdWorkIo));
#endif
                    audioSource=(RCD_CDDA_SOURCE*)malloc(sizeof(*audioSource));
                    if (!audioSource ||
                        !RcdTimedAudioMap(h,target,msg.StartLba,msg.EndLba,
                                          audioSource)) {
                        RcdWorkEventIo("MAP_FAIL",target,msg.Sequence,
                                       audioSource ? GetLastError() : ERROR_NOT_ENOUGH_MEMORY);
                        ZeroMemory(&rep,sizeof(rep));
                        rep.Version=RCD_AUDIO_BRIDGE_VERSION;
                        rep.Target=target;
                        rep.Sequence=activeSeq;
                        rep.AudioStatus=RCD_AUDIO_ST_FAILED;
                        rep.CurrentLba=msg.StartLba;
                        if (!RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REPORT,&rep,0))
                            RcdWorkEventIo("REPORT_FAIL",target,activeSeq,GetLastError());
                        activeTarget=RCD_D19_NO_TARGET;
                    } else if (!RcdTimedPlayerStart(audioSource,msg.StartLba,
                                                    msg.EndLba-msg.StartLba,
                                                    msg.AudioChannel,msg.AudioVolume)) {
                        RcdWorkPlayerSnapshot("START_FAILED",target,activeSeq,
                                              RCD_AUDIO_ST_FAILED);
                        /* Inspect the original fatal error before doing any
                         * diagnostic work. The probe never replaces PLAY. */
#if !RCD_RELEASE_BUILD
                        if (!isWin95) {
                            RCD_PLAYER_DIAG diag;
                            RcdPlayerGetDiag(&diag);
                            if (diag.ErrorStage==RCD_PFAIL_DS_CREATE &&
                                diag.HResult==RCD_D12_DSERR_ALLOCATED)
                                RcdD12ProbeWaveOut(target,activeSeq);
                        }
#endif
                        ZeroMemory(&rep,sizeof(rep));
                        rep.Version=RCD_AUDIO_BRIDGE_VERSION;
                        rep.Target=target;
                        rep.Sequence=activeSeq;
                        rep.AudioStatus=RCD_AUDIO_ST_FAILED;
                        rep.CurrentLba=msg.StartLba;
                        if (!RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REPORT,&rep,0))
                            RcdWorkEventIo("REPORT_FAIL",target,activeSeq,GetLastError());
                        activeTarget=RCD_D19_NO_TARGET;
                        retainedTarget=RCD_D19_NO_TARGET;
                    } else {
                        retainedTarget=target;
                        RcdWorkPlayerSnapshot("PLAY_STARTED",target,activeSeq,
                                              RCD_AUDIO_ST_PLAYING);
                    }
                    if (audioSource) free(audioSource);
                    audioSource=NULL;
                } else if (target==activeTarget) {
                    activeSeq=msg.Sequence;
                    if (msg.Command==RCD_AUDIO_CMD_STOP || !msg.MediaPresent) {
                        RcdWorkPlayerSnapshot("TRANSPORT_STOP",target,activeSeq,
                                              RCD_AUDIO_ST_IDLE);
                        RcdPlayerStop();
                        activeTarget=RCD_D19_NO_TARGET;
                        activeStartLba=activeEndLba=0;
                        ZeroMemory(&rep,sizeof(rep));
                        rep.Version=RCD_AUDIO_BRIDGE_VERSION;
                        rep.Target=target;
                        rep.Sequence=msg.Sequence;
                        rep.AudioStatus=RCD_AUDIO_ST_IDLE;
                        rep.CurrentLba=msg.CurrentLba;
                        RcdAudioBridgeIoctl(h,IOCTL_RCD_AUDIO_REPORT,&rep,0);
                    } else if (msg.Command==RCD_AUDIO_CMD_PAUSE) {
                        RcdPlayerPause();
                        RcdWorkPlayerSnapshot("TRANSPORT_PAUSE",target,activeSeq,
                                              RCD_AUDIO_ST_PAUSED);
                    } else if (msg.Command==RCD_AUDIO_CMD_RESUME) {
                        RcdPlayerResume();
                        RcdWorkPlayerSnapshot("TRANSPORT_RESUME",target,activeSeq,
                                              RCD_AUDIO_ST_PLAYING);
                    }
                }
            }
            if (target==activeTarget && lastVolSeq[target]!=msg.VolumeSequence) {
                lastVolSeq[target]=msg.VolumeSequence;
                RcdPlayerSetAudioPorts(msg.AudioChannel,msg.AudioVolume);
            }
            if (target==activeTarget && !msg.MediaPresent) {
                RcdWorkPlayerSnapshot("MEDIA_GONE",target,activeSeq,RCD_AUDIO_ST_IDLE);
                RcdPlayerShutdown();
                retainedTarget=RCD_D19_NO_TARGET;
                activeTarget=RCD_D19_NO_TARGET;
                activeStartLba=activeEndLba=0;
            }
            /* D21: STOP retains the device, but unmount of that same
             * drive must release it even if no track is currently active.
             * Do not close another drive's currently playing device. */
            if (!msg.MediaPresent && activeTarget==RCD_D19_NO_TARGET &&
                target==retainedTarget) {
                RcdPlayerShutdown();
                retainedTarget=RCD_D19_NO_TARGET;
                RcdWorkEvent("D21_DEVICE_RELEASED_MEDIA_GONE");
            }
        }
        /* DEV9: DEV8 fixed AOE2 AVI audio when mounting an audio-capable
         * disc without first opening DirectSound. CDmax PLAY still opens
         * it on demand, but D21 retains the device after STOP/END, which
         * caused the same AOE2 silence when CDmax was used first.
         * On Win98/ME release the stopped buffer after a short grace
         * period; rapid track transitions reuse it, PAUSE keeps it, and
         * Win95 preserves its tested D21/D22 full-screen DOS behavior.
         * This timer is local to AUDIOWORKER: no SCSI or driver changes. */
        now=GetTickCount();
        if (!isWin95 && activeTarget==RCD_D19_NO_TARGET &&
            retainedTarget!=RCD_D19_NO_TARGET) {
            if (!retainedIdleArmed) {
                retainedIdleSince=now;
                retainedIdleArmed=1;
            } else if (now-retainedIdleSince>=RCD_D9_DS_IDLE_RELEASE_MS) {
                RcdPlayerShutdown();
                retainedTarget=RCD_D19_NO_TARGET;
                retainedIdleArmed=0;
            }
        } else {
            retainedIdleArmed=0;
        }
        /* Cached media state only drives the idle-exit decision. Never use it
         * for transport. It is updated independently for each polled target. */
        now=GetTickCount();
        anyMedia=(presentMask!=0 || activeTarget!=RCD_D19_NO_TARGET);
        if (anyMedia) emptySince=now;
        if (!anyMedia && activeTarget==RCD_D19_NO_TARGET &&
            now-emptySince>10000UL)
            break;
#if RCD_RELEASE_BUILD
        Sleep(20);
#else
        {
            DWORD sleepTick=GetTickCount(),slept;
            Sleep(20);
            slept=GetTickCount()-sleepTick;
            ++gRcdWorkIo.SleepCalls;
            gRcdWorkIo.SleepTotalMs+=slept;
            if (slept>gRcdWorkIo.SleepMaxMs) gRcdWorkIo.SleepMaxMs=slept;
        }
#endif
    }
finished:
    if (activeTarget!=RCD_D19_NO_TARGET)
        RcdWorkPlayerSnapshot("WORKER_EXIT_ACTIVE",activeTarget,activeSeq,
                               RCD_AUDIO_ST_IDLE);
    RcdPlayerShutdown();
    if (unitsEvent) CloseHandle(unitsEvent);
    RcdAudioReleaseOwner(h,mutex);
    return 0;
}

#include "CONTROL\NT_CLIENT.H"

#if !RCD_RELEASE_BUILD
#include "DIAG/SUBMETA.C"
#include "DIAG/SUBSCAN.C"
#include "DIAG/MDXCOMPARE.C"
#endif

static int CmdAudioCD(DWORD ntVersion, const RCD_CLI_REQUEST *cli)
{
    DWORD ordinal, letter, type;

    if (cli->Action && RcdCliEqual(cli->Action,"status")) {
        if (!RcdCdaReadDefault(&ordinal,&type,0,NULL) ||
            !RcdCdaLetterForOrdinal(ordinal,&letter)) {
            puts("CD Audio default drive is not configured or unavailable.");
            return 2;
        }
        printf("CD Audio default drive: %c:\n", (int)('A'+letter));
        return 0;
    }

    letter = (DWORD)cli->Letter;
    if (letter >= 26 ||
        !RcdCdaSelectLetter(letter,ntVersion == 4)) {
        printf("Cannot set CD Audio default drive to %c:. Check that it is an available CD-ROM drive.\n",
               (int)('A'+letter));
        return 2;
    }

    printf("CD Audio default drive set to %c:.\n", (int)('A'+letter));
    if (RcdTraySaveStartupAudioLetter(letter)!=ERROR_SUCCESS)
        puts("WARNING: Audio CD selection changed, but startup preference could not be saved.");
    return 0;
}

static void Usage(DWORD ntVersion)
{
#if !RCD_RELEASE_BUILD
    puts("  RETROCD SUBMETA <image.mds|image.mdf|image.mdx|image.ccd>");
    puts("  RETROCD SUBSCAN <directory>  (recursive; automatic SUB_SCAN.LOG)");
    puts("  RETROCD MDXCOMPARE <audio.mdx> <original.img>");
    puts("  RETROCD QSTATUS | QCLEAR (requires matching diagnostic drivers)");
#endif
    puts(ntVersion ? "RetroCD " RCD_VERSION_STRING " - CD-ROM emulator for Windows NT 4.0" :
                     "RetroCD " RCD_VERSION_STRING " - CD-ROM emulator for Windows 95/98/ME");
    puts("Usage:");
    puts("  RETROCD ADD     | -a [drive:]");
    puts("  RETROCD REMOVE  | -r [drive:]");
    puts("  RETROCD MOUNT   | -m [drive:] <image>");
    puts("  RETROCD UNMOUNT | UMOUNT | -u [drive:]");
    puts("  RETROCD AUTORUN AUTO | SCAN | STATUS");
    puts("  RETROCD AUTORUN OFF | ON [drive:]");
    puts("  RETROCD AUDIOCD <drive:> | STATUS");
    puts("  RETROCD STATUS");
    puts("  RETROCD HELP    | -h");
    puts("REMOVE/-r without a drive removes the last (highest-letter) RetroCD drive.");
    puts("MOUNT without a drive uses the first RetroCD drive.");
    puts("UNMOUNT without a drive argument removes the first mounted image.");
    puts("ADD without a drive argument uses the first free letter from E: upward.");
    puts("MOUNT supports ISO, CUE/BIN, CCD/IMG, MDS/MDF, MDX and NRG.");
    if (ntVersion)
        puts("NT4 supports up to 4 drives.");
    else
        puts("Use matching RetroCD " RCD_VERSION_STRING " Win98/Win95 bus drivers.");
}

int main(int argc, char **argv)
{
    HANDLE h;
    int rc;
    DWORD letter;
    int haveLetter, parsed;
    RCD_CLI_REQUEST cli;
    DWORD ntVersion = RcdNtMajorVersion();
    const char *guiLog;
    int guiCommand;

    /* NT tray children are detached and inherit no GUI handles. Reopen
     * stdout ourselves, before any command or driver access. Use the same
     * CLI dispatcher and exit codes as a command typed in CMD. */
    if (ntVersion == 4) {
        guiCommand = RcdGuiStripLog(&argc, argv, &guiLog);
        if (guiCommand < 0) return 1;
        if (guiCommand && (!freopen(guiLog, "w", stdout) ||
                           _dup2(_fileno(stdout), 2) == -1)) return 1;
    }

    if (argc < 2) {
        Usage(ntVersion);
        return 1;
    }

    /* Validate before privilege, pool initialization or device open. */
    parsed = RcdCliParse(argc,argv,&cli);
    if (parsed == RCD_CLI_DRIVE) {
        puts("Invalid drive. Use E:..Z:.");
        return 1;
    }
    if (parsed == RCD_CLI_SYNTAX) {
        puts("Invalid command or arguments. Use RETROCD HELP.");
        return 1;
    }
    if (cli.Command == RCD_CLI_HELP) {
        Usage(ntVersion);
        return 0;
    }
    if (cli.Command == RCD_CLI_AUDIOCD) {
        if (ntVersion && ntVersion != 4) {
            puts("The RetroCD NT backend targets Windows NT 4.0.");
            return 2;
        }
        return CmdAudioCD(ntVersion,&cli);
    }

#if !RCD_RELEASE_BUILD
    /* Offline metadata inspection needs no virtual CD device at all. */
    if (_stricmp(argv[1],"mdxcompare")==0) {
        if(argc==4)return CmdMdxCompare(argv[2],argv[3]);
        puts("Usage: RETROCD MDXCOMPARE <audio.mdx> <original.img>");
        return 1;
    }
    if (_stricmp(argv[1],"subscan")==0) {
        if(argc==3)return CmdSubScan(argv[2]);
        puts("Usage: RETROCD SUBSCAN <directory>");
        return 1;
    }
    if (_stricmp(argv[1],"submeta")==0) {
        if(argc==3)return CmdSubMeta(argv[2]);
        puts("Usage: RETROCD SUBMETA <image.mds|image.mdf|image.mdx|image.ccd>");
        return 1;
    }
    if (_stricmp(argv[1],"mdxmeta")==0) {
        if (argc==3) return CmdMdxMeta(argv[2],0,0);
        if (argc==4) {
            char *end;
            unsigned long lba;
            if (!argv[3][0] || argv[3][0]=='-' || argv[3][0]=='+') {
                puts("MDXMETA: LBA must be an unsigned decimal integer.");
                return 1;
            }
            lba=strtoul(argv[3],&end,10);
            if (*end || lba>0x7fffffffUL) {
                puts("MDXMETA: invalid LBA.");
                return 1;
            }
            return CmdMdxMeta(argv[2],1,(RCD_MDX_U32)lba);
        }
        puts("Usage: RETROCD MDXMETA <image.mdx> [LBA]");
        return 1;
    }
    if (_stricmp(argv[1],"mdxmarks")==0) {
        if (argc==3 || argc==4)
            return CmdMdxMarks(argv[2],argc==4?argv[3]:NULL);
        puts("Usage: RETROCD MDXMARKS <image.mdx> [original.img]");
        return 1;
    }
    if (_stricmp(argv[1],"nrgmeta")==0) {
        if (argc==3) return RcdNrgMeta(argv[2]);
        puts("Usage: RETROCD NRGMETA <image.nrg>");
        return 1;
    }

#endif

    if (parsed == RCD_CLI_INTERNAL &&
        !RcdCliInternalAllowed(argc,argv,ntVersion!=0,!RCD_RELEASE_BUILD)) {
        puts("Invalid command or arguments. Use RETROCD HELP.");
        return 1;
    }

    if (ntVersion) {
        if (ntVersion != 4) {
            puts("The RetroCD NT backend targets Windows NT 4.0.");
            return 2;
        }
        if(!_stricmp(argv[1],"audioworker") && argc==2){
            if(!RcdNtEnableLoadPrivilege()){
                puts("RetroCD NT requires SeLoadDriverPrivilege (Administrator).");return 2;
            }
            h=CreateFileA(RCD04_WIN32,GENERIC_READ|GENERIC_WRITE,
                FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
            if(h==INVALID_HANDLE_VALUE){PrintWinError("open RetroCD NT control");return 2;}
            gRcdNtAudioWorker=1;return RcdAudioWorker(h);
        }
        return RcdNtRunCli(argc, argv, &cli);
    }

    h = OpenRetroCD();
    if (h == INVALID_HANDLE_VALUE) {
        PrintWinError("open RetroCD control device");
        return 2;
    }

    rc = 1;
    letter = (DWORD)cli.Letter;
    haveLetter = letter != RCD_LETTER_AUTO;

    if (_stricmp(argv[1], "audioworker") == 0 && argc == 2) {
        return RcdAudioWorker(h);

#if !RCD_RELEASE_BUILD
    } else if (_stricmp(argv[1], "audiolog") == 0 && argc == 2) {
        rc = CmdAudioLog(h);

    } else if (_stricmp(argv[1], "audioclear") == 0 && argc == 2) {
        rc = CmdAudioClear(h);

    } else if (_stricmp(argv[1], "sublog") == 0 && argc == 2) {
        rc = CmdSubLog(h);

    } else if (_stricmp(argv[1], "subclear") == 0 && argc == 2) {
        rc = CmdSubClear(h);

#endif
    } else if (cli.Command == RCD_CLI_STATUS) {
        rc = CmdStatus(h);

#if !RCD_RELEASE_BUILD
    } else if (_stricmp(argv[1], "qstatus") == 0 && argc == 2) {
        rc = CmdQStatus(h);

    } else if (_stricmp(argv[1], "qclear") == 0 && argc == 2) {
        rc = CmdQClear(h);

    } else if (_stricmp(argv[1], "perfclear") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCcdPerf(h, IOCTL_RCD_CCD_PERF_CLEAR, argc, argv);

    } else if (_stricmp(argv[1], "perfstatus") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCcdPerf(h, IOCTL_RCD_CCD_PERF_STATUS, argc, argv);

    } else if (_stricmp(argv[1], "perfstop") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCcdPerf(h, IOCTL_RCD_CCD_PERF_STOP, argc, argv);

    } else if (_stricmp(argv[1], "cpuclear") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCpuPerf(h, IOCTL_RCD_CPU_CLEAR, argc, argv);

    } else if (_stricmp(argv[1], "cpustatus") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCpuPerf(h, IOCTL_RCD_CPU_STATUS, argc, argv);

    } else if (_stricmp(argv[1], "cpustop") == 0 &&
               (argc == 2 || argc == 3)) {
        rc = CmdCpuPerf(h, IOCTL_RCD_CPU_STOP, argc, argv);

    } else if (_stricmp(argv[1], "sciclear") == 0 && argc == 2) {
        rc = CmdSciClear(h, IOCTL_RCD_SCSI_ARM);

    } else if (_stricmp(argv[1], "scistatus") == 0 && argc == 2) {
        rc = CmdSciStatus(h);

    } else if (_stricmp(argv[1], "scitrace") == 0 && argc == 2) {
        rc = CmdSciTrace(h);

    } else if (_stricmp(argv[1], "scistop") == 0 && argc == 2) {
        rc = CmdSciClear(h, IOCTL_RCD_SCSI_STOP);

#endif
    } else if (cli.Command == RCD_CLI_AUTORUN) {
        rc = CmdAutoRun(h, cli.Action, haveLetter, letter);
    } else if (cli.Command == RCD_CLI_ADD) {
        rc = CmdAdd(h, haveLetter, letter);
    } else if (cli.Command == RCD_CLI_REMOVE) {
        rc = CmdRemove(h, haveLetter, letter);
    } else if (cli.Command == RCD_CLI_MOUNT) {
        rc = CmdMount(h, haveLetter, letter, cli.Image);
    } else if (cli.Command == RCD_CLI_UNMOUNT) {
        rc = CmdUnmount(h, haveLetter, letter);
    } else {
        Usage(ntVersion);
    }

    /* Notify an already running worker only after a successful mutation.
     * New workers perform their own initial unit-table scan. */
    if (rc==0 && RcdCliMutatesMedia(cli.Command))
        RcdD24NotifyUnitsChanged();
    CloseHandle(h);
    if (rc == 0 && gRcdMountedHasAudio && cli.Command == RCD_CLI_MOUNT)
        RcdPostMountDelay98();
    return rc;
}

/* C89 core is linked into this one-object legacy 98DDK console build.
 * Keep BUILD.BAT untouched and retain its single RETROCD.OBJ compile path. */
#include "FORMATS\MDX\IMAGE.C"
#include "FORMATS\MDX\MOUNT_PACKET.C"
#if !RCD_RELEASE_BUILD
#define RCD_MDX_ENABLE_AUDIO_DIAG 1
#endif
#include "FORMATS\MDX\MULTITRACK.C"
#if !RCD_RELEASE_BUILD
#undef RCD_MDX_ENABLE_AUDIO_DIAG
#endif
#include "FORMATS\MDX\MULTITRACK_MOUNT.C"
#include "FORMATS\MDX\AUDIO_CACHE.C"
#include "FORMATS\MDX\AUDIO_FRAMES.C"
#include "FORMATS\MDX\CRYPTO.C"
#include "FORMATS\MDX\INFLATE.C"
#define RCD_PUFF_FAST_TABLE 1
/* Stage 8: accelerate only user-mode CDDA inflation.  Win95/98 kernel
 * readers continue to use their already tested DEFLATE implementation. */
#define RCD_PUFF_AUDIO_FAST_COPY 1
#include "THIRD_PARTY/PUFF.C"
#undef RCD_PUFF_AUDIO_FAST_COPY
#undef RCD_PUFF_FAST_TABLE
/* Stage 9 self-contained user-mode zlib core.  This includes no external
 * runtime dependency; RCDPLAYER.OBJ calls the small wrapper above it. */
/* 0.78 retains the portable MDX match-copy optimization for compressed
 * CDDA. The kernel reader and ISO/CUE/MDS paths are unchanged. */
#define RCD_MDX_077_MEMCPY_MATCH 1
#include "FORMATS\MDX\FAST_INFLATE.C"
#undef RCD_MDX_077_MEMCPY_MATCH
#include "THIRD_PARTY/aes.c"
#include "THIRD_PARTY/ripemd-160.c"
