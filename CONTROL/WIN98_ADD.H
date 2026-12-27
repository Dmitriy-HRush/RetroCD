#ifndef RCD_WIN98_ADD_H
#define RCD_WIN98_ADD_H

/* No legacy ADD fallback: an old BUS98 rejects the new IOCTL before it
 * can start the old adapter-refresh path. Exactly one START per command. */
static BOOL RcdAddDrive98(HANDLE h, const void *request, DWORD bytes)
{
    DWORD got, token, result, started;

    if (!DeviceIoControl(h, IOCTL_RCD_ADD_START, (LPVOID)request, bytes,
                         &token, sizeof(token), &got, NULL))
        return FALSE;
    if (got != sizeof(token) || token == 0) {
        SetLastError(ERROR_INVALID_DATA);
        return FALSE;
    }
    started = GetTickCount();
    do {
        if (!DeviceIoControl(h, IOCTL_RCD_ADD_POLL, &token, sizeof(token),
                             &result, sizeof(result), &got, NULL))
            return FALSE;
        if (got != sizeof(result)) {
            SetLastError(ERROR_INVALID_DATA);
            return FALSE;
        }
        if (result == RCD_ADD_DONE)
            return TRUE;
        if (result != RCD_ADD_PENDING) {
            printf("IOS ADD result: %08lX\n", (unsigned long)result);
            if ((result & 0xFFFF0000UL) == RCD_ADD_UNCERTAIN)
                puts("IOS ADD unconfirmed; reboot before further drive changes.");
            if (result == RCD_ADD_PERSIST_FAILED)
                puts("IOS registered the drive, but saving its configuration failed.");
            SetLastError(ERROR_GEN_FAILURE);
            return FALSE;
        }
        Sleep(100);
    } while (GetTickCount() - started < 10000UL);

    puts("IOS ADD still pending; check RETROCD STATUS before retrying.");
    SetLastError(ERROR_BUSY);
    return FALSE;
}

#endif
