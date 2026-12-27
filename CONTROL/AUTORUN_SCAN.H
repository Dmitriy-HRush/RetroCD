/* RetroCD D16: one-time AutoRun letter policy scan for Windows 95/98/ME.
 * Only existing NON-RetroCD CD-ROM drives are excluded from the target mask.
 * No background hook, no policy changes in ADD/MOUNT/REMOVE.
 */
#ifndef RCD_AUTORUN_SCAN_H
#define RCD_AUTORUN_SCAN_H

#define RCD_AR_FIRST_LETTER 4U   /* E: */
#define RCD_AR_LAST_LETTER 25U   /* Z: */
#define RCD_AR_MAX_UNITS 8
#define RCD_AR_CTL_UNIT_TABLE 0x00222018UL /* CTL_CODE(0x22,0x806,0,0) */

/* Exactly the public IOCTL_RCD_UNIT_TABLE ABI in RetroCD D15 (8 units). */
typedef struct _RCD_AR_UNIT_INFO {
    DWORD Target;
    DWORD Active;
    DWORD DesiredLetter;
    DWORD ActualLetter;
    DWORD Present;
    DWORD SectorCount;
    DWORD ReadCount;
    DWORD LastLba;
    DWORD LastBlocks;
    DWORD LastStatus;
    DWORD LastOpcode;
    DWORD LastIrql;
    WCHAR Path[260];
} RCD_AR_UNIT_INFO;
typedef struct _RCD_AR_UNIT_TABLE {
    DWORD Version;
    DWORD ActiveUnits;
    RCD_AR_UNIT_INFO Units[RCD_AR_MAX_UNITS];
} RCD_AR_UNIT_TABLE;

/* If the driver is not available yet (fresh Win95 install before reboot),
 * there cannot be an enumerated RetroCD letter on a clean system.
 * A failed query during UPDATE is reported; AUTO can be repeated after boot.
 */
static DWORD (*RcdArRetroLettersOverride)(int *queried);
static DWORD RcdArRetroLetters(int *queried)
{
    HANDLE h;
    RCD_AR_UNIT_TABLE table;
    DWORD bytes;
    DWORD mask;
    DWORD l;
    int i;

    if(RcdArRetroLettersOverride)return RcdArRetroLettersOverride(queried);
    *queried = 0;
    h = CreateFileA("\\\\.\\RetroCDDiag", GENERIC_READ | GENERIC_WRITE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    ZeroMemory(&table, sizeof(table));
    bytes = 0;
    if (!DeviceIoControl(h, RCD_AR_CTL_UNIT_TABLE,
                         NULL, 0, &table, sizeof(table), &bytes, NULL) ||
        bytes < sizeof(table)) {
        CloseHandle(h);
        return 0;
    }
    CloseHandle(h);
    *queried = 1;
    mask = 0;
    for (i = 0; i < RCD_AR_MAX_UNITS; i++) {
        if (!table.Units[i].Active) continue;
        l = table.Units[i].ActualLetter;
        if (l >= 26) l = table.Units[i].DesiredLetter;
        if (l >= RCD_AR_FIRST_LETTER && l <= RCD_AR_LAST_LETTER)
            mask |= (1UL << l);
    }
    return mask;
}

static int RcdArScan(DWORD *wantedMask, DWORD *physicalMask, int verbose)
{
    DWORD retroMask;
    DWORD occupied;
    DWORD wanted;
    DWORD physical;
    DWORD bit;
    DWORD l;
    UINT driveType;
    char root[4];
    const char *label;
    int queried;

    retroMask = RcdArRetroLetters(&queried);
    occupied = GetLogicalDrives();
    if (!occupied) {
        printf("AutoRun: GetLogicalDrives failed (error %lu).\n",
               (unsigned long)GetLastError());
        return 0;
    }
    wanted = 0;
    physical = 0;
    root[1] = ':'; root[2] = '\\'; root[3] = 0;
    if (verbose) {
        printf("AutoRun scan: E:..Z:; protect present non-RetroCD CD/DVD drives.\n");
        if (!queried)
            printf("AutoRun: RetroCD unit table unavailable; installed optical\n"
                   "         drives are protected. Rescan after driver activation.\n");
    }
    for (l = RCD_AR_FIRST_LETTER; l <= RCD_AR_LAST_LETTER; l++) {
        bit = 1UL << l;
        root[0] = (char)('A' + l);
        if (!(occupied & bit)) {
            driveType = DRIVE_NO_ROOT_DIR;
            label = "free";
        } else {
            driveType = GetDriveTypeA(root);
            if (retroMask & bit) label = "RetroCD";
            else if (driveType == DRIVE_CDROM) label = "other CD/DVD";
            else if (driveType == DRIVE_REMOTE) label = "network drive";
            else if (driveType == DRIVE_REMOVABLE) label = "removable drive";
            else if (driveType == DRIVE_FIXED) label = "fixed drive";
            else label = "other/unknown";
        }
        if ((occupied & bit) && driveType == DRIVE_CDROM &&
            !(retroMask & bit)) {
            physical |= bit;
        } else {
            wanted |= bit;
        }
        if (verbose) {
            printf("  %c: %-17s %s\n", (int)('A' + l), label,
                   (physical & bit) ? "PRESERVE existing AutoRun" :
                                      "disable AutoRun");
        }
    }
    if (verbose) {
        printf("AutoRun: planned disable mask: %08lX\n", wanted);
        printf("AutoRun: protected optical mask: %08lX\n", physical);
    }
    *wantedMask = wanted;
    *physicalMask = physical;
    return 1;
}

/* Reconcile ONLY the policy bits previously created by RetroCD.
 * Previously-existing user bans remain in place, even for physical drives.
 */
static int RcdArAutoConfigure(int verbose)
{
    DWORD wanted;
    DWORD physical;
    DWORD owner;
    DWORD stale;

    if (!RcdArScan(&wanted, &physical, verbose)) return 0;
    if (!RcdArReadValue(RCD_AR_OWNER_KEY, RCD_AR_OWNER_VAL,
                        &owner, NULL)) return 0;
    stale = owner & ~wanted;
    if (stale && !RcdArChange(stale, 0, verbose)) return 0;
    if (!RcdArChange(wanted, 1, verbose)) return 0;
    if (verbose)
        printf("AutoRun: settings stored. Restart Explorer/Windows ONCE to apply.\n"
               "AutoRun policy is not changed on drive ADD/MOUNT/REMOVE.\n");
    return 1;
}

#endif /* RCD_AUTORUN_SCAN_H */

