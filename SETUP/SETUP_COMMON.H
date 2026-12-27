#ifndef RCD_SETUP_COMMON_H
#define RCD_SETUP_COMMON_H
/* Common ANSI setup helpers. Preserve path capacity and API fallback rules. */
static int JoinPath(char *out, DWORD cch, const char *dir, const char *name)
{
    DWORD need;

    need = (DWORD)lstrlenA(dir) + (DWORD)lstrlenA(name) + 2;
    if (need > cch) return 0;
    lstrcpyA(out, dir);
    lstrcatA(out, name);
    return 1;
}

static int RcdGetWindowsDirectory(char *path, DWORD capacity)
{
    UINT length = GetWindowsDirectoryA(path, capacity);
    return length != 0 && length < capacity;
}

static FARPROC RcdGetProc2(HMODULE mod, const char *a, const char *b)
{
    FARPROC proc;
    proc = GetProcAddress(mod, a);
    if (!proc && b) proc = GetProcAddress(mod, b);
    return proc;
}

#endif
