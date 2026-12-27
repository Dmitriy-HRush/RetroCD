#ifndef RCD_DPM_READ_POLICY_H
#define RCD_DPM_READ_POLICY_H

/* Shared production policy, also compiled by the portable test. This file
 * requires only Win9x-compatible ULONG, BOOLEAN and PRCD_UNIT_STATE. */
/* Preserve the original DPM timing for single-sector probe patterns
 * (repeats and seeks). Bulk filesystem transfers must not emulate the
 * rotation of each individual sector. The predicate is called once at
 * READ admission, before deciding whether a ready cache hit is allowed.
 *
 * Single reads switch to the fast path only after four consecutive
 * forward-adjacent accesses. Any seek/backward/repeated LBA immediately
 * switches back to phase timing on THAT read. Multi-sector I/O uses the
 * unchanged fast backing-file path. No LBA ranges, game IDs, speed command
 * assumptions, timeouts or process detection.
 *
 * A verification read may be part of a sequential run in other protections:
 * this conservative policy is validated against the observed Etherlords
 * v1/v2-style trace, not asserted universal for all later StarForce. */
#define RCD_DPM_LINEAR_FAST_AFTER 4UL
static BOOLEAN
RcdDpmReadNeedsTiming(PRCD_UNIT_STATE unit, ULONG lba, ULONG blocks)
{
    ULONG streak;
    if (unit == NULL || !unit->DpmEnabled || blocks == 0 ||
        lba >= unit->SectorCount || blocks > unit->SectorCount - lba)
        return FALSE;

    streak = 0;
    if (unit->DpmReadSeen && lba == unit->DpmReadLastEndLba) {
        streak = unit->DpmReadLinearStreak;
        if (streak < RCD_DPM_LINEAR_FAST_AFTER)
            ++streak;
    }
    unit->DpmReadLastEndLba = lba + blocks;
    unit->DpmReadSeen = TRUE;
    unit->DpmReadLinearStreak =
        (blocks > 1) ? RCD_DPM_LINEAR_FAST_AFTER : streak;

    return (blocks == 1 && streak < RCD_DPM_LINEAR_FAST_AFTER);
}

#endif /* RCD_DPM_READ_POLICY_H */
