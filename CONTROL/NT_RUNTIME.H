#ifndef RCD_NT_RUNTIME_H
#define RCD_NT_RUNTIME_H

/* Return zero on Win9x, where the callers keep their original code path. */
static DWORD RcdNtMajorVersion(void)
{
    OSVERSIONINFOA version;

    ZeroMemory(&version, sizeof(version));
    version.dwOSVersionInfoSize = sizeof(version);
    if (!GetVersionExA(&version) ||
        version.dwPlatformId != VER_PLATFORM_WIN32_NT)
        return 0;
    return version.dwMajorVersion;
}

#endif
