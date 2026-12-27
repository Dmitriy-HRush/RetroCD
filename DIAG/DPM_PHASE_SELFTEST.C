/* Standalone host-side arithmetic checks for GENERAL/DPM_PHASE_CORE.H.
 * Example: cc -std=c89 -Wall -Wextra -I. DIAG/DPM_PHASE_SELFTEST.C -o dpmtest
 * Not part of BUILD.BAT or any Win9x driver binary. */
#include <stdio.h>
typedef unsigned int ULONG; /* exactly 32 bits on VC5 / x86 test hosts */
#include "../GENERAL/DPM_PHASE_CORE.H"

static int Check(const char *name, ULONG got, ULONG expected)
{
    if (got != expected) {
        printf("FAIL %s: got %lu, expected %lu\n", name,
               (unsigned long)got, (unsigned long)expected);
        return 1;
    }
    return 0;
}

int main(void)
{
    int errors = 0;
    /* -255 angular units = -0.99609375 revolutions.
     * End must fall on the NEXT turn, not after ~5 ms. */
    errors += Check("one-turn backward", RcdDpmPhaseWaitTicks(
        0, 10000, 0, 0, 9745, 9745), 16705);
    /* The spindle continues to rotate across idle time. */
    errors += Check("idle gap 10 ms", RcdDpmPhaseWaitTicks(
        0, 10000, 10, 10, 10000, 10000), 28160);
    errors += Check("idle gap 100 ms", RcdDpmPhaseWaitTicks(
        0, 10000, 100, 100, 10000, 10000), 32000);
    /* File processing already consumed the 30.5 ms preparation time. */
    errors += Check("queue/io elapsed", RcdDpmReadyRemainingTicks(45, 0), 0);
    /* Spindle wrapping across the 32-bit VMM timer does not cause a jump. */
    errors += Check("clock wrap", RcdDpmPhaseWaitTicks(
        0xFFFFFFF0U, 10000, 0x00000010U, 0x00000010U,
        10000, 10000), RcdDpmPhaseWaitTicks(
        0, 10000, 32, 32, 10000, 10000));
    if (errors)
        return 1;
    puts("DPM phase arithmetic: OK");
    return 0;
}
