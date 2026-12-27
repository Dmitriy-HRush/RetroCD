#ifndef RCD_STARFORCE_DPM_TIMING_H
#define RCD_STARFORCE_DPM_TIMING_H

/* Shared Win95/Win98 DPM spindle model. Only the asynchronous read worker
 * may call RcdDpmCompleteRead: never wait in the IOS/SCSI callback.
 * A format-independent DPM profile supplies the disc's geometry. A single virtual-drive
 * phase origin continues across requests, idle gaps and SET CD SPEED.
 *
 * The constant-period profile (32.5 ms/revolution, ready at 30.5 ms)
 * approximates the measured DT virtual drive. They are drive parameters,
 * NOT per-game, per-sector or per-speed lookups. No DPM => no extra delay.
 * Time accounting includes queueing and actual backing-file reads.
 */
#include "DPM_PHASE_CORE.H"
#include "DPM_READ_POLICY.H"

/* The NT worker provides an equivalent clock/wait pair. */
#ifndef RCD_DPM_PLATFORM_CLOCK
/* VMM Get_System_Time, already available in both Win9x bus variants.
 * Avoids adding a new WDM export or a runtime division dependency. */
static ULONG
RcdDpmGetTimeMs(VOID)
{
    ULONG ms = 0;
    __asm {
        int 20h
        _emit 03Fh
        _emit 000h
        _emit 001h
        _emit 000h
        mov ms, eax
    }
    return ms;
}

/* KeDelayExecutionThread is quantized on Win9x. Sleep coarsely, then
 * finish with a short worker-only poll of the VMM clock to avoid a full
 * scheduler tick of phase error. Never poll at raised IRQL or on non-DPM
 * media. This yields millisecond-level *clock* alignment, but physical
 * command completion still depends on IOS/PDR dispatch latency. */
static VOID
RcdDpmWaitTicks(ULONG nowMs, ULONG ticks)
{
    ULONG waitMs, deadline, current, remaining;
    LARGE_INTEGER interval;

    if (ticks == 0)
        return;
    waitMs = (ticks + RCD_DPM_TICKS_PER_MS - 1UL) /
             RCD_DPM_TICKS_PER_MS;
    deadline = nowMs + waitMs;
    for (;;) {
        current = RcdDpmGetTimeMs();
        if ((LONG)(deadline - current) <= 0)
            break;
        remaining = deadline - current;
        if (remaining > 8UL) {
            /* Keep eight milliseconds for the precision tail. */
            remaining -= 8UL;
            interval.QuadPart = -((LONGLONG)remaining * 10000);
            (VOID)KeDelayExecutionThread(KernelMode, FALSE, &interval);
        }
        /* Otherwise poll without giving the scheduler another coarse
         * quantum; this bounded tail runs only while DPM is active. */
    }
}

#endif /* RCD_DPM_PLATFORM_CLOCK */

static VOID
RcdDpmCompleteRead(PRCD_UNIT_STATE unit, ULONG requestMs,
                      ULONG lba, ULONG blocks)
{
    PRCD_DPM_PROFILE dpm;
    ULONG firstAngle, lastAngle, slope, lastSlope;
    ULONG nowMs, waitTicks, transferAngles;

    if (unit == NULL || (dpm = unit->DpmProfile) == NULL ||
        blocks == 0 || lba >= unit->SectorCount ||
        blocks > unit->SectorCount - lba)
        return;
    if (!RcdDpmProfileAngle256(dpm, lba, &firstAngle, &slope) ||
        !RcdDpmProfileAngle256(dpm, lba + blocks - 1UL,
                               &lastAngle, &lastSlope) ||
        lastAngle < firstAngle) {
        /* An unmeasured region must not reset the spindle epoch.
         * The disc keeps rotating while ordinary reads take place. */
        return;
    }

    transferAngles = lastAngle - firstAngle;
    /* Avoid overflowing the 32-bit fixed-point wait or sleeping on a
     * malformed, implausibly huge multi-sector request. */
    if (transferAngles >
        (0xFFFFFFFFUL - 2UL * RCD_DPM_TICKS_PER_TURN) /
         RCD_DPM_TICKS_PER_ANGLE) {
        return;
    }

    nowMs = RcdDpmGetTimeMs();
    if (unit->DpmPositionValid) {
        waitTicks = RcdDpmPhaseWaitTicks(
            unit->DpmPhaseOriginMs, unit->DpmPhaseOriginAngle256,
            nowMs, requestMs, firstAngle, lastAngle);
    } else {
        /* First DPM read establishes the spindle phase on completion.
         * We cannot infer the absolute angle at mount time from MDS. */
        waitTicks = RcdDpmReadyRemainingTicks(nowMs, requestMs) +
                    transferAngles * RCD_DPM_TICKS_PER_ANGLE;
    }
    RcdDpmWaitTicks(nowMs, waitTicks);

    if (!unit->DpmPositionValid) {
        unit->DpmPhaseOriginMs = RcdDpmGetTimeMs();
        unit->DpmPhaseOriginAngle256 = lastAngle;
        unit->DpmPositionValid = TRUE;
    }
}

#endif /* RCD_STARFORCE_DPM_TIMING_H */
