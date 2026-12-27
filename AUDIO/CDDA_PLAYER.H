#ifndef RCDPLAYER_H
#define RCDPLAYER_H
#include <windows.h>
#define RCD_CDDA_SECTOR_BYTES 2352UL
#define RCD_CDDA_BLOCK_SECTORS 18UL
#define RCD_CDDA_RING_BLOCKS 16UL
#define RCD_CDDA_BLOCK_BYTES (RCD_CDDA_SECTOR_BYTES * RCD_CDDA_BLOCK_SECTORS)
#define RCD_CDDA_BUFFER_BYTES (RCD_CDDA_BLOCK_BYTES * RCD_CDDA_RING_BLOCKS)
/* D18: 288-sector ring unchanged. Recovery threshold is 8 blocks (half a ring). */
#define RCD_CDDA_RING_MS ((RCD_CDDA_RING_BLOCKS*RCD_CDDA_BLOCK_SECTORS*1000UL)/75UL)
#define RCD_CDDA_RECOVERY_BLOCKS 8UL
#define RCD_CDDA_RECOVERY_GAP_MS ((RCD_CDDA_RING_MS*3UL)/4UL)
/* User-mode diagnostics only. Kernel mailbox ABI is unchanged. */
#define RCD_PFAIL_NONE         0UL
#define RCD_PFAIL_ARGS         1UL
#define RCD_PFAIL_RANGE        2UL
#define RCD_PFAIL_OPEN_BIN     3UL
#define RCD_PFAIL_LOAD_DS     4UL
#define RCD_PFAIL_DS_EXPORT    5UL
#define RCD_PFAIL_WND_CLASS    6UL
#define RCD_PFAIL_WND_CREATE   7UL
#define RCD_PFAIL_DS_CREATE    8UL
#define RCD_PFAIL_COOPERATIVE  9UL
#define RCD_PFAIL_CREATE_BUF  10UL
#define RCD_PFAIL_LOCK        11UL
#define RCD_PFAIL_LOCK_SHAPE  12UL
#define RCD_PFAIL_SEEK_BIN    13UL
#define RCD_PFAIL_READ_BIN    14UL
#define RCD_PFAIL_UNLOCK      15UL
#define RCD_PFAIL_SET_POS     16UL
#define RCD_PFAIL_PLAY        17UL
#define RCD_PFAIL_GET_POS     18UL
#define RCD_PFAIL_BAD_CURSOR  19UL
#define RCD_PFAIL_BYTE_WRAP   20UL
#define RCD_PFAIL_RING_LATE   21UL
#define RCD_PFAIL_OTHER       22UL
#define RCD_PFAIL_RECOVER_STOP  23UL
#define RCD_PFAIL_RECOVER_POS   24UL
#define RCD_PFAIL_RECOVER_PLAY  25UL
#define RCD_PFAIL_RESTORE       26UL
#define RCD_PFAIL_PRIMARY_BUF   27UL
#define RCD_PFAIL_PRIMARY_FMT   28UL
#define RCD_PFAIL_PRIMARY_VERIFY 29UL
#define RCD_PWARN_VOLUME      30UL
#define RCD_PWARN_PAN         31UL
#define RCD_PWARN_PAUSE       32UL
#define RCD_PWARN_RESUME      33UL
#define RCD_PWARN_RING_RECOVERED 34UL
#define RCD_PWARN_BUFFER_RESTORED 35UL

/* D20: user-mode translation of disc-LBA runs to physical BINARY FILE sectors.
 * All CUE PREGAP/POSTGAP sectors absent from BIN are represented as silence.
 * Driver disc map, mailbox protocol and DirectSound ring size are unchanged. */
#define RCD_CDDA_SOURCE_MAX_FILES       99UL
#define RCD_CDDA_SOURCE_MAX_RUNS        512UL
#define RCD_CDDA_SOURCE_GAP             0xFFFFFFFFUL
#define RCD_CDDA_SOURCE_PATH            260
#define RCD_CDDA_SOURCE_KIND_CUE         0UL
#define RCD_CDDA_SOURCE_KIND_MDX_MULTI   1UL
#define RCD_CDDA_SOURCE_KIND_NRG         2UL
#define RCD_CDDA_SOURCE_KIND_MDS_V2      3UL /* exact MDF byte offsets */

typedef struct RCD_CDDA_SOURCE_FILE {
    char Path[RCD_CDDA_SOURCE_PATH];
    DWORD Frames;
    DWORD SectorSize;
} RCD_CDDA_SOURCE_FILE;
typedef struct RCD_CDDA_SOURCE_RUN {
    DWORD DiscBegin;
    DWORD DiscEnd; /* exclusive */
    DWORD FileIndex; /* RCD_CDDA_SOURCE_GAP = synthetic silence */
    DWORD FileBegin; /* physical FILE sector, or absolute BYTE offset for NRG */
} RCD_CDDA_SOURCE_RUN;
typedef struct RCD_CDDA_SOURCE {
    DWORD FileCount;
    DWORD RunCount;
    DWORD LeadOutLba;
    RCD_CDDA_SOURCE_FILE Files[RCD_CDDA_SOURCE_MAX_FILES];
    RCD_CDDA_SOURCE_RUN Runs[RCD_CDDA_SOURCE_MAX_RUNS];
    DWORD Kind; /* user-mode only; no kernel/mailbox ABI change */
} RCD_CDDA_SOURCE;

typedef struct RCD_PLAYER_DIAG {
    DWORD ErrorStage;       /* first fatal error in current PLAY attempt */
    DWORD HResult;          /* raw DirectSound HRESULT, when applicable */
    DWORD Win32Error;       /* GetLastError or ERROR_HANDLE_EOF */
    DWORD WarningStage;     /* last nonfatal event (not cause of FAILED) */
    DWORD WarningHResult;
    DWORD StartTick;
    DWORD LastPumpGapMs;
    DWORD MaxPumpGapMs;
    DWORD PumpCalls;
    DWORD LatePumpCount;    /* gaps > 500ms */
    DWORD LastPlayCursor;
    DWORD LastWriteCursor;
    DWORD LastPassedBlocks;
    DWORD ServicedBlocks;
    DWORD PlayedSectors;
    DWORD LastReadSector;
    DWORD ReadFailures;
    /* D18 appended fields: timing is GetTickCount coarse elapsed time (ms). */
    DWORD MaxSeekMs;
    DWORD MaxReadMs;
    DWORD TotalReadMs;
    DWORD ReadCalls;
    DWORD MaxLockMs;
    DWORD MaxUnlockMs;
    DWORD MaxFillMs;
    DWORD MaxPumpWorkMs;
    DWORD LastPumpWorkMs;
    DWORD Recoveries;
    DWORD RecoveryFailures;
    DWORD MaxRecoveryMs;
    DWORD LastRecoveryMs;
    DWORD LastRecoveryGapMs;
    DWORD InferredFullLoops; /* ESTIMATE, not an authoritative cursor count */
    DWORD TotalResyncSectors;/* skipped/rebased sector distance estimate */
    DWORD BufferRestores;
    /* D21: milliseconds measured for the most recent PLAY initialization.
     * A reused DirectSound device and buffer have zero create times. */
    DWORD D21ReuseDevice;
    DWORD D21ReuseBuffer;
    DWORD D21LoadDllMs;
    DWORD D21WindowMs;
    DWORD D21CreateDsMs;
    DWORD D21CoopMs;
    DWORD D21CreateBufferMs;
    DWORD D21InitialFillMs;
    DWORD D21SetPositionMs;
    DWORD D21PlayMs;
    /* Stage 5: distinguish MDX descriptor/key setup from PCM ring prefill. */
    DWORD D75MdxOpenMs;
    /* Stage 8: separate compressed-MDX I/O from raw DEFLATE CPU time.
     * These measurements are off the kernel/SCSI path. */
    DWORD D76MdxFileReadMs;
    DWORD D76MdxFileReadMaxMs;
    DWORD D76MdxFileReadCalls;
    DWORD D76MdxRawInflateMs;
    DWORD D76MdxRawInflateMaxMs;
    DWORD D76MdxRawInflateCalls;
    DWORD D76MdxRawInflateBytes;
    DWORD D76MdxTableInflateMs;
    DWORD D76MdxTableInflateCalls;
    DWORD D77MdxZlibGroups;
    DWORD D77MdxPuffFallbacks;
} RCD_PLAYER_DIAG;
void RcdPlayerGetDiag(RCD_PLAYER_DIAG *out);
const char *RcdPlayerStageName(DWORD code);
/* D20: raw 2352 CDDA output from a verified logical-disc source map. */
int RcdPlayerStart(const RCD_CDDA_SOURCE *source, DWORD startDiscSector, DWORD sectorCount,
                   const BYTE *channels, const BYTE *volumes);
void RcdPlayerSetAudioPorts(const BYTE *channels, const BYTE *volumes);
DWORD RcdPlayerPump(DWORD *playedSectors);
void RcdPlayerPause(void);
void RcdPlayerResume(void);
int RcdPlayerPrewarm(void); /* D22: create silent DirectSound+buffer before PLAY */
int RcdPlayerPrewarmDevice(void); /* Win98/ME: COM only; coop/buffer on PLAY */
void RcdPlayerStop(void); /* D21: stop track, retain DirectSound for next PLAY */
void RcdPlayerShutdown(void); /* D21: release all resources on unmount/exit */
#endif
