/* RetroCD 0.75 D79: starvation guard for the single AudioWorker thread.
 * No Win32 headers, DLLs or driver ABI dependencies.  A 32-bit tick type
 * preserves GetTickCount modulo arithmetic in host regression tests. */
#ifndef RCD_AUDIO_POLL_PRIORITY_H
#define RCD_AUDIO_POLL_PRIORITY_H

typedef unsigned int RCD_AUDIO_TICK32;

static int RcdAudioReportYieldsToPoll(RCD_AUDIO_TICK32 now,
                                      RCD_AUDIO_TICK32 lastPoll,
                                      RCD_AUDIO_TICK32 lastActivePoll,
                                      RCD_AUDIO_TICK32 lastReport,
                                      RCD_AUDIO_TICK32 minPollMs,
                                      RCD_AUDIO_TICK32 activePollMs)
{
    /* One report and one poll may each take hundreds of milliseconds on
     * Win95.  If both are due, alternate: POLL gets priority when no
     * active-target poll has happened since the last report.  A recent
     * poll permits the next progress report, avoiding report starvation.
     * Unsigned subtraction works across the 32-bit tick rollover. */
    return (RCD_AUDIO_TICK32)(now-lastPoll)>=minPollMs &&
           (RCD_AUDIO_TICK32)(now-lastActivePoll)>=activePollMs &&
           (RCD_AUDIO_TICK32)(now-lastActivePoll)>=
               (RCD_AUDIO_TICK32)(now-lastReport);
}

#endif
