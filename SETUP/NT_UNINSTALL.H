#ifndef RCD_NT_UNINSTALL_H
#define RCD_NT_UNINSTALL_H

#include "NT_SETUP.H"

typedef SC_HANDLE (WINAPI *RCD_NT_OPEN_SERVICE)(SC_HANDLE, LPCSTR, DWORD);
typedef BOOL (WINAPI *RCD_NT_CHANGE_SERVICE)(
    SC_HANDLE, DWORD, DWORD, DWORD, LPCSTR, LPCSTR, LPDWORD, LPCSTR,
    LPCSTR, LPCSTR, LPCSTR);
typedef BOOL (WINAPI *RCD_NT_MOVE_FILE)(LPCSTR, LPCSTR, DWORD);

static int RcdNtServiceDisabledOrAbsent(const char *name, int allowDisabled)
{
    char path[80];
    HKEY key;
    LONG result;
    DWORD start, type, size = sizeof(start);

    sprintf(path, "%s%s", RCD_NT_SERVICE_ROOT, name);
    result = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);
    if (RcdNtSetupMissing((DWORD)result)) return 1;
    if (result != ERROR_SUCCESS) return 0;
    result = RegQueryValueExA(key, "Start", NULL, &type, (LPBYTE)&start, &size);
    RegCloseKey(key);
    return allowDisabled && result == ERROR_SUCCESS && type == REG_DWORD &&
           size == sizeof(start) && start == SERVICE_DISABLED;
}

/* Never schedule a directory or a path whose state cannot be verified. */
static int RcdNtScheduleFile(RCD_NT_MOVE_FILE move, const char *path)
{
    DWORD attr, error;
    attr = GetFileAttributesA(path);
    if (attr == 0xFFFFFFFFUL) {
        error = GetLastError();
        if (RcdNtSetupMissing(error)) return 1;
    } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        error = ERROR_DIRECTORY;
    } else {
        if (move(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT)) return 1;
        error = GetLastError();
        if (RcdNtSetupMissing(error)) return 1;
    }
    printf("Cannot schedule removal of %s (error %lu).\n", path, error);
    return 0;
}

/* Return -1 before file scheduling, 0 for partial cleanup, 1 for success. */
static int RcdNtRemoveDrivers(char paths[RCD_NT_DRIVER_COUNT][MAX_PATH])
{
    static const char *const names[] = { RCD_NT_BOOT_SERVICE, RCD_NT_CTL_SERVICE, RCD_NT_BUS_SERVICE };
    SC_HANDLE services[sizeof(names) / sizeof(names[0])];
    RCD_NT_SCM scm;
    RCD_NT_OPEN_SERVICE open;
    RCD_NT_CHANGE_SERVICE change;
    RCD_NT_MOVE_FILE move;
    HMODULE kernel;
    DWORD error;
    char bootPath[MAX_PATH];
    unsigned i;
    int ok = -1;

    error = RcdNtOpenScm(&scm, SC_MANAGER_CONNECT);
    if (error != ERROR_SUCCESS) {
        printf("Cannot open the Service Control Manager (error %lu).\n", error);
        return -1;
    }

    ZeroMemory(services, sizeof(services));
    open = (RCD_NT_OPEN_SERVICE)GetProcAddress(scm.Advapi, "OpenServiceA");
    change = (RCD_NT_CHANGE_SERVICE)GetProcAddress(scm.Advapi, "ChangeServiceConfigA");
    kernel = GetModuleHandleA("KERNEL32.DLL");
    move = kernel ? (RCD_NT_MOVE_FILE)GetProcAddress(kernel, "MoveFileExA") : NULL;
    if (!open || !change || !move) {
        puts("NT driver removal APIs are unavailable.");
        goto close;
    }

    error = RcdNtBootPath(bootPath);
    if (error != ERROR_SUCCESS) {
        printf("Cannot resolve NT boot helper path (error %lu).\n", error);
        goto close;
    }
    /* Acquire all applicable handles before modifying any Start value. */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        services[i] = open(scm.Handle, names[i], SERVICE_CHANGE_CONFIG | DELETE);
        if (services[i]) continue;
        error = GetLastError();
        if ((error == ERROR_SERVICE_DOES_NOT_EXIST &&
             RcdNtServiceDisabledOrAbsent(names[i], 0)) ||
            (error == ERROR_SERVICE_MARKED_FOR_DELETE &&
             RcdNtServiceDisabledOrAbsent(names[i], 1)))
            continue;
        printf("Cannot open %s (error %lu).\n", names[i], error);
        goto close;
    }
    /* Disable boot, control, and bus in the original order before scheduling
     * any imported SYS. A partial disable must be retried, not rolled back
     * blindly or followed by deletion of files. */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!services[i]) continue;
        if (change(services[i], SERVICE_NO_CHANGE, SERVICE_DISABLED,
                   SERVICE_NO_CHANGE, NULL, NULL, NULL, NULL, NULL, NULL, NULL))
            continue;
        error = GetLastError();
        if (error == ERROR_SERVICE_MARKED_FOR_DELETE &&
            RcdNtServiceDisabledOrAbsent(names[i], 1))
            continue;
        printf("Cannot disable %s (error %lu). No files scheduled; retry uninstall.\n",
               names[i], error);
        goto close;
    }

    ok = 1;
    /* The miniport and its worker have boot-to-shutdown lifetime. */
    for (i = 0; i < RCD_NT_DRIVER_COUNT; ++i) {
        if (!RcdNtScheduleFile(move, paths[i])) ok = 0;
    }
    if (!RcdNtScheduleFile(move, bootPath)) ok = 0;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (services[i] && !scm.Delete(services[i])) {
            error = GetLastError();
            if (error != ERROR_SERVICE_MARKED_FOR_DELETE) {
                printf("Cannot remove %s (error %lu).\n", names[i], error);
                ok = 0;
            }
        }
    }

close:
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (services[i]) scm.Close(services[i]);
    }
    scm.Close(scm.Handle);
    return ok;
}

/* NT preserves ordinary tray preferences (language/image directory).
 * Only check settings that this uninstaller is responsible for clearing. */
static int RcdNtStartupPresence(void)
{
    int machine, user, gui, prefs, readable;
    DWORD owned;
    machine = RcdCheckNamedValue(HKEY_LOCAL_MACHINE, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME);
    user = RcdCheckNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_RUN_NAME);
    gui = RcdCheckNamedValue(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, RCD_TRAY_GUI_RUN_NAME);
    prefs = RcdCheckNamedValue(HKEY_LOCAL_MACHINE, RCD_TRAY_KEY, RCD_TRAY_PREFS);
    readable = RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL, &owned, NULL);
    if (readable && owned)
        RcdUninstallDetail("  REMAINS: RetroCD-owned AutoRun bits.\n");
    if (machine < 0 || user < 0 || gui < 0 || prefs < 0 || !readable) {
        puts("WARNING: cannot fully inspect RetroCD startup/AutoRun settings.");
        return -1;
    }
    return machine || user || gui || prefs || owned ? 1 : 0;
}

static int RcdNtUninstall(int check)
{
    char paths[RCD_NT_DRIVER_COUNT][MAX_PATH];
    DWORD error;
    HANDLE mutex = NULL;
    int presence, startup, result = 1;

    if (check) {
        gRcdUninstallEndState = RCD_UNINSTALL_CHECK;
        gRcdUninstallVerbose = 1;
    }

    if (!check) {
        mutex = RcdNtLockSetup();
        if (!mutex) {
            puts("Unable to acquire the RetroCD setup lock.");
            return PauseAndReturn(1);
        }
    }
    error = RcdNtDriverPaths(paths);
    if (error != ERROR_SUCCESS) {
        printf("Cannot resolve NT driver directory (error %lu).\n", error);
        goto done;
    }
    presence = RcdNtSetupPresence(paths, check || gRcdUninstallVerbose);
    startup = RcdNtStartupPresence();
    if (check) {
        if (!presence && !startup) {
            puts("No RetroCD NT services, driver files, control device or startup/AutoRun remnants remain.");
            result = 0;
        }
    } else if (!presence && !startup) {
        gRcdUninstallEndState = RCD_UNINSTALL_NOT_INSTALLED;
        puts("RetroCD NT is not installed.");
        result = 0;
    } else if (presence >= 0 && startup >= 0) {
        if (!ConfirmUninstall()) {
            gRcdUninstallEndState = RCD_UNINSTALL_CANCELLED;
            puts("Uninstall cancelled. No changes were made.");
            result = 0;
        } else {
            int removed;
            if (!RcdRestoreOwnedAutoRun()) goto done;
            /* Retry registry-only cleanup without touching the SCM. */
            removed = presence ? RcdNtRemoveDrivers(paths) : 1;
            if (removed >= 0) {
                result = removed ? 0 : 1;
                if(!RcdDeleteNamedValue(HKEY_LOCAL_MACHINE,RCD_TRAY_RUN_KEY,RCD_TRAY_RUN_NAME)){
                    puts("WARNING: could not clear RetroCD startup Run entry.");
                    result=1;
                }
                if(!RcdDeleteNamedValue(HKEY_CURRENT_USER,RCD_TRAY_RUN_KEY,RCD_TRAY_RUN_NAME)){
                    puts("WARNING: could not clear user startup Run entry.");
                    result=1;
                }
                if(!RcdDeleteNamedValue(HKEY_CURRENT_USER,RCD_TRAY_RUN_KEY,RCD_TRAY_GUI_RUN_NAME)){
                    puts("WARNING: could not clear GUI startup entry.");
                    result=1;
                }
                if(!RcdDeleteNamedValue(HKEY_LOCAL_MACHINE,RCD_TRAY_KEY,RCD_TRAY_PREFS)){
                    puts("WARNING: could not clear RetroCD startup preferences.");
                    result=1;
                }
                gRcdUninstallEndState = RCD_UNINSTALL_COMPLETED;
                gRestartRequired = 1;
                if (result) ++gWarnings;
                puts("Restart Windows, then use Uninstall.exe /CHECK to verify removal.");
            }
        }
    }

done:
    if (mutex) RcdNtUnlockSetup(mutex);
    return PauseAndReturn(result);
}

#endif

