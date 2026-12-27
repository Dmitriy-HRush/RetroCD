#ifndef RCD_DPM_PHASE_CORE_H
#define RCD_DPM_PHASE_CORE_H

/* Pure fixed-point spindle geometry. No WDM calls, waits or game-specific
 * sector tables. The optical-drive profile is shared by every DPM disc:
 * 1846.15 RPM (32.5 ms/revolution), minimum command readiness 30.5 ms.
 * One time tick is 1/512 ms. A DPM angle unit is 1/256 revolution;
 * therefore one angular unit takes 65 time ticks and one turn is 16640.
 * Profile values are derived from an observed DT virtual drive, not a
 * promise that every optical drive uses the same rotation speed. */
#define RCD_DPM_TICKS_PER_MS       512UL
#define RCD_DPM_TICKS_PER_ANGLE    65UL
#define RCD_DPM_TICKS_PER_TURN  16640UL
#define RCD_DPM_READY_TICKS     15616UL /* 30.5 ms */
#define RCD_DPM_DOUBLE_TURN_MS     65UL

/* Return the remaining minimum preparation time after real I/O elapsed.
 * 32-bit wrap-safe for normal outstanding requests (under 49 days).
 * Note that elapsed rotation-phase accuracy across the actual wrap
 * is limited by Get_System_Time's 32-bit range; normal requests are unaffected. */
static ULONG
RcdDpmReadyRemainingTicks(ULONG nowMs, ULONG requestMs)
{
    ULONG age = nowMs - requestMs;
    if (age >= 31UL)
        return 0;
    return RCD_DPM_READY_TICKS - age * RCD_DPM_TICKS_PER_MS;
}

/* Clock phase is NEVER reset by SET CD SPEED or idle time. The origin is
 * established at the first successful DPM READ after mounting; afterwards
 * every READ is aligned to this one continuous rotation. Sector positions
 * come exclusively from the mounted MDS or MDX DPM profile.
 *
 * nowMs and requestMs use the same VMM clock. The readiness threshold is
 * measured from command admission, not from worker arrival. The phase is
 * calculated modulo one revolution before we add the transfer distance,
 * avoiding 64-bit division/runtime dependencies on VC5/Win9x. */
static ULONG
RcdDpmPhaseWaitTicks(ULONG phaseOriginMs, ULONG phaseOriginAngle256,
                     ULONG nowMs, ULONG requestMs,
                     ULONG firstAngle256, ULONG lastAngle256)
{
    ULONG readyTicks, phaseNow, phaseAtReady, firstPhase, phaseWait;
    ULONG transferAngles;

    readyTicks = RcdDpmReadyRemainingTicks(nowMs, requestMs);
    phaseNow = (((nowMs - phaseOriginMs) % RCD_DPM_DOUBLE_TURN_MS) *
                 RCD_DPM_TICKS_PER_MS) % RCD_DPM_TICKS_PER_TURN;
    firstPhase = ((firstAngle256 - phaseOriginAngle256) & 255UL) *
                 RCD_DPM_TICKS_PER_ANGLE;
    phaseAtReady = (phaseNow + readyTicks) % RCD_DPM_TICKS_PER_TURN;
    phaseWait = (firstPhase + RCD_DPM_TICKS_PER_TURN - phaseAtReady) %
                RCD_DPM_TICKS_PER_TURN;

    /* Read all sectors after the first reaches the head. For multi-sector
     * commands, the last sector's angle defines the completion phase. */
    transferAngles = lastAngle256 - firstAngle256;
    return readyTicks + phaseWait +
           transferAngles * RCD_DPM_TICKS_PER_ANGLE;
}

#endif /* RCD_DPM_PHASE_CORE_H */
