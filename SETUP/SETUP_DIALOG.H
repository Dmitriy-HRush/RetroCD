/* Shared native setup UI for Windows 95/98/ME.
 * Keep dialog selection and localized strings in Install/Uninstall,
 * and leave console fallbacks in those programs.
 * Compatible with VC5 and the Win9x ANSI API. */
#ifndef RCD_SETUP_DIALOG_H
#define RCD_SETUP_DIALOG_H

#include <windows.h>
#include "..\CONTROL\NT_RUNTIME.H"

/* Match the legacy Win9x version checks exactly; do not accept NT. */
static int RcdSetupIsWin9xVersion(DWORD minor)
{
    OSVERSIONINFOA vi;

    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (!GetVersionExA(&vi)) return 0;
    return vi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
           vi.dwMajorVersion == 4 && vi.dwMinorVersion == minor;
}

static int RcdSetupUseNativeDialogs(void)
{
    OSVERSIONINFOA vi;

    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (!GetVersionExA(&vi)) return 0;
    if (vi.dwPlatformId == VER_PLATFORM_WIN32_NT) return 1;
    return vi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
           vi.dwMajorVersion == 4 &&
           (vi.dwMinorVersion == 0 || vi.dwMinorVersion == 10 ||
            vi.dwMinorVersion == 90);
}

static int RcdSetupConfirm(const char *message, const char *caption)
{
    return MessageBoxA(NULL, message, caption,
                       MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND) == IDYES;
}

static void RcdSetupShowResult(const char *message, const char *caption,
                               int isWarning)
{
    MessageBoxA(NULL, message, caption,
                MB_OK | MB_SETFOREGROUND |
                (isWarning ? MB_ICONEXCLAMATION : MB_ICONINFORMATION));
}

#endif /* RCD_SETUP_DIALOG_H */
