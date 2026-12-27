/* NT03c.4 baseline: restore tested 10 ms miniport timer.
 * Keep the cadence check against the original 20 ms interval.
 * Backend timeouts use elapsed ticks; worker timing is independent.
 */
#ifndef NT03_TIMING_H
#define NT03_TIMING_H
#define RCDNT_BASE_DELAY_US 20000UL
#define RCDNT_READ_DELAY_US 10000UL
#if (RCDNT_READ_DELAY_US == 0) || (RCDNT_BASE_DELAY_US % RCDNT_READ_DELAY_US != 0)
#error Timer interval must divide baseline interval exactly
#endif
/* C5: independent callback cadence and elapsed tick budgets. */
#define RCDNT_BACKEND_MS 2000UL
#define RCDNT_TICKS(ms,inc) (((ms)*10000UL+(inc)-1UL)/(inc))
#define RCDNT_ELAPSED(now,start) ((ULONG)((ULONG)(now)-(ULONG)(start)))
#endif
