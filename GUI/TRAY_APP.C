/*
 * RetroCD tray application for Win95/98/ME and NT4.
 * The unit table is read directly. Media and drive changes still go through
 * RetroCD.exe so both entry points share the OS-specific command backend.
 */
#define WINVER 0x0400
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <winreg.h>
#include "../GENERAL/RCD_VERSION.H"
#include "..\GENERAL\AUTORUN_REGISTRY.H"
#include "..\GENERAL\CDDA_REGISTRY.H"
#include "..\GENERAL\TRAY_STARTUP.H"
#include "..\GENERAL\RCD_UNIT_ABI.H"
#include "..\GENERAL\RCDDISC.H"
#include "TRAY_COMMANDS.H"
#include "TRAY_LOCALE.H"
#include "COMMAND_RESULT.H"
#include "TRAY_ICON.H"
#include "TRAY_MENU_PIXELS.H"

/* Win95 shell and common dialogs read the original 32-bit layouts. */
#define RCD_NOTIFYICONDATA_V1_SIZE 88
#define RCD_OPENFILENAME_V4_SIZE 76
#define WM_TRAY (WM_APP + 1)
#define WM_RESTORE_DRIVES (WM_APP + 2)
#define TRAY_ICON_ID 101
#define COMMAND_TIMER 1
#define ACTIVITY_TIMER 2
#define ANIMATION_TIMER 3
#define MOUNTED_POLL_MS 350
#define EMPTY_POLL_MS 1200
#define SPIN_HOLD_MS 750
#define FIRST_LETTER 4
#define LETTER_COUNT 26
#define VOLUME_LABEL_CHARS 24
#define INSTANCE_NAME "RetroCDGui"
#define TRAY_LANGUAGE_CODES "EN, RU, PL, DE, FR"
#define DRIVER_KEY "Enum\\Root\\RCDBUS"
#define IDC_ABOUT_COLLECTION 201
#define IDC_ABOUT_DESIGN 202
#define IDC_ABOUT_ICON 203
#define IDC_ABOUT_DEVELOPMENT 204
#define IDC_ABOUT_DESIGN_LABEL 205
#define ABOUT_ICON_SIZE 64
#define ABOUT_TIMER 1
#define ABOUT_FRAME_COUNT 20
#define ABOUT_ART_ID 101
#define APP_ICON_ID 1

typedef struct {
    HANDLE Process;
    HANDLE Log;
    char LogPath[MAX_PATH];
    UINT Action;
    DWORD Letter;
} GUI_COMMAND;

typedef struct {
    HICON StaticIcon;
    HICON Frames[ABOUT_FRAME_COUNT];
    unsigned FrameCount;
} ABOUT_INFO;

typedef struct {
    BOOL Mounted;
    DWORD ReadCount;
    DWORD AudioLba;
} DRIVE_ACTIVITY;

static HICON trayIcons[RCD_ICON_FRAMES];
static HICON menuIcons[RCD_MENU_ICON_COUNT];
static HICON disabledMenuIcons[RCD_MENU_ICON_COUNT];
typedef enum {
    TRAY_STILL,
    TRAY_MOUNTING,
    TRAY_WAITING_FOR_MOUNT,
    TRAY_UNMOUNTING,
    TRAY_READING
} TRAY_ANIMATION;

static unsigned trayFrame;
static TRAY_ANIMATION trayAnimation;
static BOOL trayHasMedia;
static BOOL trayReadSeen;
static DWORD activityPeriod;
static DWORD lastActivity;
static DRIVE_ACTIVITY driveActivity[RCD_MAX_UNITS];
static UINT taskbarCreated;
static BOOL legacyWindows;
static BOOL nt4Windows;
static BOOL ntPrivilege;
static DWORD ntOccupied;
static DWORD menuLanguage;
static BOOL driverReady;
static BOOL driverInstalled;
static DWORD logicalDrives;
static DWORD freeLetters;
static RCD_UNIT_TABLE units;
static GUI_COMMAND command;
static BOOL removeConfirming;
static char cliPath[MAX_PATH];
static char lastImageDirectory[MAX_PATH];
static STARTUP_DRIVES startupDrives;
static DWORD pendingRestore;

/* Keep the executable independent of a compiler runtime. */
static void ClearMemory(void *buffer, unsigned size)
{
    volatile unsigned char *byte = (volatile unsigned char *)buffer;

    while (size--)
        *byte++ = 0;
}

#include "../CONTROL/NT_PRIVILEGE.H"
#include "NT_UNIT_TABLE.H"

#include "../GENERAL/GUI_COMMAND_LINE.H"
#include "CLI_PROCESS.H"

/* Supported translated templates: %% / %s / %lu / %c.
 * Never writes a partial result on failure. */
static BOOL RcdGuiFormat(char *out, DWORD capacity, const char *fmt,
                         const char *text, DWORD number)
{
    char digits[16];
    DWORD position = 0;
    const char *part;
    char c;
    if (!out || !fmt || !capacity) return FALSE;
    out[0] = 0;
    while (*fmt) {
        if (*fmt != '%') {
            if (position + 1 >= capacity) goto Fail;
            out[position++] = *fmt++;
            continue;
        }
        ++fmt;
        if (*fmt == '%') {
            if (position + 1 >= capacity) goto Fail;
            out[position++] = '%';
            ++fmt;
            continue;
        }
        if (*fmt == 's') {
            part = text ? text : "";
            ++fmt;
        } else if (*fmt == 'l' && fmt[1] == 'u') {
            wsprintfA(digits, "%lu", (unsigned long)number);
            part = digits;
            fmt += 2;
        } else if (*fmt == 'c') {
            c = (char)number;
            if (position + 1 >= capacity) goto Fail;
            out[position++] = c;
            ++fmt;
            continue;
        } else
            goto Fail;
        while (*part) {
            if (position + 1 >= capacity) goto Fail;
            out[position++] = *part++;
        }
    }
    out[position] = 0;
    return TRUE;
Fail:
    out[0] = 0;
    return FALSE;
}

static DWORD DisplayLetter(const RCD_UNIT_INFO *unit)
{
    return unit->ActualLetter < LETTER_COUNT ? unit->ActualLetter : unit->DesiredLetter;
}

static const RCD_UNIT_INFO *FindDrive(DWORD letter)
{
    const RCD_UNIT_INFO *pending;
    const RCD_UNIT_INFO *unit;
    DWORD i;

    if (!driverReady)
        return NULL;
    pending = NULL;
    for (i = 0; i < RCD_MAX_UNITS; ++i) {
        unit = &units.Units[i];
        if (!unit->Active)
            continue;
        if (unit->ActualLetter == letter)
            return unit;
        if (!pending && unit->ActualLetter >= LETTER_COUNT && unit->DesiredLetter == letter)
            pending = unit;
    }
    return pending;
}

static BOOL UsableDrive(const RCD_UNIT_INFO *unit)
{
    DWORD letter;
    char root[] = "E:\\";

    if (!unit)
        return FALSE;
    letter = DisplayLetter(unit);
    if (letter < FIRST_LETTER || letter >= LETTER_COUNT || !(logicalDrives & (1UL << letter)))
        return FALSE;
    if (unit->ActualLetter < LETTER_COUNT)
        return TRUE;

    /* Like ADD, accept a CD-ROM letter before IOS reports it in the unit table. */
    root[0] = (char)('A' + letter);
    return FindDrive(letter) == unit && GetDriveTypeA(root) == DRIVE_CDROM;
}

static BOOL CanAddDrive(void)
{
    return !command.Process && driverReady && units.ActiveUnits < (nt4Windows ? RCD04_SLOT_COUNT : RCD_MAX_UNITS);
}

static BOOL HasDriverRegistration(void)
{
    HKEY key;
    char instanceName[32];
    DWORD size;
    LONG result;

    if (nt4Windows) {
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE,
                         "SYSTEM\\CurrentControlSet\\Services\\RcdNtCtl", 0,
                         KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
            return FALSE;
        RegCloseKey(key);
        return TRUE;
    }
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, DRIVER_KEY, 0, KEY_ENUMERATE_SUB_KEYS,
                      &key) != ERROR_SUCCESS)
        return FALSE;
    size = sizeof(instanceName);
    result = RegEnumKeyExA(key, 0, instanceName, &size, NULL, NULL, NULL, NULL);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

static HANDLE OpenControlDevice(void)
{
    return CreateFileA("\\\\.\\RetroCDDiag", GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_EXISTING, 0, NULL);
}

static BOOL QueryUnits(HANDLE device, RCD_UNIT_TABLE *table)
{
    DWORD size;

    return DeviceIoControl(device, IOCTL_RCD_UNIT_TABLE, NULL, 0,
                           table, sizeof(*table), &size, NULL) && size == sizeof(*table);
}

static BOOL ReadUnits(void)
{
    HANDLE device;
    BOOL ok;

    ClearMemory(&units, sizeof(units));
    if (nt4Windows)
        return ntPrivilege && RcdGuiNtReadUnits(&units, &ntOccupied);
    if (!legacyWindows)
        return FALSE;
    device = OpenControlDevice();
    if (device == INVALID_HANDLE_VALUE)
        return FALSE;
    ok = QueryUnits(device, &units);
    CloseHandle(device);
    return ok;
}

/* -1: volume query failed; 0: no volume label; 1: label available. */
static int ReadVolumeLabel(DWORD letter, char *label)
{
    char root[] = "E:\\";
    char volume[MAX_PATH + 1];
    const char *part;
    const char *end;
    const char *cut;
    const char *next;
    UINT errorMode;
    unsigned chars;
    BOOL ok;
    BOOL truncated;

    root[0] = (char)('A' + letter);
    errorMode = SetErrorMode(SEM_FAILCRITICALERRORS);
    ok = GetVolumeInformationA(root, volume, sizeof(volume), NULL, NULL, NULL, NULL, 0);
    SetErrorMode(errorMode);
    if (!ok)
        return -1;
    if (!volume[0])
        return 0;

    /* Leave three characters for the ellipsis without splitting a DBCS character. */
    cut = volume;
    for (end = volume, chars = 0; *end && chars < VOLUME_LABEL_CHARS; ++chars) {
        if (chars == VOLUME_LABEL_CHARS - 3)
            cut = end;
        end = CharNextA(end);
    }
    truncated = *end != 0;
    if (truncated)
        end = cut;

    for (part = volume; part < end; ) {
        next = CharNextA(part);
        if (next == part + 1 && *part == '&')
            *label++ = '&';
        do {
            *label++ = (unsigned char)*part < ' ' ? ' ' : *part;
        } while (++part < next);
    }
    lstrcpyA(label, truncated ? "..." : "");
    return TRUE;
}

static void AppendImageExtension(const WCHAR *path, char *label)
{
    static const char extensions[][4] = { "ISO", "CCD", "CUE", "MDS", "MDX", "NRG" };
    const WCHAR *dot;
    unsigned i, j;
    WCHAR ch;
    char ext[4];

    dot = NULL;
    for (i = 0; i < RCD_MAX_PATH && path[i]; ++i) {
        if (path[i] == '\\' || path[i] == '/')
            dot = NULL;
        else if (path[i] == '.')
            dot = path + i;
    }
    if (!dot || i == RCD_MAX_PATH || path + i - dot != 4)
        return;
    for (j = 0; j < 3; ++j) {
        ch = dot[j + 1];
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        if (ch < 'A' || ch > 'Z')
            return;
        ext[j] = (char)ch;
    }
    ext[3] = 0;
    for (j = 0; j < sizeof(extensions) / sizeof(extensions[0]); ++j) {
        if (lstrcmpA(ext, extensions[j]) == 0) {
            wsprintfA(label + lstrlenA(label), " [%s]", extensions[j]);
            return;
        }
    }
}

static void DriveLabel(const RCD_UNIT_INFO *unit, char *label)
{
    DWORD letter;
    int labelResult;
    char *status;

    letter = DisplayLetter(unit);
    if (letter < LETTER_COUNT) {
        status = label + wsprintfA(label, "%c:  ", (int)('A' + letter));
        if (!UsableDrive(unit))
            lstrcpyA(status, TR(WAITING));
        else if (!unit->Present)
            lstrcpyA(status, TR(EMPTY));
        else {
            if (command.Process) {
                lstrcpyA(status, TR(MOUNTED));
            } else {
                labelResult = ReadVolumeLabel(letter, status);
                if (labelResult <= 0)
                    lstrcpyA(status, labelResult == 0 ? TR(NO_LABEL) : TR(MOUNTED));
            }
            AppendImageExtension(unit->Path, status);
        }
    } else {
        wsprintfA(label, TR(UNLETTERED), unit->Target + 1);
    }
    if (unit->ActualLetter < LETTER_COUNT && unit->DesiredLetter < LETTER_COUNT &&
        unit->ActualLetter != unit->DesiredLetter)
        wsprintfA(label + lstrlenA(label), TR(REQUESTED), (int)('A' + unit->DesiredLetter));
}

static void Refresh(void)
{
    DWORD taken;
    DWORD letter;
    DWORD i;

    driverReady = ReadUnits();
    driverInstalled = driverReady || ((legacyWindows || nt4Windows) && HasDriverRegistration());
    logicalDrives = GetLogicalDrives();
    taken = logicalDrives | (nt4Windows ? ntOccupied : 0);
    freeLetters = 0;
    if (!driverReady || !logicalDrives)
        return;

    for (i = 0; i < RCD_MAX_UNITS; ++i) {
        if (!units.Units[i].Active)
            continue;
        letter = DisplayLetter(&units.Units[i]);
        if (letter < LETTER_COUNT)
            taken |= 1UL << letter;
    }
    freeLetters = ((1UL << LETTER_COUNT) - (1UL << FIRST_LETTER)) & ~taken;
}

static void ErrorMessage(HWND window, const char *text, DWORD code)
{
    char message[256];

    if (!RcdGuiFormat(message, sizeof(message), TR(WIN_ERROR), text, code))
        lstrcpynA(message, "RetroCD error.", sizeof(message));
    MessageBoxA(window, message, "RetroCD", MB_OK | MB_ICONEXCLAMATION);
}

/* Only English can be explicitly selected; system mode picks a compatible locale. */
static BOOL CanUseLanguage(DWORD language)
{
    return language == 0 || language == LANG_ENGLISH;
}

static void ApplyTrayLanguage(DWORD language)
{
    menuLanguage = language;
    SelectLocale((LANGID)(language ? language : GetUserDefaultLangID()), GetACP());
}

static void ReadTrayLanguage(void)
{
    HKEY key;
    DWORD language, size, type;

    language = 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, RCD_TRAY_KEY, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        size = sizeof(language);
        if (RegQueryValueExA(key, RCD_TRAY_LANGUAGE, NULL, &type, (LPBYTE)&language, &size) != ERROR_SUCCESS ||
            type != REG_DWORD || size != sizeof(language) || !CanUseLanguage(language))
            language = 0;
        RegCloseKey(key);
    }
    ApplyTrayLanguage(language);
}

static void ChangeTrayLanguage(HWND window, UINT id)
{
    HKEY key;
    DWORD language;
    LONG result;

    if (id == IDM_LANGUAGE_SYSTEM)
        language = 0;
    else if (id == IDM_LANGUAGE_ENGLISH)
        language = LANG_ENGLISH;
    else
        return;
    if (language == menuLanguage || !CanUseLanguage(language))
        return;
    result = RegCreateKeyExA(HKEY_CURRENT_USER, RCD_TRAY_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                             KEY_SET_VALUE, NULL, &key, NULL);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueExA(key, RCD_TRAY_LANGUAGE, 0, REG_DWORD, (const BYTE *)&language, sizeof(language));
        RegCloseKey(key);
    }
    if (result == ERROR_SUCCESS)
        ApplyTrayLanguage(language);
    else
        ErrorMessage(window, TR(SAVE_LANGUAGE_ERROR), result);
}


/* Use HKCU Run so the GUI starts after the Win9x user logs on. */
static BOOL GuiStartupCommand(char *commandLine)
{
    char path[MAX_PATH];
    DWORD length;

    length = GetModuleFileNameA(NULL, path, sizeof(path));
    if (!length || length >= sizeof(path))
        return FALSE;
    wsprintfA(commandLine, "\"%s\"", path);
    return TRUE;
}

static BOOL IsGuiStartupEnabled(void)
{
    HKEY key;
    char commandLine[MAX_PATH + 3];
    char stored[MAX_PATH + 3];
    DWORD size, type;
    LONG result;

    if (!GuiStartupCommand(commandLine))
        return FALSE;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return FALSE;
    size = sizeof(stored);
    result = RegQueryValueExA(key, RCD_TRAY_GUI_RUN_NAME, NULL, &type, (LPBYTE)stored, &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_SZ &&
           size > 0 && size <= sizeof(stored) && stored[size - 1] == 0 &&
           lstrcmpiA(stored, commandLine) == 0;
}

static void ChangeGuiStartup(HWND window)
{
    HKEY key;
    char commandLine[MAX_PATH + 3];
    BOOL enabled;
    LONG result;

    if (!GuiStartupCommand(commandLine)) {
        ErrorMessage(window, TR(SAVE_GUI_STARTUP_ERROR), ERROR_FILENAME_EXCED_RANGE);
        return;
    }
    enabled = IsGuiStartupEnabled();
    if (enabled)
        result = RegOpenKeyExA(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, 0, KEY_SET_VALUE, &key);
    else
        result = RegCreateKeyExA(HKEY_CURRENT_USER, RCD_TRAY_RUN_KEY, 0, NULL,
                                 REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
    if (result != ERROR_SUCCESS) {
        ErrorMessage(window, TR(SAVE_GUI_STARTUP_ERROR), result);
        return;
    }
    if (enabled)
        result = RegDeleteValueA(key, RCD_TRAY_GUI_RUN_NAME);
    else
        result = RegSetValueExA(key, RCD_TRAY_GUI_RUN_NAME, 0, REG_SZ, (const BYTE *)commandLine,
                                lstrlenA(commandLine) + 1);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS)
        ErrorMessage(window, TR(SAVE_GUI_STARTUP_ERROR), result);
}

static void ReadStartupDrives(void)
{
    RcdTrayReadStartup(&startupDrives);
}

static LONG WriteTrayRunEntry(BOOL enable)
{
    HKEY key;
    LONG result;
    DWORD length;
    char exe[MAX_PATH];
    char line[MAX_PATH];

    if (enable) {
        length = GetModuleFileNameA(NULL, exe, sizeof(exe));
        if (!length || length + 3 > sizeof(line))
            return ERROR_FILENAME_EXCED_RANGE;
        wsprintfA(line, "\"%s\"", exe);
    }
    result = RegCreateKeyExA(HKEY_LOCAL_MACHINE, RCD_TRAY_RUN_KEY, 0, NULL,
                             REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
    if (result != ERROR_SUCCESS)
        return result;
    if (enable)
        result = RegSetValueExA(key, RCD_TRAY_RUN_NAME, 0, REG_SZ,
                                (const BYTE *)line, lstrlenA(line) + 1);
    else {
        result = RegDeleteValueA(key, RCD_TRAY_RUN_NAME);
        if (result == ERROR_FILE_NOT_FOUND)
            result = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return result;
}

static BOOL SaveStartupDrives(HWND window, DWORD keepMask, DWORD audioLetter)
{
    STARTUP_DRIVES next;
    HKEY key;
    LONG result;

    if (keepMask && !startupDrives.KeepMask && cliPath[1] == ':') {
        char root[] = "C:\\";
        root[0] = cliPath[0];
        if (GetDriveTypeA(root) == DRIVE_CDROM) {
            MessageBoxA(window, TR(COPY_TO_DISK),
                        "RetroCD", MB_OK | MB_ICONINFORMATION);
            return FALSE;
        }
    }
    next.KeepMask = keepMask;
    next.AudioLetter = audioLetter < LETTER_COUNT && (keepMask & (1UL << audioLetter)) ?
                       audioLetter : RCD_LETTER_AUTO;
    result = RegCreateKeyExA(HKEY_LOCAL_MACHINE, RCD_TRAY_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                             KEY_SET_VALUE, NULL, &key, NULL);
    if (result == ERROR_SUCCESS) {
        if (!!keepMask != !!startupDrives.KeepMask)
            result = WriteTrayRunEntry(keepMask != 0);
        if (result == ERROR_SUCCESS) {
            result = RegSetValueExA(key, RCD_TRAY_PREFS, 0, REG_BINARY,
                                    (const BYTE *)&next, sizeof(next));
            if (result != ERROR_SUCCESS && !!keepMask != !!startupDrives.KeepMask)
                WriteTrayRunEntry(startupDrives.KeepMask != 0);
        }
        RegCloseKey(key);
    }
    if (result != ERROR_SUCCESS) {
        ErrorMessage(window, TR(SAVE_DRIVES_ERROR), result);
        return FALSE;
    }
    startupDrives.KeepMask = next.KeepMask;
    startupDrives.AudioLetter = next.AudioLetter;
    return TRUE;
}

static DWORD AudioDriveLetter(void)
{
    DWORD ordinal, letter, type;

    if (RcdCdaReadDefault(&ordinal, &type, 0, NULL) && RcdCdaLetterForOrdinal(ordinal, &letter))
        return letter;
    return RCD_LETTER_AUTO;
}

static BOOL SelectAudioDrive(HWND window, DWORD letter)
{
    if (!RcdCdaSelectLetter(letter, nt4Windows)) {
        MessageBoxA(window, TR(SET_AUDIO_ERROR),
                    "RetroCD", MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    return TRUE;
}

static BOOL ChangeTrayIcon(HWND window, DWORD action)
{
    NOTIFYICONDATAA icon;

    ClearMemory(&icon, sizeof(icon));
    icon.cbSize = RCD_NOTIFYICONDATA_V1_SIZE;
    icon.hWnd = window;
    icon.uID = TRAY_ICON_ID;
    icon.uFlags = action == NIM_MODIFY ? NIF_ICON : NIF_MESSAGE | NIF_ICON | NIF_TIP;
    icon.uCallbackMessage = WM_TRAY;
    icon.hIcon = trayIcons[trayFrame];
    lstrcpyA(icon.szTip, "RetroCD");
    return Shell_NotifyIconA(action, &icon);
}

static DWORD ReadPlayingLba(HANDLE device, DWORD target)
{
    RCD_AUDIO_MESSAGE request;
    RCD_AUDIO_MESSAGE status;
    DWORD size;

    ClearMemory(&request, sizeof(request));
    request.Version = RCD_AUDIO_BRIDGE_VERSION;
    request.Target = target;
    if (DeviceIoControl(device, IOCTL_RCD_AUDIO_STATUS, &request, sizeof(request),
                        &status, sizeof(status), &size, NULL) && size == sizeof(status) &&
        status.AudioStatus == RCD_AUDIO_ST_PLAYING)
        return status.CurrentLba;
    return RCD_DISC_TIME_NONE;
}

static void ShowTrayFrame(HWND window, unsigned frame, UINT delay)
{
    if (!delay || !SetTimer(window, ANIMATION_TIMER, delay, NULL)) {
        KillTimer(window, ANIMATION_TIMER);
        if (delay) {
            trayAnimation = TRAY_STILL;
            frame = trayHasMedia ? RCD_ICON_IDLE : RCD_ICON_EMPTY;
        }
    }
    if (trayFrame != frame) {
        trayFrame = frame;
        ChangeTrayIcon(window, NIM_MODIFY);
    }
}

static BOOL TrayReading(void)
{
    return trayHasMedia && trayReadSeen && GetTickCount() - lastActivity < SPIN_HOLD_MS;
}

static void ShowSettledTray(HWND window)
{
    if (TrayReading()) {
        trayAnimation = TRAY_READING;
        ShowTrayFrame(window, RCD_ICON_BUSY_FIRST, rcdIconDelay[RCD_ICON_BUSY_FIRST]);
    } else {
        trayAnimation = TRAY_STILL;
        ShowTrayFrame(window, trayHasMedia ? RCD_ICON_IDLE : RCD_ICON_EMPTY, 0);
    }
}

static void AnimateTrayDisc(HWND window, BOOL insert)
{
    unsigned frame;

    if (trayAnimation == TRAY_MOUNTING || trayAnimation == TRAY_WAITING_FOR_MOUNT ||
        trayAnimation == TRAY_UNMOUNTING) {
        frame = trayFrame;
    } else {
        frame = insert ? RCD_ICON_MOUNT_FIRST : RCD_ICON_MOUNT_LAST;
    }
    trayAnimation = insert ? TRAY_MOUNTING : TRAY_UNMOUNTING;
    ShowTrayFrame(window, frame, rcdIconDelay[frame]);
}

static void AdvanceTrayAnimation(HWND window)
{
    unsigned frame;

    switch (trayAnimation) {
    case TRAY_MOUNTING:
        if (trayFrame < RCD_ICON_MOUNT_LAST) {
            frame = trayFrame + 1;
        } else if (!trayHasMedia) {
            trayAnimation = TRAY_WAITING_FOR_MOUNT;
            ShowTrayFrame(window, trayFrame, 0);
            return;
        } else {
            ShowSettledTray(window);
            return;
        }
        break;
    case TRAY_UNMOUNTING:
        if (trayFrame == RCD_ICON_MOUNT_FIRST) {
            ShowSettledTray(window);
            return;
        }
        frame = trayFrame - 1;
        break;
    case TRAY_READING:
        if (!TrayReading()) {
            ShowSettledTray(window);
            return;
        }
        frame = trayFrame == RCD_ICON_BUSY_LAST ? RCD_ICON_BUSY_FIRST : trayFrame + 1;
        break;
    default:
        return;
    }
    ShowTrayFrame(window, frame, rcdIconDelay[frame]);
}

static void PollDriveActivity(HWND window)
{
    static RCD_UNIT_TABLE sample;
    HANDLE device;
    const RCD_UNIT_INFO *unit;
    DRIVE_ACTIVITY *previous;
    BOOL valid, mounted, reading, wasMounted, mounting;
    DWORD i, delta, audioLba, period;

    if (nt4Windows) {
        DWORD occupied;
        device = INVALID_HANDLE_VALUE;
        valid = ntPrivilege && RcdGuiNtReadUnits(&sample, &occupied);
    } else {
        device = OpenControlDevice();
        valid = device != INVALID_HANDLE_VALUE && QueryUnits(device, &sample);
    }
    if (!valid) {
        /* A failed control query does not mean the disc was ejected.
         * Preserve previous media/activity state until a valid sample.
         * Do not change the established 350/1200 ms polling cadence. */
        if (device != INVALID_HANDLE_VALUE)
            CloseHandle(device);
        /* The first poll normally arms the timer.  Preserve that
         * startup behavior if the very first query fails. */
        if (!activityPeriod && SetTimer(window, ACTIVITY_TIMER, EMPTY_POLL_MS, NULL))
            activityPeriod = EMPTY_POLL_MS;
        return;
    }
    mounted = FALSE;
    reading = FALSE;
    for (i = 0; i < RCD_MAX_UNITS; ++i) {
        unit = &sample.Units[i];
        previous = &driveActivity[i];
        if (!unit->Active || !unit->Present) {
            previous->Mounted = FALSE;
            continue;
        }
        mounted = TRUE;
        audioLba = nt4Windows ? RCD_DISC_TIME_NONE : ReadPlayingLba(device, unit->Target);
        if (previous->Mounted) {
            /* Ignore counter resets and stalled CDDA playback. */
            delta = unit->ReadCount - previous->ReadCount;
            if ((delta && delta < 0x80000000UL) ||
                (audioLba != RCD_DISC_TIME_NONE && previous->AudioLba != RCD_DISC_TIME_NONE &&
                 audioLba != previous->AudioLba))
                reading = TRUE;
        }
        previous->Mounted = TRUE;
        previous->ReadCount = unit->ReadCount;
        previous->AudioLba = audioLba;
    }
    if (device != INVALID_HANDLE_VALUE)
        CloseHandle(device);

    wasMounted = trayHasMedia;
    trayHasMedia = mounted;
    if (!mounted) {
        trayReadSeen = FALSE;
    } else if (reading) {
        trayReadSeen = TRUE;
        lastActivity = GetTickCount();
    } else if (!TrayReading()) {
        trayReadSeen = FALSE;
    }

    mounting = command.Process && command.Action == IDM_MOUNT;
    if (wasMounted && !mounted) {
        AnimateTrayDisc(window, FALSE);
    } else if ((mounted || mounting) &&
               (trayFrame == RCD_ICON_EMPTY || trayAnimation == TRAY_UNMOUNTING)) {
        AnimateTrayDisc(window, TRUE);
    } else if ((trayAnimation == TRAY_WAITING_FOR_MOUNT && mounted) ||
               (!mounted && !mounting &&
                (trayAnimation == TRAY_MOUNTING || trayAnimation == TRAY_WAITING_FOR_MOUNT)) ||
               (trayAnimation == TRAY_STILL && TrayReading())) {
        ShowSettledTray(window);
    }

    period = mounted ? MOUNTED_POLL_MS : EMPTY_POLL_MS;
    if (activityPeriod != period && SetTimer(window, ACTIVITY_TIMER, period, NULL))
        activityPeriod = period;
}

/* Win9x clips SetMenuItemBitmaps() to the narrow checkmark gutter.
 * Owner-drawn icons use the verified three-pixel left inset.
 * The language submenu reserves a separate column for its checkmarks.
 */
#define MENU_ICON_SIZE RCD_MENU_ICON_SIZE
#define MENU_ICON_LEFT 3
#define MENU_TEXT_LEFT 21
#define MENU_CHECK_WIDTH 12
#define MENU_ITEM_MAGIC 0x444D4352UL
#define MENU_ITEM_CAPACITY 128

typedef struct {
    DWORD Magic;
    UINT Icon;
    BOOL Checkable;
    char Text[4 * VOLUME_LABEL_CHARS + 64];
} RCD_MENU_ITEM;

static RCD_MENU_ITEM menuIconItems[MENU_ITEM_CAPACITY];
static unsigned menuIconCount;
static HFONT menuFont;

static BOOL AppendMenuGlyphItem(HMENU menu, UINT flags, UINT id, const char *label,
                                UINT icon, BOOL checkable)
{
    RCD_MENU_ITEM *item;

    if (menuIconCount < MENU_ITEM_CAPACITY) {
        item = &menuIconItems[menuIconCount];
        item->Magic = MENU_ITEM_MAGIC;
        item->Icon = icon;
        item->Checkable = checkable;
        lstrcpynA(item->Text, label, sizeof(item->Text));
        if (AppendMenuA(menu, flags | MF_OWNERDRAW, id, (LPCSTR)item)) {
            ++menuIconCount;
            return TRUE;
        }
    }
    return AppendMenuA(menu, flags | MF_STRING, id, label);
}

static BOOL AppendMenuWithIcon(HMENU menu, UINT flags, UINT id, const char *label, UINT icon)
{
    return AppendMenuGlyphItem(menu, flags, id, label, icon, FALSE);
}

/* Decode the compact, exact RGBA pixel art once. Windows 95/98/ME
 * CreateIconIndirect() accepts a color bitmap and a 1-bit transparency mask.
 * No PNG runtime, GDI+ or external files are required.
 */
#include "TRAY_MENU_RENDER.H"

static void CreateTrayMenuIcons(void)
{
    BYTE palette[RCD_MENU_PALETTE_COLORS * 3];
    BYTE pixels[MENU_ICON_SIZE * MENU_ICON_SIZE];
    HDC screen, colorsDC, maskDC;
    HBITMAP colorBitmap, maskBitmap, oldColors, oldMask;
    ICONINFO info;
    UINT n, x, y, index, gray;
    const BYTE *rgb;
    COLORREF color;

    if (!MenuDecodeBase64(rcdMenuPaletteBase64, palette, sizeof(palette)))
        return;
    screen = GetDC(NULL);
    if (!screen)
        return;
    colorsDC = CreateCompatibleDC(screen);
    maskDC = CreateCompatibleDC(screen);
    if (!colorsDC || !maskDC) {
        if (colorsDC) DeleteDC(colorsDC);
        if (maskDC) DeleteDC(maskDC);
        ReleaseDC(NULL, screen);
        return;
    }
    for (n = 0; n < RCD_MENU_ICON_COUNT; ++n) {
        if (!MenuDecodeBase64(rcdMenuImageBase64[n], pixels, sizeof(pixels)))
            continue;
        colorBitmap = CreateCompatibleBitmap(screen, MENU_ICON_SIZE, MENU_ICON_SIZE);
        maskBitmap = CreateBitmap(MENU_ICON_SIZE, MENU_ICON_SIZE, 1, 1, NULL);
        if (!colorBitmap || !maskBitmap) {
            if (colorBitmap) DeleteObject(colorBitmap);
            if (maskBitmap) DeleteObject(maskBitmap);
            continue;
        }
        oldColors = (HBITMAP)SelectObject(colorsDC, colorBitmap);
        oldMask = (HBITMAP)SelectObject(maskDC, maskBitmap);
        if (oldColors && oldMask) {
            for (y = 0; y < MENU_ICON_SIZE; ++y) {
                for (x = 0; x < MENU_ICON_SIZE; ++x) {
                    index = pixels[y * MENU_ICON_SIZE + x];
                    color = RGB(0, 0, 0);
                    if (index < RCD_MENU_PALETTE_COLORS) {
                        rgb = palette + index * 3;
                        color = RGB(rgb[0], rgb[1], rgb[2]);
                    }
                    SetPixelV(colorsDC, x, y, color);
                    SetPixelV(maskDC, x, y, index < RCD_MENU_PALETTE_COLORS ? 0 : RGB(255, 255, 255));
                }
            }
            ClearMemory(&info, sizeof(info));
            info.fIcon = TRUE;
            info.hbmColor = colorBitmap;
            info.hbmMask = maskBitmap;
            menuIcons[n] = CreateIconIndirect(&info);
            for (y = 0; y < MENU_ICON_SIZE; ++y) {
                for (x = 0; x < MENU_ICON_SIZE; ++x) {
                    index = pixels[y * MENU_ICON_SIZE + x];
                    if (index >= RCD_MENU_PALETTE_COLORS)
                        continue;
                    rgb = palette + index * 3;
                    /* Fixed gray shades also work in the 16-color palette. */
                    gray = 30 * rgb[0] + 59 * rgb[1] + 11 * rgb[2] < 12800 ? 128 : 192;
                    SetPixelV(colorsDC, x, y, RGB(gray, gray, gray));
                }
            }
            disabledMenuIcons[n] = CreateIconIndirect(&info);
        }
        if (oldColors) SelectObject(colorsDC, oldColors);
        if (oldMask) SelectObject(maskDC, oldMask);
        DeleteObject(colorBitmap);
        DeleteObject(maskBitmap);
    }
    DeleteDC(colorsDC);
    DeleteDC(maskDC);
    ReleaseDC(NULL, screen);
}

static HFONT CreateTrayMenuFont(void)
{
    NONCLIENTMETRICSA metrics;

    ClearMemory(&metrics, sizeof(metrics));
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0))
        return CreateFontIndirectA(&metrics.lfMenuFont);
    return NULL;
}

static BOOL MeasureTrayMenuItem(HWND window, MEASUREITEMSTRUCT *measure)
{
    RCD_MENU_ITEM *item;
    HFONT previous, font;
    TEXTMETRICA metrics;
    RECT bounds;
    HDC dc;
    int height;

    if (measure->CtlType != ODT_MENU)
        return FALSE;
    item = (RCD_MENU_ITEM *)measure->itemData;
    if (!item || item->Magic != MENU_ITEM_MAGIC)
        return FALSE;
    dc = GetDC(window);
    if (!dc)
        return FALSE;
    font = menuFont ? menuFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    previous = (HFONT)SelectObject(dc, font);
    SetRect(&bounds, 0, 0, 0, 0);
    DrawTextA(dc, item->Text, -1, &bounds, DT_SINGLELINE | DT_CALCRECT);
    GetTextMetricsA(dc, &metrics);
    if (previous)
        SelectObject(dc, previous);
    ReleaseDC(window, dc);
    measure->itemWidth = (UINT)(bounds.right + MENU_TEXT_LEFT + 4);
    if (item->Checkable)
        measure->itemWidth += MENU_CHECK_WIDTH;
    height = metrics.tmHeight + 4;
    if (height < MENU_ICON_SIZE + 4)
        height = MENU_ICON_SIZE + 4;
    measure->itemHeight = (UINT)height;
    return TRUE;
}

static void DrawTrayMenuGlyph(const DRAWITEMSTRUCT *item, UINT icon, int indent,
                              BOOL disabled)
{
    int x, y;
    HICON image;

    if (icon >= RCD_MENU_ICON_COUNT)
        return;
    x = item->rcItem.left + MENU_ICON_LEFT + indent;
    y = (item->rcItem.top + item->rcItem.bottom - MENU_ICON_SIZE) / 2;
    if (nt4Windows) {
        DrawNtTrayMenuPixels(item->hDC, x, y, icon, disabled);
        return;
    }
    image = disabled ? disabledMenuIcons[icon] : menuIcons[icon];
    if (image)
        DrawIconEx(item->hDC, x, y, image, MENU_ICON_SIZE, MENU_ICON_SIZE, 0, NULL, DI_NORMAL);
    else if (disabled && menuIcons[icon])
        DrawStateA(item->hDC, NULL, NULL, (LPARAM)menuIcons[icon], 0,
                   x, y, MENU_ICON_SIZE, MENU_ICON_SIZE, DST_ICON | DSS_DISABLED);
}

static void DrawTrayMenuCheck(const DRAWITEMSTRUCT *item, COLORREF color)
{
    HPEN pen, previous;
    int x, y;

    pen = CreatePen(PS_SOLID, 2, color);
    if (!pen)
        return;
    previous = (HPEN)SelectObject(item->hDC, pen);
    if (previous) {
        x = item->rcItem.left + MENU_ICON_LEFT;
        y = (item->rcItem.top + item->rcItem.bottom) / 2;
        MoveToEx(item->hDC, x, y, NULL);
        LineTo(item->hDC, x + 2, y + 2);
        LineTo(item->hDC, x + 7, y - 3);
        SelectObject(item->hDC, previous);
    }
    DeleteObject(pen);
}

static BOOL DrawTrayMenuItem(const DRAWITEMSTRUCT *draw)
{
    RCD_MENU_ITEM *item;
    HDC dc;
    RECT text, shadow;
    HFONT previous, font;
    COLORREF color;
    BOOL disabled;
    int saved, indent;

    if (draw->CtlType != ODT_MENU)
        return FALSE;
    item = (RCD_MENU_ITEM *)draw->itemData;
    if (!item || item->Magic != MENU_ITEM_MAGIC)
        return FALSE;
    dc = draw->hDC;
    saved = SaveDC(dc);
    if (!saved)
        return FALSE;
    if (draw->itemState & ODS_SELECTED) {
        FillRect(dc, &draw->rcItem, GetSysColorBrush(COLOR_HIGHLIGHT));
        color = GetSysColor(COLOR_HIGHLIGHTTEXT);
    } else {
        FillRect(dc, &draw->rcItem, GetSysColorBrush(COLOR_MENU));
        color = GetSysColor(COLOR_MENUTEXT);
    }
    disabled = (draw->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
    indent = item->Checkable ? MENU_CHECK_WIDTH : 0;
    DrawTrayMenuGlyph(draw, item->Icon, indent, disabled);
    font = menuFont ? menuFont : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    previous = (HFONT)SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    text = draw->rcItem;
    text.left += MENU_TEXT_LEFT + indent;
    text.right -= 4;
    if (disabled) {
        shadow = text;
        OffsetRect(&shadow, 1, 1);
        SetTextColor(dc, GetSysColor(COLOR_3DHILIGHT));
        DrawTextA(dc, item->Text, -1, &shadow, DT_SINGLELINE | DT_VCENTER);
        color = GetSysColor(COLOR_GRAYTEXT);
    }
    if (item->Checkable && (draw->itemState & ODS_CHECKED))
        DrawTrayMenuCheck(draw, color);
    SetTextColor(dc, color);
    DrawTextA(dc, item->Text, -1, &text, DT_SINGLELINE | DT_VCENTER);
    if (previous)
        SelectObject(dc, previous);
    RestoreDC(dc, saved);
    return TRUE;
}

/* Drive menu IDs carry the action and a one-based drive letter. */
#define DRIVE_MENU_ID(action, letter) MAKEWORD(action, (letter) + 1)

static void AppendTraySubmenu(HMENU menu, HMENU submenu, const char *label,
                              UINT icon)
{
    BOOL ok;

    if (!submenu) {
        if (icon != RCD_MENU_ICON_NONE)
            AppendMenuWithIcon(menu, MF_GRAYED, 0, label, icon);
        else
            AppendMenuA(menu, MF_STRING | MF_GRAYED, 0, label);
        return;
    }
    if (icon != RCD_MENU_ICON_NONE)
        ok = AppendMenuWithIcon(menu, MF_POPUP, (UINT)submenu, label, icon);
    else
        ok = AppendMenuA(menu, MF_POPUP, (UINT)submenu, label);
    if (!ok)
        DestroyMenu(submenu);
}

static void AppendTrayLanguages(HMENU menu)
{
    HMENU submenu;
    UINT systemIcon;
    LANGID language;

    submenu = CreatePopupMenu();
    if (submenu) {
        language = PRIMARYLANGID(GetUserDefaultLangID());
        systemIcon = RCD_MENU_ICON_NONE;
        if (language == LANG_RUSSIAN && GetACP() == 1251)
            systemIcon = RCD_MENU_ICON_FLAG_RU;
        else if (language == LANG_ENGLISH)
            systemIcon = RCD_MENU_ICON_FLAG_EN;
        AppendMenuGlyphItem(submenu, menuLanguage == 0 ? MF_CHECKED : 0,
                            IDM_LANGUAGE_SYSTEM, TR(SYSTEM_LANGUAGE), systemIcon, TRUE);
        AppendMenuGlyphItem(submenu, menuLanguage == LANG_ENGLISH ? MF_CHECKED : 0,
                            IDM_LANGUAGE_ENGLISH, "English", RCD_MENU_ICON_FLAG_EN, TRUE);
    }
    AppendTraySubmenu(menu, submenu, TR(LANGUAGE), RCD_MENU_ICON_NONE);
}


static void AppendTraySettings(HMENU menu)
{
    HMENU submenu;

    submenu = CreatePopupMenu();
    if (submenu) {
        AppendTrayLanguages(submenu);
        AppendMenuA(submenu, MF_SEPARATOR, 0, NULL);
        AppendMenuA(submenu, MF_STRING | (IsGuiStartupEnabled() ? MF_CHECKED : 0),
                    IDM_START_WINDOWS, TR(START_WITH_WINDOWS));
    }
    AppendTraySubmenu(menu, submenu, TR(SETTINGS), RCD_MENU_ICON_SETTINGS);
}

static BOOL ReadAutoRunMask(const char *path, const char *name, DWORD *mask)
{
    HKEY key;
    LONG result;
    DWORD type;
    DWORD size;

    *mask = 0;
    result = RegOpenKeyExA(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND)
        return TRUE;
    if (result != ERROR_SUCCESS)
        return FALSE;
    size = sizeof(*mask);
    result = RegQueryValueExA(key, name, NULL, &type, (LPBYTE)mask, &size);
    RegCloseKey(key);
    return result == ERROR_FILE_NOT_FOUND ||
           (result == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(*mask));
}

static UINT AutoRunFlags(DWORD letter)
{
    DWORD policy;
    DWORD owner;
    DWORD bit;

    bit = 1UL << letter;
    if (!ReadAutoRunMask(RCD_AR_POLICY_KEY, RCD_AR_POLICY_VAL, &policy))
        return MF_GRAYED;
    if (!(policy & bit))
        return MF_CHECKED;
    /* AUTORUN ON restores only policy bits owned by RetroCD. */
    if (!ReadAutoRunMask(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL, &owner) || !(owner & bit))
        return MF_GRAYED;
    return MF_UNCHECKED;
}

static void AppendTrayDrives(HMENU menu)
{
    const RCD_UNIT_INFO *drives[RCD_MAX_UNITS];
    const RCD_UNIT_INFO *unit;
    HMENU submenu;
    DWORD count, i, index;
    DWORD letter;
    DWORD audioLetter;
    UINT autoRun;
    BOOL removeOnStartup;
    char label[4 * VOLUME_LABEL_CHARS + 48];

    count = 0;
    if (driverReady) {
        for (i = 0; i < RCD_MAX_UNITS; ++i) {
            unit = &units.Units[i];
            if (!unit->Active)
                continue;
            letter = DisplayLetter(unit);
            for (index = count; index && DisplayLetter(drives[index - 1]) > letter; --index)
                drives[index] = drives[index - 1];
            drives[index] = unit;
            ++count;
        }
    }
    audioLetter = count ? AudioDriveLetter() : RCD_LETTER_AUTO;
    for (i = 0; i < count; ++i) {
        unit = drives[i];
        DriveLabel(unit, label);
        submenu = !command.Process && UsableDrive(unit) ? CreatePopupMenu() : NULL;
        if (submenu) {
            letter = DisplayLetter(unit);
            AppendMenuWithIcon(submenu, MF_STRING,
                               DRIVE_MENU_ID(IDM_MOUNT, letter), TR(MOUNT), RCD_MENU_ICON_MOUNT);
            AppendMenuWithIcon(submenu, MF_STRING | (unit->Present ? MF_ENABLED : MF_GRAYED),
                               DRIVE_MENU_ID(IDM_UNMOUNT, letter), TR(UNMOUNT), RCD_MENU_ICON_UNMOUNT);
            AppendMenuWithIcon(submenu, MF_STRING | (unit->Present ? MF_ENABLED : MF_GRAYED),
                               DRIVE_MENU_ID(IDM_OPEN, letter), TR(OPEN), RCD_MENU_ICON_FOLDER);
            AppendMenuA(submenu, MF_SEPARATOR, 0, NULL);
            autoRun = AutoRunFlags(letter);
            AppendMenuA(submenu, MF_STRING | autoRun,
                        DRIVE_MENU_ID(IDM_AUTORUN, letter), TR(AUTORUN_CD));
            AppendMenuA(submenu, MF_STRING | (audioLetter == letter ? MF_CHECKED : 0),
                        DRIVE_MENU_ID(IDM_AUDIO_CD, letter), TR(AUDIO));
            removeOnStartup = !(startupDrives.KeepMask & (1UL << letter));
            AppendMenuA(submenu, MF_STRING |
                        (removeOnStartup ? MF_CHECKED : 0),
                        DRIVE_MENU_ID(IDM_KEEP_DRIVE, letter), TR(REMOVE_ON_REBOOT));
            AppendMenuA(submenu, MF_SEPARATOR, 0, NULL);
            AppendMenuWithIcon(submenu, MF_STRING,
                               DRIVE_MENU_ID(IDM_REMOVE, letter), TR(REMOVE), RCD_MENU_ICON_DELETE);
        }
        AppendTraySubmenu(menu, submenu, label, RCD_MENU_ICON_CD);
    }
    if (count)
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    submenu = CanAddDrive() && freeLetters ? CreatePopupMenu() : NULL;
    if (submenu) {
        for (letter = LETTER_COUNT; letter > FIRST_LETTER; ) {
            --letter;
            if (freeLetters & (1UL << letter)) {
                wsprintfA(label, "%c:", (int)('A' + letter));
                AppendMenuA(submenu, MF_STRING, DRIVE_MENU_ID(IDM_ADD, letter), label);
            }
        }
    }
    AppendTraySubmenu(menu, submenu, TR(ADD), RCD_MENU_ICON_ADD);
}

static HWND AddAboutControl(HWND dialog, const char *kind, const char *label, DWORD style,
                            UINT id, int left, int top, int right, int bottom)
{
    RECT bounds;
    HWND control;

    SetRect(&bounds, left, top, right, bottom);
    MapDialogRect(dialog, &bounds);
    control = CreateWindowExA(0, kind, label, WS_CHILD | WS_VISIBLE | style,
                              bounds.left, bounds.top, bounds.right - bounds.left,
                              bounds.bottom - bounds.top, dialog, (HMENU)id,
                              GetModuleHandleA(NULL), NULL);
    if (control)
        SendMessageA(control, WM_SETFONT, SendMessageA(dialog, WM_GETFONT, 0, 0), FALSE);
    return control;
}

/* Owner-drawn headings are underlined; only the site part of credits is blue. */
static void DrawAboutCaption(const DRAWITEMSTRUCT *item, BOOL heading)
{
    char label[128];
    const char *open, *close;
    RECT text, underline;
    SIZE prefixSize, siteSize;
    HFONT font;
    int saved;

    saved = SaveDC(item->hDC);
    if (!saved)
        return;
    FillRect(item->hDC, &item->rcItem, GetSysColorBrush(COLOR_BTNFACE));
    font = (HFONT)SendMessageA(item->hwndItem, WM_GETFONT, 0, 0);
    if (font)
        SelectObject(item->hDC, font);
    SetBkMode(item->hDC, TRANSPARENT);
    SetTextColor(item->hDC, GetSysColor(COLOR_BTNTEXT));

    GetWindowTextA(item->hwndItem, label, sizeof(label));
    text = item->rcItem;
    text.left += 2;
    DrawTextA(item->hDC, label, -1, &text, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    OffsetRect(&text, 0, (item->rcItem.bottom - text.bottom) / 2);
    if (heading) {
        DrawTextA(item->hDC, label, -1, &text, DT_SINGLELINE | DT_NOPREFIX);
        underline = text;
        underline.top = underline.bottom - 1;
        SetBkColor(item->hDC, GetSysColor(COLOR_BTNTEXT));
        ExtTextOutA(item->hDC, 0, 0, ETO_OPAQUE, &underline, NULL, 0, NULL);
        TextOutA(item->hDC, text.right, text.top, ":", 1);
    } else {
        /* Credits are displayed as "Name (site)", but only the site is a link. */
        for (open = label; *open && *open != '('; ++open)
            ;
        for (close = *open ? open + 1 : open; *close && *close != ')'; ++close)
            ;
        if (!*open || !*close) {
            DrawTextA(item->hDC, label, -1, &text, DT_SINGLELINE | DT_NOPREFIX);
        } else {
            GetTextExtentPoint32A(item->hDC, label, (int)(open - label + 1), &prefixSize);
            GetTextExtentPoint32A(item->hDC, open + 1, (int)(close - open - 1), &siteSize);
            TextOutA(item->hDC, text.left, text.top, label, (int)(open - label + 1));
            SetTextColor(item->hDC, RGB(0, 0, 255));
            TextOutA(item->hDC, text.left + prefixSize.cx, text.top,
                     open + 1, (int)(close - open - 1));
            underline.left = text.left + prefixSize.cx;
            underline.right = underline.left + siteSize.cx;
            underline.top = text.bottom - 1;
            underline.bottom = text.bottom;
            SetBkColor(item->hDC, RGB(0, 0, 255));
            ExtTextOutA(item->hDC, 0, 0, ETO_OPAQUE, &underline, NULL, 0, NULL);
            SetTextColor(item->hDC, GetSysColor(COLOR_BTNTEXT));
            TextOutA(item->hDC, underline.right, text.top, close, lstrlenA(close));
            text.left = underline.left;
            text.right = underline.right;
        }
    }
    if (item->itemState & ODS_FOCUS) {
        InflateRect(&text, 1, 1);
        DrawFocusRect(item->hDC, &text);
    }
    RestoreDC(item->hDC, saved);
}

/* Packets hold 1-128 literal bytes or a run of one repeated byte. */
static BOOL UnpackAboutFrame(PBYTE output, DWORD size, const BYTE **input, const BYTE *end)
{
    const BYTE *source;
    DWORD count;
    BYTE packet, pixel;

    source = *input;
    while (size) {
        if (source == end)
            return FALSE;
        packet = *source++;
        count = (packet & 0x7f) + 1;
        if (count > size)
            return FALSE;
        size -= count;
        if (packet & 0x80) {
            if (source == end)
                return FALSE;
            pixel = *source++;
            while (count--)
                *output++ = pixel;
        } else {
            if (count > (DWORD)(end - source))
                return FALSE;
            while (count--)
                *output++ = *source++;
        }
    }
    *input = source;
    return TRUE;
}

static void LoadAboutFrames(HINSTANCE instance, ABOUT_INFO *info)
{
    DWORD dib[186];
    PBYTE pixels;
    const BYTE *source, *end;
    HRSRC resource;
    DWORD size;
    unsigned word;
    unsigned headerSize = sizeof(BITMAPINFOHEADER) + 16 * sizeof(RGBQUAD);

    resource = FindResourceA(instance, MAKEINTRESOURCEA(ABOUT_ART_ID), RT_RCDATA);
    if (!resource)
        return;
    size = SizeofResource(instance, resource);
    source = (const BYTE *)LockResource(LoadResource(instance, resource));
    if (!source || size < headerSize)
        return;
    end = source + size;
    for (word = 0; word < headerSize / sizeof(DWORD); ++word)
        dib[word] = ((const DWORD *)source)[word];
    source += headerSize;
    pixels = (PBYTE)dib + headerSize;
    while (info->FrameCount < ABOUT_FRAME_COUNT &&
           UnpackAboutFrame(pixels, sizeof(dib) - headerSize, &source, end)) {
        info->Frames[info->FrameCount] = CreateIconFromResourceEx((PBYTE)dib, sizeof(dib),
                                                    TRUE, 0x00030000, 32, 32, 0);
        if (!info->Frames[info->FrameCount])
            break;
        ++info->FrameCount;
    }
}

static void ShowAboutFrame(HWND dialog, HWND control, UINT frame)
{
    UINT delay;

    delay = frame == 0 || frame == ABOUT_FRAME_COUNT / 2 ? 220 : 72;
    if (!SetTimer(dialog, ABOUT_TIMER, delay, NULL)) {
        KillTimer(dialog, ABOUT_TIMER);
        frame = ABOUT_FRAME_COUNT;
    }
    SetWindowLongA(control, GWL_USERDATA, frame);
    InvalidateRect(control, NULL, FALSE);
}

static BOOL CALLBACK AboutDialog(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    const ABOUT_INFO *info;
    HWND control;
    UINT frame;
    HICON icon;
    const char *url;
    char label[96];
    HINSTANCE result;
    const DRAWITEMSTRUCT *item;

    info = (const ABOUT_INFO *)GetWindowLongA(dialog, DWL_USER);
    switch (message) {
    case WM_INITDIALOG:
        info = (const ABOUT_INFO *)lParam;
        SetWindowLongA(dialog, DWL_USER, (LONG)info);
        SetWindowTextA(dialog, TR(ABOUT_TITLE));
        control = AddAboutControl(dialog, "STATIC", "", SS_OWNERDRAW,
                                  IDC_ABOUT_ICON, 10, 10, 56, 74);
        if (control && info->FrameCount == ABOUT_FRAME_COUNT)
            ShowAboutFrame(dialog, control, 0);
        AddAboutControl(dialog, "STATIC", TR(ABOUT_BODY), 0, 0, 62, 10, 292, 21);
        if (!RcdGuiFormat(label, sizeof(label), TR(PRODUCT_VERSION), RCD_VERSION_STRING, 0))
            lstrcpynA(label, RCD_VERSION_STRING, sizeof(label));
        AddAboutControl(dialog, "STATIC", label, 0, 0, 62, 24, 292, 34);
        AddAboutControl(dialog, "STATIC", TR(ABOUT_FORMATS), 0, 0, 62, 36, 292, 47);
        AddAboutControl(dialog, "STATIC", "ISO, CUE/BIN, CCD/IMG/SUB, NRG, MDS/MDF, MDX",
                        0, 0, 62, 48, 292, 59);
        if (!RcdGuiFormat(label, sizeof(label), TR(SUPPORTED_LANGUAGES),
                          TRAY_LANGUAGE_CODES, 0))
            lstrcpynA(label, TRAY_LANGUAGE_CODES, sizeof(label));
        AddAboutControl(dialog, "STATIC", label, 0, 0, 62, 61, 292, 72);
        AddAboutControl(dialog, "STATIC", TR(ABOUT_DEVELOPMENT), SS_OWNERDRAW,
                        IDC_ABOUT_DEVELOPMENT, 62, 77, 292, 88);
        AddAboutControl(dialog, "BUTTON", TR(ABOUT_DEVELOPER), WS_TABSTOP | BS_OWNERDRAW,
                        IDC_ABOUT_COLLECTION, 75, 89, 292, 100);
        AddAboutControl(dialog, "STATIC", TR(ABOUT_DESIGN_LABEL), SS_OWNERDRAW,
                        IDC_ABOUT_DESIGN_LABEL, 62, 103, 292, 114);
        AddAboutControl(dialog, "BUTTON", TR(ABOUT_DESIGNER), WS_TABSTOP | BS_OWNERDRAW,
                        IDC_ABOUT_DESIGN, 75, 115, 292, 126);
        AddAboutControl(dialog, "STATIC", TR(ABOUT_LICENSE), 0, 0, 62, 131, 292, 143);
        control = AddAboutControl(dialog, "BUTTON", "OK", WS_TABSTOP | BS_DEFPUSHBUTTON,
                                  IDOK, 242, 149, 292, 163);
        SendMessageA(dialog, DM_SETDEFID, IDOK, 0);
        if (control) {
            SetFocus(control);
            return FALSE;
        }
        return TRUE;
    case WM_DRAWITEM:
        if (wParam == IDC_ABOUT_ICON) {
            item = (const DRAWITEMSTRUCT *)lParam;
            /*
             * Compose the entire frame off-screen.  Filling the control DC
             * before DrawIconEx exposed the blank background between frames
             * on Win9x (and on slower display adapters).
             */
            {
                HDC bufferDC;
                HBITMAP bufferBitmap, oldBitmap;
                int width, height;

                width = item->rcItem.right - item->rcItem.left;
                height = item->rcItem.bottom - item->rcItem.top;
                bufferDC = CreateCompatibleDC(item->hDC);
                bufferBitmap = bufferDC && width > 0 && height > 0 ?
                               CreateCompatibleBitmap(item->hDC, width, height) : NULL;
                if (bufferBitmap) {
                    RECT bounds;
                    oldBitmap = (HBITMAP)SelectObject(bufferDC, bufferBitmap);
                    SetRect(&bounds, 0, 0, width, height);
                    FillRect(bufferDC, &bounds, GetSysColorBrush(COLOR_BTNFACE));
                    if (info) {
                        frame = (UINT)GetWindowLongA(item->hwndItem, GWL_USERDATA);
                        icon = info->FrameCount == ABOUT_FRAME_COUNT && frame < ABOUT_FRAME_COUNT ?
                               info->Frames[frame] : info->StaticIcon;
                        if (icon)
                            DrawIconEx(bufferDC, 0, 0, icon, ABOUT_ICON_SIZE,
                                       ABOUT_ICON_SIZE, 0, NULL, DI_NORMAL);
                    }
                    BitBlt(item->hDC, item->rcItem.left, item->rcItem.top,
                           width, height, bufferDC, 0, 0, SRCCOPY);
                    SelectObject(bufferDC, oldBitmap);
                    DeleteObject(bufferBitmap);
                } else {
                    /* Keep the About icon visible on GDI allocation failure. */
                    FillRect(item->hDC, &item->rcItem, GetSysColorBrush(COLOR_BTNFACE));
                    if (info) {
                        frame = (UINT)GetWindowLongA(item->hwndItem, GWL_USERDATA);
                        icon = info->FrameCount == ABOUT_FRAME_COUNT && frame < ABOUT_FRAME_COUNT ?
                               info->Frames[frame] : info->StaticIcon;
                        if (icon)
                            DrawIconEx(item->hDC, item->rcItem.left, item->rcItem.top,
                                       icon, ABOUT_ICON_SIZE, ABOUT_ICON_SIZE, 0, NULL, DI_NORMAL);
                    }
                }
                if (bufferDC)
                    DeleteDC(bufferDC);
            }
            return TRUE;
        }
        if (wParam == IDC_ABOUT_DEVELOPMENT || wParam == IDC_ABOUT_DESIGN_LABEL) {
            DrawAboutCaption((const DRAWITEMSTRUCT *)lParam, TRUE);
            return TRUE;
        }
        if (wParam == IDC_ABOUT_COLLECTION || wParam == IDC_ABOUT_DESIGN) {
            DrawAboutCaption((const DRAWITEMSTRUCT *)lParam, FALSE);
            return TRUE;
        }
        break;
    case WM_SHOWWINDOW:
        if (wParam && info && info->FrameCount == ABOUT_FRAME_COUNT) {
            control = GetDlgItem(dialog, IDC_ABOUT_ICON);
            if (control) {
                frame = (UINT)GetWindowLongA(control, GWL_USERDATA);
                ShowAboutFrame(dialog, control, frame < ABOUT_FRAME_COUNT ? frame : 0);
            }
        } else {
            KillTimer(dialog, ABOUT_TIMER);
        }
        break;
    case WM_TIMER:
        if (wParam == ABOUT_TIMER && IsWindowVisible(dialog)) {
            control = GetDlgItem(dialog, IDC_ABOUT_ICON);
            frame = (UINT)GetWindowLongA(control, GWL_USERDATA) + 1;
            ShowAboutFrame(dialog, control, frame < ABOUT_FRAME_COUNT ? frame : 0);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDOK:
        case IDCANCEL:
            EndDialog(dialog, 0);
            return TRUE;
        case IDC_ABOUT_COLLECTION:
        case IDC_ABOUT_DESIGN:
            url = LOWORD(wParam) == IDC_ABOUT_COLLECTION ?
                  "https://vccollection.ru/" : "https://akulaflow.ru/";
            result = ShellExecuteA(dialog, "open", url, NULL, NULL, SW_SHOWNORMAL);
            if ((DWORD)result <= 32)
                ErrorMessage(dialog, TR(OPEN_LINK_ERROR), (DWORD)result);
            return TRUE;
        }
        break;
    case WM_CLOSE:
        EndDialog(dialog, 0);
        return TRUE;
    case WM_DESTROY:
        KillTimer(dialog, ABOUT_TIMER);
        break;
    }
    return FALSE;
}

static void ShowAbout(HWND window)
{
    /* A standard dialog template with no resource compiler or newer controls. */
    static const struct {
        DWORD Alignment;
        DLGTEMPLATE Dialog;
        WORD Menu, Class, Title, PointSize;
        WCHAR Font[14];
    } layout = {
        0,
        { WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_CENTER,
          0, 0, 0, 0, 302, 175 },
        0, 0, 0, 8, { 'M', 'S', ' ', 'S', 'a', 'n', 's', ' ', 'S', 'e', 'r', 'i', 'f', 0 }
    };
    ABOUT_INFO info;
    HINSTANCE instance;

    ClearMemory(&info, sizeof(info));
    instance = GetModuleHandleA(NULL);
    info.StaticIcon = LoadIconA(instance, MAKEINTRESOURCEA(APP_ICON_ID));
    LoadAboutFrames(instance, &info);
    DialogBoxIndirectParamA(instance, &layout.Dialog, window, AboutDialog, (LPARAM)&info);
    while (info.FrameCount)
        DestroyIcon(info.Frames[--info.FrameCount]);
}

static void ShowTrayMenu(HWND window)
{
    HMENU menu;
    POINT mouse;

    if (!IsWindowEnabled(window))
        return;
    if (!command.Process) {
        Refresh();
        if (nt4Windows) ReadStartupDrives();
    }
    menu = CreatePopupMenu();
    if (!menu)
        return;
    if (command.Process) {
        AppendMenuA(menu, MF_STRING | MF_GRAYED, 0, TR(WORKING));
        AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    }
    AppendTrayDrives(menu);
    AppendMenuA(menu, MF_SEPARATOR, 0, NULL);
    AppendTraySettings(menu);
    AppendMenuWithIcon(menu, MF_STRING | (command.Process ? MF_GRAYED : MF_ENABLED),
                       IDM_ABOUT, TR(ABOUT), RCD_MENU_ICON_ABOUT);
    AppendMenuWithIcon(menu, MF_STRING | (command.Process ? MF_GRAYED : MF_ENABLED),
                       IDM_EXIT, TR(EXIT), RCD_MENU_ICON_EXIT);
    menuFont = CreateTrayMenuFont();
    GetCursorPos(&mouse);
    SetForegroundWindow(window);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, mouse.x, mouse.y, 0, window, NULL);
    PostMessageA(window, WM_NULL, 0, 0);
    DestroyMenu(menu);
    menuIconCount = 0;
    if (menuFont) {
        DeleteObject(menuFont);
        menuFont = NULL;
    }
}

static void ReadLastImageDirectory(void)
{
    HKEY key;
    DWORD type, size;

    if (RegOpenKeyExA(HKEY_CURRENT_USER, RCD_TRAY_KEY, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return;
    size = sizeof(lastImageDirectory);
    if (RegQueryValueExA(key, RCD_TRAY_IMAGE_DIR, NULL, &type,
                        (LPBYTE)lastImageDirectory, &size) != ERROR_SUCCESS ||
        type != REG_SZ || !size || size > sizeof(lastImageDirectory) || lastImageDirectory[size - 1])
        lastImageDirectory[0] = 0;
    RegCloseKey(key);
}

static void RememberImageDirectory(const OPENFILENAMEA *file)
{
    HKEY key;
    UINT length;

    length = file->nFileOffset;
    if (!length || length >= file->nMaxFile)
        return;
    /* Keep the trailing backslash for drive roots. */
    if (length > 3 && file->lpstrFile[length - 1] == '\\')
        --length;
    lstrcpynA(lastImageDirectory, file->lpstrFile, length + 1);
    if (RegCreateKeyExA(HKEY_CURRENT_USER, RCD_TRAY_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, NULL, &key, NULL) == ERROR_SUCCESS) {
        RegSetValueExA(key, RCD_TRAY_IMAGE_DIR, 0, REG_SZ,
                       (const BYTE *)lastImageDirectory, length + 1);
        RegCloseKey(key);
    }
}

static BOOL ChooseImage(HWND window, char *path)
{
    OPENFILENAMEA file;
    DWORD error;

    ClearMemory(&file, sizeof(file));
    file.lStructSize = RCD_OPENFILENAME_V4_SIZE;
    file.hwndOwner = window;
    file.lpstrFilter = TR(IMAGE_FILTER);
    file.nFilterIndex = 1;
    file.lpstrFile = path;
    file.nMaxFile = MAX_PATH;
    /* A remembered folder may have been moved or deleted since the
     * previous session. Never pass an invalid path to the Win9x common
     * file dialog: Explorer can show a confusing missing-folder alert. */
    if (lastImageDirectory[0]) {
        DWORD attrs;
        attrs = GetFileAttributesA(lastImageDirectory);
        if (attrs == 0xFFFFFFFFUL || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            lastImageDirectory[0] = 0;
    }
    file.lpstrInitialDir = lastImageDirectory[0] ? lastImageDirectory : NULL;
    file.lpstrTitle = TR(CHOOSE);
    file.Flags = OFN_EXPLORER | OFN_HIDEREADONLY | OFN_FILEMUSTEXIST |
                 OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NODEREFERENCELINKS;
    path[0] = 0;
    if (GetOpenFileNameA(&file)) {
        RememberImageDirectory(&file);
        return TRUE;
    }
    error = CommDlgExtendedError();
    if (error)
        ErrorMessage(window, TR(CHOOSE_ERROR), error);
    return FALSE;
}

static void OpenDisc(HWND window, DWORD letter)
{
    char root[] = "E:\\";
    HINSTANCE result;

    root[0] = (char)('A' + letter);
    result = ShellExecuteA(window, "explore", root, NULL, root, SW_SHOWNORMAL);
    if ((DWORD)result <= 32)
        ErrorMessage(window, TR(OPEN_ERROR), (DWORD)result);
}

static void ReleaseLog(void)
{
    if (command.Log && command.Log != INVALID_HANDLE_VALUE)
        CloseHandle(command.Log);
    command.Log = NULL;
    if (command.LogPath[0])
        DeleteFileA(command.LogPath);
    command.LogPath[0] = 0;
}

static BOOL RunProcess(HWND window, UINT action, DWORD letter, char *line)
{
    PROCESS_INFORMATION process;
    char folder[MAX_PATH];
    DWORD error;

    /* Watch the child only while it is running. */
    if (!SetTimer(window, COMMAND_TIMER, 125, NULL)) {
        ErrorMessage(window, TR(MONITOR_ERROR), GetLastError());
        return FALSE;
    }
    /* Keep the CLI working directory beside the GUI. */
    lstrcpynA(folder, cliPath, lstrlenA(cliPath) - sizeof("RetroCD.exe") + 2);
    /* NT4: do not inherit ANY GUI handles. The CLI opens its own log.
     * Win95 can hang starting a hidden console with redirected handles;
     * retain the existing Win9x launch and redirection. */
    if (!RcdGuiCreateCli(nt4Windows, cliPath, line, folder, command.Log, &process)) {
        error = GetLastError();
        KillTimer(window, COMMAND_TIMER);
        ErrorMessage(window, TR(CLI_ERROR), error);
        return FALSE;
    }
    CloseHandle(process.hThread);
    command.Process = process.hProcess;
    command.Action = action;
    command.Letter = letter;
    return TRUE;
}

static BOOL StartCommand(HWND window, UINT action, const char *verb,
                         DWORD letter, const char *image)
{
    char temp[MAX_PATH];
    char line[MAX_PATH * 3 + 64];
    DWORD size;
    SECURITY_ATTRIBUTES security;

    size = GetTempPathA(sizeof(temp), temp);
    if (!size || size >= sizeof(temp) || !GetTempFileNameA(temp, "RCD", 0, command.LogPath)) {
        ErrorMessage(window, TR(CREATE_LOG_ERROR), GetLastError());
        return FALSE;
    }
    if (!nt4Windows) {
        security.nLength = sizeof(security);
        security.lpSecurityDescriptor = NULL;
        security.bInheritHandle = TRUE;
        command.Log = CreateFileA(command.LogPath, GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        if (command.Log == INVALID_HANDLE_VALUE) {
            size = GetLastError();
            ReleaseLog();
            ErrorMessage(window, TR(OPEN_LOG_ERROR), size);
            return FALSE;
        }
    }

    if (!RcdGuiBuildCommand(line, sizeof(line), cliPath,
                            nt4Windows ? command.LogPath : NULL,
                            verb, letter, image)) {
        ReleaseLog();
        ErrorMessage(window, TR(CLI_ERROR), ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    if (RunProcess(window, action, letter, line)) {
        /* MOUNT already has its own CLI worker process.  Begin the tray
         * animation without querying IOS while it is changing media. */
        if (action == IDM_MOUNT &&
            (trayFrame == RCD_ICON_EMPTY || trayAnimation == TRAY_UNMOUNTING))
            AnimateTrayDisc(window, TRUE);
        return TRUE;
    }
    ReleaseLog();
    return FALSE;
}

static void FinishCommand(HWND window)
{
    DWORD result;
    DWORD bytes;
    DWORD letter;
    UINT action;
    char details[1024], diagnostic[MAX_PATH], message[1024], extra[MAX_PATH+80];

    if (!command.Process || WaitForSingleObject(command.Process, 0) == WAIT_TIMEOUT)
        return;
    if (!GetExitCodeProcess(command.Process, &result))
        result = 1;
    action = command.Action;
    letter = command.Letter;

    /* The isolated NT child has exited and closed its own output file. */
    if (nt4Windows)
        command.Log = CreateFileA(command.LogPath, GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_EXISTING, 0, NULL);
    details[0] = 0;
    if (command.Log && command.Log != INVALID_HANDLE_VALUE && SetFilePointer(command.Log, 0, NULL, FILE_BEGIN) != 0xFFFFFFFFUL &&
        ReadFile(command.Log, details, sizeof(details) - 1, &bytes, NULL))
        details[bytes] = 0;

    KillTimer(window, COMMAND_TIMER);
    CloseHandle(command.Process);
    command.Process = NULL;
    diagnostic[0] = 0;
    /* Keep the complete ASCII log for failed commands, not as dialog text. */
    if (result && details[0]) {
        lstrcpynA(diagnostic, command.LogPath, sizeof(diagnostic));
        command.LogPath[0] = 0;
    }
    ReleaseLog();
    Refresh();
    if (nt4Windows) ReadStartupDrives();
    if (action == IDM_MOUNT || action == IDM_UNMOUNT || action == IDM_REMOVE)
        PollDriveActivity(window);

    if (result) {
        lstrcpynA(message, rcdText[RcdGuiFailureText(action, details)], sizeof(message));
        if (RcdGuiFormat(extra, sizeof(extra), TR(EXIT_CODE), NULL, result)) {
            lstrcatA(message, "\r\n");
            lstrcatA(message, extra);
        }
        if (diagnostic[0] && RcdGuiFormat(extra, sizeof(extra), TR(DIAGNOSTIC_LOG), diagnostic, 0) &&
            lstrlenA(message)+lstrlenA(extra)+5 < sizeof(message)) {
            lstrcatA(message, "\r\n\r\n");
            lstrcatA(message, extra);
        }
        MessageBoxA(window, message, TR(COMMAND_FAILED), MB_OK | MB_ICONEXCLAMATION);
    } else if (action == IDM_AUTORUN) {
        MessageBoxA(window, rcdText[RcdGuiAutoRunText(nt4Windows, details)], TR(AUTORUN_TITLE),
                    MB_OK | MB_ICONINFORMATION);
    } else if ((action == IDM_ADD || action == IDM_RESTORE_DRIVE) && !UsableDrive(FindDrive(letter))) {
        wsprintfA(details, TR(DRIVE_NOT_READY), (int)('A' + letter));
        MessageBoxA(window, details, TR(DRIVE_TITLE), MB_OK | MB_ICONINFORMATION);
    } else if (action == IDM_REMOVE && !nt4Windows && (startupDrives.KeepMask & (1UL << letter))) {
        SaveStartupDrives(window, startupDrives.KeepMask & ~(1UL << letter), startupDrives.AudioLetter);
    }
    if (action == IDM_RESTORE_DRIVE)
        PostMessageA(window, WM_RESTORE_DRIVES, 0, 0);
}

static void AddDrive(HWND window, DWORD letter)
{
    if (CanAddDrive() && letter < LETTER_COUNT && (freeLetters & (1UL << letter)))
        StartCommand(window, IDM_ADD, "ADD", letter, NULL);
}

static void RestoreNextDrive(HWND window)
{
    DWORD letter;

    if (command.Process)
        return;
    while ((letter = RcdTrayNextRestore(&pendingRestore, freeLetters)) < LETTER_COUNT) {
        if (CanAddDrive()) {
            StartCommand(window, IDM_RESTORE_DRIVE, "ADD", letter, NULL);
            if (command.Process)
                return;
        }
    }
    letter = startupDrives.AudioLetter;
    if (letter < LETTER_COUNT && UsableDrive(FindDrive(letter)))
        SelectAudioDrive(window, letter);
}

/* Serialize NT keep changes with explicit CLI REMOVE. The mutex is
 * never held while starting or waiting for the CLI. */
static void ToggleKeepDrive(HWND window,DWORD letter)
{
    HANDLE mutex;
    DWORD wait;
    static RCD_UNIT_TABLE current;
    DWORD occupied,i;
    if(!nt4Windows){
        SaveStartupDrives(window,startupDrives.KeepMask^(1UL<<letter),AudioDriveLetter());
        return;
    }
    mutex=CreateMutexA(NULL,FALSE,RCD_NT_POOL_MUTEX);
    if(!mutex){ErrorMessage(window,TR(SAVE_DRIVES_ERROR),GetLastError());return;}
    wait=WaitForSingleObject(mutex,0);
    if(wait!=WAIT_OBJECT_0 && wait!=WAIT_ABANDONED){
        CloseHandle(mutex);ErrorMessage(window,TR(SAVE_DRIVES_ERROR),ERROR_BUSY);return;
    }
    if(RcdGuiNtReadLocked(&current,&occupied)){
        for(i=0;i<RCD_MAX_UNITS;++i)if(current.Units[i].Active &&
            current.Units[i].ActualLetter==letter)break;
        if(i<RCD_MAX_UNITS){
            ReadStartupDrives();
            SaveStartupDrives(window,startupDrives.KeepMask^(1UL<<letter),AudioDriveLetter());
        }
    }
    ReleaseMutex(mutex);CloseHandle(mutex);
}

static void HandleDriveAction(HWND window, UINT action, const RCD_UNIT_INFO *unit)
{
    DWORD letter;
    UINT flags;
    char path[MAX_PATH];
    char prompt[96];

    if (command.Process || removeConfirming || !UsableDrive(unit))
        return;
    letter = DisplayLetter(unit);
    switch (action) {
    case IDM_MOUNT:
        if (ChooseImage(window, path))
            StartCommand(window, action, "MOUNT", letter, path);
        break;
    case IDM_UNMOUNT:
        if (unit->Present)
            StartCommand(window, action, "UNMOUNT", letter, NULL);
        break;
    case IDM_OPEN:
        if (unit->Present)
            OpenDisc(window, letter);
        break;
    case IDM_AUTORUN:
        flags = AutoRunFlags(letter);
        if (!(flags & MF_GRAYED))
            StartCommand(window, action, (flags & MF_CHECKED) ? "AUTORUN OFF" : "AUTORUN ON",
                         letter, NULL);
        break;
    case IDM_AUDIO_CD:
        if (SelectAudioDrive(window, letter) && startupDrives.KeepMask)
            SaveStartupDrives(window, startupDrives.KeepMask, letter);
        break;
    case IDM_KEEP_DRIVE:
        ToggleKeepDrive(window,letter);
        break;
    case IDM_REMOVE:
        wsprintfA(prompt, TR(REMOVE_PROMPT), (int)('A' + letter));
        removeConfirming = nt4Windows;
        flags = MessageBoxA(window, prompt, "RetroCD", MB_YESNO | MB_DEFBUTTON2 |
                            MB_ICONQUESTION);
        removeConfirming = FALSE;
        if (flags == IDYES)
            StartCommand(window, action, "REMOVE", letter, NULL);
        break;
    }
}

static void HandleTrayDriveCommand(HWND window, UINT id)
{
    DWORD letter;
    UINT action;

    letter = HIBYTE(id) - 1;
    action = LOBYTE(id);
    if (letter < FIRST_LETTER || letter >= LETTER_COUNT || command.Process || removeConfirming)
        return;
    Refresh();
    if (action == IDM_ADD)
        AddDrive(window, letter);
    else
        HandleDriveAction(window, action, FindDrive(letter));
}

static LRESULT CALLBACK TrayWindow(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    UINT id;

    if (taskbarCreated && message == taskbarCreated) {
        ChangeTrayIcon(window, NIM_ADD);
        return 0;
    }

    switch (message) {
    case WM_MEASUREITEM:
        if (MeasureTrayMenuItem(window, (MEASUREITEMSTRUCT *)lParam))
            return TRUE;
        break;
    case WM_DRAWITEM:
        if (DrawTrayMenuItem((const DRAWITEMSTRUCT *)lParam))
            return TRUE;
        break;
    case WM_RESTORE_DRIVES:
        RestoreNextDrive(window);
        return 0;
    case WM_TRAY:
        if (wParam == TRAY_ICON_ID &&
            (lParam == WM_LBUTTONUP || lParam == WM_RBUTTONUP))
            ShowTrayMenu(window);
        return 0;
    case WM_TIMER:
        if (wParam == COMMAND_TIMER)
            FinishCommand(window);
        else if (wParam == ACTIVITY_TIMER) {
            /* Avoid competing synchronous control IOCTLs while RetroCD.exe
             * is changing the drive.  COMMAND_TIMER and ANIMATION_TIMER
             * remain active; FinishCommand samples the settled media. */
            if (!command.Process && !removeConfirming)
                PollDriveActivity(window);
        }
        else if (wParam == ANIMATION_TIMER)
            AdvanceTrayAnimation(window);
        return 0;
    case WM_COMMAND:
        id = LOWORD(wParam);
        if (id == IDM_LANGUAGE_SYSTEM || id == IDM_LANGUAGE_ENGLISH) {
            ChangeTrayLanguage(window, id);
            return 0;
        }
        if (HIBYTE(id)) {
            HandleTrayDriveCommand(window, id);
            return 0;
        }
        switch (id) {
        case IDM_START_WINDOWS:
            ChangeGuiStartup(window);
            return 0;
        case IDM_ABOUT:
            if (!command.Process) {
                ShowAbout(window);
                if (pendingRestore)
                    PostMessageA(window, WM_RESTORE_DRIVES, 0, 0);
            }
            return 0;
        case IDM_EXIT:
            SendMessageA(window, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    case WM_CLOSE:
        if (!command.Process)
            DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        ChangeTrayIcon(window, NIM_DELETE);
        ReleaseLog();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(window, message, wParam, lParam);
}

void WINAPI RcdEntry(void)
{
    HANDLE lock;
    DWORD length;
    char *leaf;
    WNDCLASSA windowClass;
    HWND window;
    MSG message;
    int result;
    int attempt;
    unsigned frame;

    ReadTrayLanguage();
    lock = CreateMutexA(NULL, FALSE, INSTANCE_NAME);
    if (!lock)
        ExitProcess(1);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(lock);
        ExitProcess(0);
    }

    taskbarCreated = RegisterWindowMessageA("TaskbarCreated");
    length = GetModuleFileNameA(NULL, cliPath, sizeof(cliPath));
    leaf = cliPath + (length < sizeof(cliPath) ? length : 0);
    while (leaf > cliPath && leaf[-1] != '\\')
        --leaf;
    if (leaf == cliPath || (DWORD)(leaf - cliPath) + sizeof("RetroCD.exe") > sizeof(cliPath)) {
        MessageBoxA(NULL, TR(APP_FOLDER_ERROR), "RetroCD",
                    MB_OK | MB_ICONEXCLAMATION);
        if (lock)
            CloseHandle(lock);
        ExitProcess(1);
    }
    lstrcpyA(leaf, "RetroCD.exe");

    length = GetVersion();
    legacyWindows = (length & 0x80000000UL) != 0;
    nt4Windows = !legacyWindows && LOBYTE(LOWORD(length)) == 4;
    if (nt4Windows)
        ntPrivilege = RcdNtEnableLoadPrivilege();
    Refresh();
    /* The optional logon tray may start while the one-shot NT boot
     * service is still resetting the pool. Do not start a reset here. */
    if (nt4Windows && ntPrivilege && driverInstalled) {
        for (attempt = 0; !driverReady && attempt < 120; ++attempt) {
            Sleep(250);
            Refresh();
        }
    }
    if (!driverReady) {
        if (nt4Windows && driverInstalled && !ntPrivilege)
            ErrorMessage(NULL, TR(DRIVER_STOPPED), ERROR_ACCESS_DENIED);
        else
            MessageBoxA(NULL, driverInstalled ?
                        TR(DRIVER_STOPPED) :
                        TR(DRIVER_MISSING),
                        "RetroCD", MB_OK | MB_ICONEXCLAMATION);
        if (lock)
            CloseHandle(lock);
        ExitProcess(1);
    }
    startupDrives.AudioLetter = RCD_LETTER_AUTO;
    ReadStartupDrives();
    ReadLastImageDirectory();
    if (!nt4Windows)
        CreateTrayMenuIcons();
    for (frame = 0; frame < RCD_ICON_FRAMES; ++frame) {
        DWORD icon[(sizeof(rcdIconHeader16) + sizeof(rcdIcon16[0])) / sizeof(DWORD)];

        unsigned word;
        unsigned headerWords = sizeof(rcdIconHeader16) / sizeof(DWORD);

        for (word = 0; word < headerWords; ++word)
            icon[word] = rcdIconHeader16[word];
        for (word = 0; word < sizeof(rcdIcon16[0]) / sizeof(DWORD); ++word)
            icon[headerWords + word] = rcdIcon16[frame][word];
        trayIcons[frame] = CreateIconFromResourceEx((PBYTE)icon, sizeof(icon),
                            TRUE, 0x00030000, 16, 16, 0);
        if (!trayIcons[frame])
            break;
    }
    ClearMemory(&windowClass, sizeof(windowClass));
    windowClass.lpfnWndProc = TrayWindow;
    windowClass.hInstance = GetModuleHandleA(NULL);
    windowClass.lpszClassName = INSTANCE_NAME;
    window = NULL;
    if (RegisterClassA(&windowClass)) {
        window = CreateWindowExA(WS_EX_TOOLWINDOW, INSTANCE_NAME, "RetroCD", WS_POPUP,
                                 0, 0, 0, 0, NULL, NULL, windowClass.hInstance, NULL);
    }

    result = -1;
    if (!window) {
        ErrorMessage(NULL, TR(START_ERROR), GetLastError());
    } else if (frame != RCD_ICON_FRAMES || !ChangeTrayIcon(window, NIM_ADD)) {
        MessageBoxA(NULL, TR(TRAY_ERROR), "RetroCD",
                    MB_OK | MB_ICONEXCLAMATION);
    } else {
        PollDriveActivity(window);
        pendingRestore = startupDrives.KeepMask & freeLetters;
        if (pendingRestore)
            PostMessageA(window, WM_RESTORE_DRIVES, 0, 0);
        while ((result = GetMessageA(&message, NULL, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageA(&message);
        }
    }
    if (window && IsWindow(window))
        DestroyWindow(window);
    while (frame)
        DestroyIcon(trayIcons[--frame]);
    for (frame = 0; frame < RCD_MENU_ICON_COUNT; ++frame) {
        if (menuIcons[frame]) DestroyIcon(menuIcons[frame]);
        if (disabledMenuIcons[frame]) DestroyIcon(disabledMenuIcons[frame]);
    }
    if (lock)
        CloseHandle(lock);
    ExitProcess(result == -1 ? 1 : 0);
}
