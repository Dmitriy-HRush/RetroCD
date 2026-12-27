/* Windows 95: remove obsolete IOS Bridge enumeration only when no RCDBUS
 * root installation exists. This is for upgrading from old uninstallers
 * which left Enum\PCI\RCDPRT...\<instance> behind.  Never touch other
 * PCI/SCSI devices or an active/installed RCDBUS subtree.
 */
#ifndef RCD_WIN95_ENUM_FIX_H
#define RCD_WIN95_ENUM_FIX_H

#include <windows.h>
#include <stdio.h>

static int Rcd95RegStringEqual(HKEY key, const char *value, const char *want)
{
    BYTE data[256];
    DWORD type;
    DWORD cb;
    LONG rc;
    type = 0;
    cb = sizeof(data) - 1;
    rc = RegQueryValueExA(key, value, NULL, &type, data, &cb);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return 0;
    data[cb] = 0;
    return lstrcmpiA((const char *)data, want) == 0;
}

static int Rcd95RegStringStarts(HKEY key, const char *value, const char *want)
{
    BYTE data[256];
    DWORD type;
    DWORD cb;
    LONG rc;
    const char *a;
    unsigned char x;
    unsigned char y;

    type = 0;
    cb = sizeof(data) - 1;
    rc = RegQueryValueExA(key, value, NULL, &type, data, &cb);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ))
        return 0;
    data[cb] = 0;
    a = (const char *)data;
    while (*want) {
        if (!*a) return 0;
        x = (unsigned char)*a++;
        y = (unsigned char)*want++;
        if (x >= 'a' && x <= 'z') x = (unsigned char)(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = (unsigned char)(y - 'a' + 'A');
        if (x != y) return 0;
    }
    return 1;
}

static int Rcd95OwnPdrEnumInstance(HKEY key)
{
    return Rcd95RegStringEqual(key, "Mfg", "RetroCD Project") &&
           Rcd95RegStringEqual(key, "Class", "SCSIAdapter") &&
           Rcd95RegStringStarts(key, "DeviceDesc", "RetroCD IOS Bridge ");
}

static LONG Rcd95DeleteKeyTree(HKEY parent, const char *subkey, int depth)
{
    HKEY key;
    LONG rc;
    DWORD size;
    char name[256];

    if (depth > 8) return ERROR_INVALID_DATA;
    rc = RegOpenKeyExA(parent, subkey, 0, KEY_READ | KEY_WRITE, &key);
    if (rc != ERROR_SUCCESS) return rc;
    for (;;) {
        size = sizeof(name);
        rc = RegEnumKeyExA(key, 0, name, &size, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(key);
            return rc;
        }
        rc = Rcd95DeleteKeyTree(key, name, depth + 1);
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(key);
            return rc;
        }
    }
    RegCloseKey(key);
    return RegDeleteKeyA(parent, subkey);
}

static int Rcd95PurgeOfflineIosEnum(int *removed)
{
    static const char *paths[2] = {
        "Enum\\PCI\\RCDPRT&0&0&0",
        "Enum\\PCI\\RCDPRT&0000"
    };
    HKEY root;
    HKEY parent;
    HKEY child;
    LONG rc;
    DWORD count;
    DWORD i;
    DWORD nameLen;
    char name[256];
    int p;

    *removed = 0;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum\\Root\\RCDBUS\\0000", 0,
                       KEY_READ, &root);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(root);
        return 1;  /* Existing installation: do not alter live PnP state. */
    }
    if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_PATH_NOT_FOUND) return 0;

    for (p = 0; p < 2; ++p) {
        rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, paths[p], 0,
                           KEY_READ | KEY_WRITE, &parent);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) continue;
        if (rc != ERROR_SUCCESS) return 0;
        count = 0;
        rc = RegQueryInfoKeyA(parent, NULL, NULL, NULL, &count, NULL,
                              NULL, NULL, NULL, NULL, NULL, NULL);
        if (rc != ERROR_SUCCESS) { RegCloseKey(parent); return 0; }
        i = count;
        while (i > 0) {
            --i;
            nameLen = sizeof(name);
            rc = RegEnumKeyExA(parent, i, name, &nameLen, NULL, NULL,
                               NULL, NULL);
            if (rc != ERROR_SUCCESS) { RegCloseKey(parent); return 0; }
            rc = RegOpenKeyExA(parent, name, 0, KEY_READ, &child);
            if (rc != ERROR_SUCCESS) { RegCloseKey(parent); return 0; }
            if (Rcd95OwnPdrEnumInstance(child)) {
                RegCloseKey(child);
                rc = Rcd95DeleteKeyTree(parent, name, 0);
                if (rc != ERROR_SUCCESS) {
                    printf("ERROR: cannot remove old IOS Enum key %s\\%s (%ld).\n",
                           paths[p], name, rc);
                    RegCloseKey(parent);
                    return 0;
                }
                ++*removed;
            } else {
                RegCloseKey(child);
            }
        }
        RegCloseKey(parent);
    }
    return 1;
}

#endif
