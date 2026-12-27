/* RetroCD GENERAL - fixed-layout unit/letter control ABI.
 * Included by Win95 BUS, Win98 BUS, RetroCD.exe, Uninstall.exe.
 * RCD_MOUNT_REQUEST is intentionally NOT here: Win95 appends AnsiPath
 * and Win98 has a shorter request. Never unify these without an ABI plan.
 * Requires ULONG, WCHAR and RCD_CONTROL_CODES.H.
 */
#ifndef RCD_GENERAL_UNIT_ABI_H
#define RCD_GENERAL_UNIT_ABI_H

#include "RCD_CONTROL_CODES.H"

typedef struct _RCD_DRIVE_REQUEST {
    ULONG Target;
    ULONG Letter;
} RCD_DRIVE_REQUEST, *PRCD_DRIVE_REQUEST;

typedef struct _RCD_UNIT_INFO {
    ULONG Target;
    ULONG Active;
    ULONG DesiredLetter;
    ULONG ActualLetter;
    ULONG Present;
    ULONG SectorCount;
    ULONG ReadCount;
    ULONG LastLba;
    ULONG LastBlocks;
    ULONG LastStatus;
    ULONG LastOpcode;
    ULONG LastIrql;
    WCHAR Path[RCD_MAX_PATH];
} RCD_UNIT_INFO, *PRCD_UNIT_INFO;

typedef struct _RCD_UNIT_TABLE {
    ULONG Version;
    ULONG ActiveUnits;
    RCD_UNIT_INFO Units[RCD_ABI_UNIT_COUNT];
} RCD_UNIT_TABLE, *PRCD_UNIT_TABLE;

/* Old VC/98DDK-compatible static layout checks, x86 Win9x. */
typedef char RCD_ABI_ASSERT_DRIVE_REQUEST_SIZE[(sizeof(RCD_DRIVE_REQUEST) == 8) ? 1 : -1];
typedef char RCD_ABI_ASSERT_UNIT_INFO_SIZE[(sizeof(RCD_UNIT_INFO) == 568) ? 1 : -1];
typedef char RCD_ABI_ASSERT_UNIT_TABLE_SIZE[(sizeof(RCD_UNIT_TABLE) == 4552) ? 1 : -1];

/* Field offsets are part of the shared CLI/driver/GUI contract. */
#include <stddef.h>
typedef char RCD_ABI_ASSERT_UNIT_PATH_OFFSET[(offsetof(RCD_UNIT_INFO, Path) == 48) ? 1 : -1];
typedef char RCD_ABI_ASSERT_UNIT_TABLE_OFFSET[(offsetof(RCD_UNIT_TABLE, Units) == 8) ? 1 : -1];

#endif /* RCD_GENERAL_UNIT_ABI_H */
