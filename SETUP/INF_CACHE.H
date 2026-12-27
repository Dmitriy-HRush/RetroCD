/* RetroCD Win9x cleanup of verified cached driver INF copies.
 *
 * Win95/98/ME can retain third-party driver INFs in INF\Other;
 * earlier Win95 builds also use INF\OEM*.INF.  The old RetroCD uninstaller
 * removed INF\RcdPrt.inf, but did not examine those independent copies.
 * The next PnP enumeration could therefore select an obsolete descriptor.
 *
 * Safety: never remove a file unless its CONTENT simultaneously identifies
 * RetroCD Project, our RCDPRT PnP ID, and our RcdPrt.pdr port driver.  Never
 * delete the global Windows INF indices or unrelated OEM INF files.
 * Only call while the device is not being newly enumerated (before Install
 * creates the root, or after Uninstall has removed the PnP subtree).
 */
#ifndef RCD_INF_CACHE_H
#define RCD_INF_CACHE_H

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RCD_CACHE_INF_MAX_BYTES 65536UL
#define RCD_CACHE_INF_MAX_COPIES 32UL

static char RcdCacheUpperAscii(char c)
{
    if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
    return c;
}

static int RcdCacheContainsAscii(const char *text, const char *pattern)
{
    const char *a;
    const char *b;
    while (*text) {
        a = text;
        b = pattern;
        while (*a && *b && RcdCacheUpperAscii(*a) == RcdCacheUpperAscii(*b)) {
            ++a;
            ++b;
        }
        if (*b == 0) return 1;
        ++text;
    }
    return 0;
}

/* Recognize existing RetroCD INF metadata (not live driver state).
 * 1=owned INF, 0=other content, -1=read failure. */
static int RcdCacheIsOwnDriverInf(const char *path, int pdr)
{
    HANDLE file;
    DWORD size;
    DWORD got;
    char *content;
    int match;

    file = CreateFileA(path, GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return -1;
    size = GetFileSize(file, NULL);
    if (size == 0xFFFFFFFFUL) {
        CloseHandle(file);
        return -1;
    }
    if (size == 0 || size > RCD_CACHE_INF_MAX_BYTES) {
        CloseHandle(file);
        return 0;
    }
    content = (char *)malloc((size_t)size + 1U);
    if (content == NULL) {
        CloseHandle(file);
        return -1;
    }
    got = 0;
    if (!ReadFile(file, content, size, &got, NULL) || got != size) {
        free(content);
        CloseHandle(file);
        return -1;
    }
    content[size] = 0;
    match = RcdCacheContainsAscii(content, "RetroCD Project");
    if (pdr) {
        match = match &&
                RcdCacheContainsAscii(content, "*RCDPRT&") &&
                RcdCacheContainsAscii(content, "RcdPrt.pdr");
    } else {
        match = match &&
                RcdCacheContainsAscii(content, "RCD_BUS.Install") &&
                RcdCacheContainsAscii(content, "RCDBUS") &&
                RcdCacheContainsAscii(content, "RcdBus.sys");
    }
    free(content);
    CloseHandle(file);
    return match;
}

static int RcdCacheIsOwnPdrInf(const char *path)
{
    return RcdCacheIsOwnDriverInf(path, 1);
}

static int RcdCacheIsOwnBusInf(const char *path)
{
    return RcdCacheIsOwnDriverInf(path, 0);
}

static int RcdCacheJoin(char *out, DWORD capacity,
                        const char *left, const char *right)
{
    if ((DWORD)lstrlenA(left) + (DWORD)lstrlenA(right) + 1 > capacity)
        return 0;
    lstrcpyA(out, left);
    lstrcatA(out, right);
    return 1;
}

static int RcdCacheDeleteOne(const char *path)
{
    DWORD attrs;
    attrs = GetFileAttributesA(path);
    if (attrs == 0xFFFFFFFFUL) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) return 0;
    if (attrs & (FILE_ATTRIBUTE_READONLY |
                 FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))
        if (!SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL)) return 0;
    return DeleteFileA(path) ? 1 : 0;
}

/* Re-enumerate after each deletion: Win95 FindNextFile does not promise a
 * stable view when files are removed during the directory scan. */
static int RcdCachePurgePattern(const char *mask, int *deleted, int allDrivers)
{
    char folder[MAX_PATH];
    char path[MAX_PATH];
    char compiled[MAX_PATH];
    char *slash;
    char *extension;
    WIN32_FIND_DATAA fd;
    HANDLE search;
    DWORD attempt;
    DWORD last;
    int match;
    int found;

    lstrcpynA(folder, mask, sizeof(folder));
    slash = strrchr(folder, '\\');
    if (!slash) return 0;
    slash[1] = 0;

    for (attempt = 0; attempt <= RCD_CACHE_INF_MAX_COPIES; ++attempt) {
        search = FindFirstFileA(mask, &fd);
        if (search == INVALID_HANDLE_VALUE) {
            last = GetLastError();
            return last == ERROR_FILE_NOT_FOUND ||
                   last == ERROR_PATH_NOT_FOUND;
        }
        found = 0;
        last = ERROR_NO_MORE_FILES;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!RcdCacheJoin(path, sizeof(path), folder, fd.cFileName)) {
                FindClose(search);
                return 0;
            }
            match = RcdCacheIsOwnPdrInf(path);
            if (match == 0 && allDrivers)
                match = RcdCacheIsOwnBusInf(path);
            if (match < 0) {
                printf("ERROR: cannot inspect cached INF %s.\n", path);
                FindClose(search);
                return 0;
            }
            if (match == 1) {
                found = 1;
                break;
            }
        } while (FindNextFileA(search, &fd));
        if (!found) last = GetLastError();
        FindClose(search);

        if (!found) {
            if (last != ERROR_NO_MORE_FILES) return 0;
            return 1;
        }
        if (attempt == RCD_CACHE_INF_MAX_COPIES) break;
        /* Remove only the corresponding compiled copy, before losing
         * the INF that proves ownership. */
        lstrcpynA(compiled, path, sizeof(compiled));
        extension = strrchr(compiled, '.');
        if (extension) {
            lstrcpyA(extension, ".PNF");
            if (!RcdCacheDeleteOne(compiled)) {
                printf("ERROR: cannot remove obsolete RetroCD PNF %s.\n", compiled);
                return 0;
            }
        }
        if (!RcdCacheDeleteOne(path)) {
            printf("ERROR: cannot remove obsolete RetroCD INF %s.\n", path);
            return 0;
        }
        ++*deleted;
    }

    printf("ERROR: more than %lu cached RetroCD INF copies; stopped.\n",
           (unsigned long)RCD_CACHE_INF_MAX_COPIES);
    return 0;
}

static int RcdPurgeCachedPdrInfs95(const char *winDir, int *deleted)
{
    char mask[MAX_PATH];
    *deleted = 0;
    if (!RcdCacheJoin(mask, sizeof(mask), winDir, "\\INF\\OTHER\\*.INF") ||
        !RcdCachePurgePattern(mask, deleted, 0)) return 0;
    if (!RcdCacheJoin(mask, sizeof(mask), winDir, "\\INF\\OEM*.INF") ||
        !RcdCachePurgePattern(mask, deleted, 0)) return 0;
    return 1;
}


/* Uninstall on Win95/98/ME: remove only RetroCD-owned PDR/BUS INF
 * copies and their same-named compiled PNF. Never delete global DRVDATA
 * or DRVIDX indices, unknown OEM driver INFs, or physical drive INFs. */
static int RcdPurgeCachedDriverInfsWin9x(const char *winDir, int *deleted)
{
    char mask[MAX_PATH];
    *deleted = 0;
    if (!RcdCacheJoin(mask, sizeof(mask), winDir, "\\INF\\OTHER\\*.INF") ||
        !RcdCachePurgePattern(mask, deleted, 1)) return 0;
    if (!RcdCacheJoin(mask, sizeof(mask), winDir, "\\INF\\OEM*.INF") ||
        !RcdCachePurgePattern(mask, deleted, 1)) return 0;
    return 1;
}

#endif /* RCD_INF_CACHE_H */
