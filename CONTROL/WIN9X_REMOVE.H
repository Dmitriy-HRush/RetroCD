#ifndef RCD_WIN9X_REMOVE_H
#define RCD_WIN9X_REMOVE_H

/* CLI and the two setup tools share the same transaction protocol.
 * Win95 still uses its original request and adapter-refresh finish path.
 * Never retry a destructive START after an ambiguous result or timeout. */
static BOOL RcdRemoveDrive9x(HANDLE h, const void *request, DWORD bytes)
{
    OSVERSIONINFOA vi;
    DWORD got, token, result, started;

    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (!GetVersionExA(&vi))
        return FALSE;
    if (vi.dwPlatformId == VER_PLATFORM_WIN32_WINDOWS &&
        vi.dwMajorVersion == 4 && vi.dwMinorVersion == 0) {
        return DeviceIoControl(h, IOCTL_RCD_DRIVE_REMOVE,
                               (LPVOID)request, bytes, NULL, 0, &got, NULL);
    }

    if (!DeviceIoControl(h, IOCTL_RCD_DRIVE_REMOVE, (LPVOID)request, bytes,
                         &token, sizeof(token), &got, NULL))
        return FALSE;
    if (got != sizeof(token) || token == 0) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }

    started = GetTickCount();
    do {
        if (!DeviceIoControl(h, IOCTL_RCD_REMOVE_POLL, &token, sizeof(token),
                             &result, sizeof(result), &got, NULL))
            return FALSE;
        if (got != sizeof(result)) {
            SetLastError(ERROR_INVALID_DATA);
            return FALSE;
        }
        if (result == RCD_REMOVE_DONE)
            return TRUE;
        if (result != RCD_REMOVE_PENDING) {
            printf("IOS REMOVE result: %08lX\n", (unsigned long)result);
            if ((result & 0xFFFF0000UL) == RCD_REMOVE_DESTROY_FAILED ||
                (result & 0xFFFF0000UL) == RCD_REMOVE_UNCONFIRMED)
                puts("IOS REMOVE unconfirmed; reboot before further drive changes.");
            if (result == RCD_REMOVE_PERSIST_FAILED)
                puts("IOS removed the drive, but saving its configuration failed.");
            SetLastError((result & 0xFFFF0000UL) == RCD_REMOVE_QUERY_FAILED ?
                         ERROR_BUSY : ERROR_GEN_FAILURE);
            return FALSE;
        }
        Sleep(100);
    } while (GetTickCount() - started < 10000UL);

    /* A running IOS destroy cannot safely be abandoned or repeated. The
     * driver retains ownership and reaps on subsequent control requests. */
    puts("IOS REMOVE still pending; check RETROCD STATUS before retrying.");
    SetLastError(ERROR_BUSY);
    return FALSE;
}

#endif
