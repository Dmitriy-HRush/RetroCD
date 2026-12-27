#ifndef RCDDISC_H
#define RCDDISC_H

/* RetroCD 0.66A5 experimental CUE/BIN disc-map ABI. */
#define RCD_DISC_MAP_SIGNATURE       0x50414D52UL  /* "RMAP" */
#define RCD_DISC_MAP_VERSION         1UL
#define RCD_DISC_MAP_VERSION_NRG     2UL /* v1 header/files/tracks plus byte offsets */
#define RCD_DISC_MAP_VERSION_CCD     3UL /* v1 map plus optional SUB + index table */
#define RCD_DISC_MAP_VERSION_MDS_ERR 4UL /* v1 map plus sorted MDS read-error LBAs */
#define RCD_DISC_MAP_VERSION_MDS_V2  5UL /* cooked 2048+96 MDS v2 MDF */
#define RCD_DISC_MAP_VERSION_MDS_V2_MULTI 6UL /* mixed strides; per-track absolute MDF offsets */
#define RCD_DISC_MAP_VERSION_MDS_DPM 7UL /* MDS v1: bounded DPM extension after tracks */
#define RCD_DISC_MAP_VERSION_MDS_V2_DPM 8UL /* v5 layout plus DPM */
#define RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM 9UL /* v6 offsets plus DPM */
#define RCD_DISC_IS_MDS_V2(version) \
    ((version)==RCD_DISC_MAP_VERSION_MDS_V2 || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_MULTI || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_DPM || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM)
#define RCD_DISC_IS_MDS_V2_MULTI(version) \
    ((version)==RCD_DISC_MAP_VERSION_MDS_V2_MULTI || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM)
#define RCD_DISC_HAS_DPM(version) \
    ((version)==RCD_DISC_MAP_VERSION_MDS_DPM || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_DPM || \
     (version)==RCD_DISC_MAP_VERSION_MDS_V2_MULTI_DPM)
#define RCD_DISC_MAP_MAX_FILES       99UL
#define RCD_DISC_MAP_MAX_TRACKS      99UL
#define RCD_DISC_MAP_PATH            260
#define RCD_DISC_MAP_FILETYPE        16
#define RCD_DISC_TIME_NONE           0xFFFFFFFFUL

#define RCD_IMAGE_TYPE_ISO           1UL
#define RCD_IMAGE_TYPE_CUE_BIN       2UL
#define RCD_IMAGE_TYPE_MDX           3UL  /* DiscMap v1 unchanged */
#define RCD_IMAGE_TYPE_MDX_MULTI     4UL  /* separate v3 packet; v2 remains supported */
#define RCD_IMAGE_TYPE_NRG           5UL  /* same streaming engine, exact byte offsets */
#define RCD_IMAGE_TYPE_CCD           6UL  /* CloneCD IMG/SUB, shared CUE streaming */

#define RCD_TRACK_MODE_UNKNOWN       0UL
#define RCD_TRACK_MODE_MODE1_2048    1UL
#define RCD_TRACK_MODE_MODE1_2352    2UL
#define RCD_TRACK_MODE_MODE2_2352    3UL
#define RCD_TRACK_MODE_AUDIO         4UL

#define RCD_TRACK_FLAG_DATA          0x00000001UL
#define RCD_TRACK_FLAG_AUDIO         0x00000002UL
#define RCD_TRACK_FLAG_VAR_PAYLOAD   0x00000004UL
#define RCD_TRACK_FLAG_SUBCHANNEL    0x00000008UL /* 96 bytes after raw 2352 or cooked 2048 */
#define RCD_TRACK_STRIDE_SUB96       2448UL

typedef struct _RCD_DISC_MAP_HEADER {
    unsigned long Signature;
    unsigned long Version;
    unsigned long TotalBytes;
    unsigned long Target;
    unsigned long ImageType;
    unsigned long FileCount;
    unsigned long TrackCount;
    unsigned long LeadOutLba;
    char CuePath[RCD_DISC_MAP_PATH];
} RCD_DISC_MAP_HEADER, *PRCD_DISC_MAP_HEADER;

typedef struct _RCD_DISC_FILE_DESC {
    char Path[RCD_DISC_MAP_PATH];
    char Type[RCD_DISC_MAP_FILETYPE];
    unsigned long SizeLow;
    unsigned long SizeHigh;
    unsigned long SectorSize;
    unsigned long FrameCount;
    unsigned long DiscBaseLba;
} RCD_DISC_FILE_DESC, *PRCD_DISC_FILE_DESC;

typedef struct _RCD_DISC_TRACK_DESC {
    unsigned long Number;
    unsigned long FileIndex;
    unsigned long Mode;
    unsigned long Flags;
    unsigned long Index00;
    unsigned long Index01;
    unsigned long Pregap;
    unsigned long Postgap;
    unsigned long DiscStartLba;
    unsigned long SectorSize;
    unsigned long PayloadOffset;
    unsigned long PayloadSize;
} RCD_DISC_TRACK_DESC, *PRCD_DISC_TRACK_DESC;

/* ImageType NRG / Version NRG or CUE_BIN / MDS_V2_MULTI appends one entry
 * per track after the base track descriptors. Index1Byte is the absolute
 * physical byte offset corresponding to DiscStartLba. The same shared
 * mapping permits mixed 2048/2352 strides within one NRG or MDF file. */
typedef struct _RCD_DISC_NRG_OFFSET {
    unsigned long Index1ByteLow;
    unsigned long Index1ByteHigh;
} RCD_DISC_NRG_OFFSET, *PRCD_DISC_NRG_OFFSET;

/* CCD v3 only: appended after all RCD_DISC_TRACK_DESC records.
 * No SUB file is copied into memory. A nonempty SubPath identifies an
 * optional sidecar read on demand by the existing asynchronous VMM worker.
 * Index records follow this header, sorted by track and index number.
 * INDEX 00/01 are also carried by the unmodified base track descriptors. */
#define RCD_CCD_MAX_INDEX_RECORDS   (RCD_DISC_MAP_MAX_TRACKS * 100UL)
typedef struct _RCD_DISC_CCD_EXTRA {
    char SubPath[RCD_DISC_MAP_PATH];
    unsigned long SubBytes;
    unsigned long IndexCount;
} RCD_DISC_CCD_EXTRA, *PRCD_DISC_CCD_EXTRA;

typedef struct _RCD_DISC_CCD_INDEX {
    unsigned long Track;
    unsigned long Index;
    unsigned long Lba;
} RCD_DISC_CCD_INDEX, *PRCD_DISC_CCD_INDEX;

/* MDS v1 only: optional metadata from the Alcohol read-error block.
 * Appended to ordinary file/track descriptors, without changing their ABI.
 * The max is bounded for 486/Pentium memory; larger/unknown tables fall
 * back to the normal raw-sector integrity path. */
#define RCD_MDS_MAX_ERROR_LBAS      8192UL
typedef struct _RCD_DISC_MDS_ERRORS {
    unsigned long ErrorCount;
    /* ErrorCount sorted, unique unsigned long LBAs follow. */
} RCD_DISC_MDS_ERRORS, *PRCD_DISC_MDS_ERRORS;

/* Format-independent disc-position measurement (DPM) profile.
 * The same 16-byte header + EntryCount little-endian DWORD angle samples
 * is used by MDS v1 maps and MDX mount packet extensions.
 * Sample[i] is the cumulative rotation angle at
 * StartLba+(i+1)*Resolution, times 256. */
#define RCD_MDS_DPM_MAX_ENTRIES 8192UL
#define RCD_MDS_DPM_MAX_RESOLUTION 16384UL
typedef struct _RCD_DPM_PROFILE {
    unsigned long StartLba;
    unsigned long Resolution;
    unsigned long EntryCount;
    unsigned long Reserved;
} RCD_DPM_PROFILE, *PRCD_DPM_PROFILE;
/* Preserve the published MDS v7 packet layout and existing ABI spelling. */
typedef RCD_DPM_PROFILE RCD_DISC_MDS_DPM;
typedef PRCD_DPM_PROFILE PRCD_DISC_MDS_DPM;

/* Lightweight per-target Q diagnostics. Only a snapshot crosses IOCTL;
 * the reader updates counters without carrying SRBs or allocating logs. */
#define RCD_Q_STATUS_VERSION       0x00007903UL
#define RCD_Q_SOURCE_NONE         0UL
#define RCD_Q_SOURCE_SUB          1UL
#define RCD_Q_SOURCE_CCD          2UL
typedef struct _RCD_Q_STATUS {
    unsigned long Version;
    unsigned long Target;
    unsigned long CcdMounted;
    unsigned long SubPresent;
    unsigned long PositionRequests;
    unsigned long SubReadAttempts;
    unsigned long SubReadFailures;
    unsigned long ValidQ;
    unsigned long CrcErrors;
    unsigned long PositionErrors;
    unsigned long OtherQErrors;
    unsigned long CcdFallbacks;
    unsigned long LastLba;
    unsigned long LastTrack;
    unsigned long LastIndex;
    unsigned long LastSource;
} RCD_Q_STATUS, *PRCD_Q_STATUS;

/* 0.79-dev5 Win98 only: bounded, explicitly armed SCSI probe.
 * Snapshot is read-only and never holds pointers to an IOS SRB/IOP.
 * This ABI is separate from QSTATUS and existing drive/map structures. */
#define RCD_SCSI_PROBE_VERSION       0x00008003UL
#define RCD_SCSI_PROBE_SLOTS         24UL
#define RCD_SCSI_PROBE_CDB_BYTES     12UL
#define RCD_SCSI_PROBE_PARAM_BYTES   12UL
#define RCD_SCSI_PROBE_SPECIAL_SLOTS 16UL
typedef struct _RCD_SCSI_PROBE_ENTRY {
    unsigned long Sequence;
    unsigned long Target;
    unsigned long NtStatus;
    unsigned long SrbStatus;
    unsigned long ScsiStatus;
    unsigned long Lba;             /* FFFFFFFFh if CDB has no LBA */
    unsigned char CdbLength;
    unsigned char Cdb[RCD_SCSI_PROBE_CDB_BYTES];
    unsigned long ParameterLength; /* captured before MODE SELECT changes SRB length */
    unsigned char Parameters[RCD_SCSI_PROBE_PARAM_BYTES];
    unsigned char Reserved[3];
} RCD_SCSI_PROBE_ENTRY, *PRCD_SCSI_PROBE_ENTRY;

typedef struct _RCD_SCSI_PROBE_SPECIAL_ENTRY {
    unsigned long Sequence;
    unsigned long Target;
    unsigned char CdbLength;
    unsigned char Cdb[RCD_SCSI_PROBE_CDB_BYTES];
    unsigned char Reserved[3];
} RCD_SCSI_PROBE_SPECIAL_ENTRY, *PRCD_SCSI_PROBE_SPECIAL_ENTRY;

typedef struct _RCD_SCSI_PROBE {
    unsigned long Version;
    unsigned long Enabled;
    unsigned long TotalCommands;
    unsigned long Read10;
    unsigned long Read12;
    unsigned long ReadCd;
    unsigned long ReadCdMsf;
    unsigned long ReadSubChannel;
    unsigned long OtherCommands;
    unsigned long SyncFailures;
    unsigned long AsyncFailures;
    unsigned long BadEdcDetections; /* includes speculative read-ahead */
    unsigned long LastBadEdcLba;
    unsigned long TotalFailures;    /* ring total, newest last */
    RCD_SCSI_PROBE_ENTRY Failures[RCD_SCSI_PROBE_SLOTS];
    /* DEV18: appended to preserve old field offsets; explicit Win98-only
     * diagnostic ABI bump above prevents mixing old CLI and new driver. */
    unsigned long OpcodeCounts[256];
    unsigned long Read10Raw2352;    /* mode at command-dispatch time */
    unsigned long Read10Cooked2048;
    unsigned long Read10OtherMode;
    /* DEV19: independent bounded record of 43h/5Ah requests, including
     * successful commands not present in the ordinary failure ring. */
    unsigned long SpecialCommands;
    RCD_SCSI_PROBE_SPECIAL_ENTRY Special[RCD_SCSI_PROBE_SPECIAL_SLOTS];
    /* 0.80-dev3: diagnostics are recorded only while SCICLEAR is armed.
     * CheckedRaw/Cooked include speculative prefetch; ReturnedMediumErrors
     * counts only failures which actually reached the IOS SCSI completion. */
    unsigned long CheckedRaw;
    unsigned long CheckedCooked;
    unsigned long BadEdcRaw;
    unsigned long BadEdcCooked;
    unsigned long BadEccRaw;
    unsigned long BadEccCooked;
    unsigned long UncheckedRaw;
    unsigned long UncheckedCooked;
    unsigned long MdsErrorMapHits;
    unsigned long LegacyBatchReads;
    unsigned long ReturnedMediumErrors;
    unsigned long LastReturnedBadLba;
} RCD_SCSI_PROBE, *PRCD_SCSI_PROBE;

/* DEV25: separate Win98 read-sequence trace ABI. The established
 * SCISTATUS/SCICLEAR structure and its version remain unchanged. */
#define RCD_READ_TRACE_VERSION        0x00007925UL
#define RCD_READ_TRACE_SLOTS          256UL
#define RCD_READ_TRACE_FAILURE_SLOTS  64UL
#define RCD_READ_TRACE_CDB_BYTES      10UL
typedef struct _RCD_READ_TRACE_ENTRY {
    unsigned long Sequence;
    unsigned long Lba;
    unsigned long Blocks;
    unsigned long ModeBefore;
    unsigned long RequestedMode; /* MODE SELECT descriptor; FFFFFFFF=other */
    unsigned long ModeAfter;
    unsigned long FailureLba;   /* FFFFFFFF if not known */
    unsigned long NtStatus;
    unsigned char Opcode;
    unsigned char Target;
    unsigned char Phase;        /* 0=issued, 1=sync, 2=deferred */
    unsigned char SrbStatus;
    unsigned char ScsiStatus;
    unsigned char SenseKey;
    unsigned char SenseAsc;
    unsigned char SenseAscq;
    unsigned char Cdb[RCD_READ_TRACE_CDB_BYTES];
    unsigned char Reserved[2];
} RCD_READ_TRACE_ENTRY, *PRCD_READ_TRACE_ENTRY;

typedef struct _RCD_READ_TRACE {
    unsigned long Version;
    unsigned long Enabled;
    unsigned long TotalEvents;
    unsigned long TotalRead10;
    unsigned long TotalModeSelect;
    unsigned long Raw2352Reads;
    unsigned long Cooked2048Reads;
    unsigned long OtherReads;
    unsigned long Completed;
    unsigned long LostCompletions;
    unsigned long TotalFailures;
    RCD_READ_TRACE_ENTRY Events[RCD_READ_TRACE_SLOTS];
    RCD_READ_TRACE_ENTRY Failures[RCD_READ_TRACE_FAILURE_SLOTS];
} RCD_READ_TRACE, *PRCD_READ_TRACE;

/* 0.80-dev17: opt-in CCD window profiler, identical Win95/Win98 ABI.
 * Separate from SCICLEAR: enabling this never switches on full ECC.
 * WindowUsed is a distinct-sector count (32-bit per-window bitmask),
 * not a repeated-hit count. ResidentUnused is computed in STATUS.
 * Counters are 32-bit and may wrap during long-running sessions. */
#define RCD_CCD_PROFILE_VERSION 0x00008017UL
typedef struct _RCD_CCD_PROFILE {
    unsigned long Version;
    unsigned long Target;
    unsigned long Enabled;
    unsigned long CcdMounted;
    unsigned long Hits;
    unsigned long SyncHits;
    unsigned long Misses;
    unsigned long Fills;
    unsigned long WindowBlocks;
    unsigned long WindowUsed;
    unsigned long Evictions;
    unsigned long EvictedUnused;
    unsigned long ResidentUnused;
    unsigned long Fallbacks;
    unsigned long FileReadCalls;
    unsigned long FileReadBytes;
} RCD_CCD_PROFILE, *PRCD_CCD_PROFILE;

/* DEV24/DEV26 CPU PROFILE: opt-in Win98/Win95 Pentium read-path timings
 * for CCD, CUE/BIN and NRG. Each OS profiles its own read-worker path.
 * All 64-bit totals are explicit low/high words;
 * dev17 CCD window PERFSTATUS ABI remains unchanged. TSC counts elapsed
 * clocks including stalls, interrupts and the measurement overhead. */
#define RCD_CPU_PROFILE_VERSION 0x00008024UL
typedef struct _RCD_CPU_PROFILE {
    unsigned long Version;
    unsigned long Target;
    unsigned long Enabled;
    unsigned long TscSupported;
    unsigned long WorkItems;
    unsigned long RequestedSectors;
    unsigned long DecodedFrames;
    unsigned long FileCalls;
    unsigned long TotalCyclesLo;
    unsigned long TotalCyclesHi;
    unsigned long FileCyclesLo;
    unsigned long FileCyclesHi;
    unsigned long MaxWorkCyclesLo;
    unsigned long MaxWorkCyclesHi;
    /* DEV24 append-only expansion of DEV18 CPUSTATUS (version bumped). */
    unsigned long ImageType;
    unsigned long EdcCalls;
    unsigned long EdcCyclesLo;
    unsigned long EdcCyclesHi;
    unsigned long CopyCalls;
    unsigned long CopyBytes;
    unsigned long CopyCyclesLo;
    unsigned long CopyCyclesHi;
    unsigned long TrackLookups;
    unsigned long TrackCyclesLo;
    unsigned long TrackCyclesHi;
    unsigned long WindowHits;
    unsigned long WindowMisses;
    unsigned long WindowFills;
    unsigned long BatchHits;
    unsigned long BatchFills;
    unsigned long BatchReadBytes;
    unsigned long FallbackReads;
} RCD_CPU_PROFILE, *PRCD_CPU_PROFILE;

typedef struct _RCD_DISC_MAP_QUERY {
    unsigned long Target;
} RCD_DISC_MAP_QUERY, *PRCD_DISC_MAP_QUERY;

typedef struct _RCD_DISC_MAP_DIAG {
    unsigned long Version;
    unsigned long Target;
    unsigned long Valid;
    unsigned long ImageType;
    unsigned long FileCount;
    unsigned long TrackCount;
    unsigned long TotalBytes;
    unsigned long LeadOutLba;
    char CuePath[RCD_DISC_MAP_PATH];
    RCD_DISC_TRACK_DESC Tracks[RCD_DISC_MAP_MAX_TRACKS];
} RCD_DISC_MAP_DIAG, *PRCD_DISC_MAP_DIAG;


/* RetroCD 0.66A7 D3: CD-Audio CDB and completed SRB response trace ABI. */
#define RCD_AUDIO_LOG_VERSION      0x00006673UL
#define RCD_AUDIO_LOG_SLOTS        64UL
#define RCD_AUDIO_CDB_MAX         12UL
#define RCD_AUDIO_REPLY_MAX       96UL

typedef struct _RCD_AUDIO_CDB_ENTRY {
    unsigned long Sequence;      /* first entry is 1 */
    unsigned long Target;        /* SCSI target, not drive letter */
    unsigned long CdbLength;     /* actual bytes captured, <=12 */
    unsigned char Cdb[RCD_AUDIO_CDB_MAX];
    unsigned long Completed;      /* nonzero after synchronous processing */
    unsigned long NtStatus;       /* return from RcdHandleScsi */
    unsigned long SrbStatus;      /* raw SRB status */
    unsigned long ScsiStatus;     /* raw SCSI status */
    unsigned long TransferLength; /* actual SRB data length */
    unsigned long ReplyLength;    /* bytes captured below */
    unsigned char Reply[RCD_AUDIO_REPLY_MAX];
} RCD_AUDIO_CDB_ENTRY, *PRCD_AUDIO_CDB_ENTRY;

typedef struct _RCD_AUDIO_CDB_LOG {
    unsigned long Version;
    unsigned long TotalSeen;     /* since driver load or AUDIOCLEAR */
    RCD_AUDIO_CDB_ENTRY Entries[RCD_AUDIO_LOG_SLOTS];
} RCD_AUDIO_CDB_LOG, *PRCD_AUDIO_CDB_LOG;

/* D10 diagnostic only: READ SUB-CHANNEL (42h) completed responses.
 * Dedicated trace ring; D9 transport / audio ABI is unchanged.
 * The driver captures the final SRB buffer AFTER RcdHandleScsi completes.
 * Repeated polls are decimated by LBA (75 frames) and status/track changes.
 */
#define RCD_SUB_TRACE_VERSION 0x000066A0UL
#define RCD_SUB_TRACE_SLOTS   64UL
#define RCD_SUB_CDB_BYTES     10UL
#define RCD_SUB_REPLY_BYTES   16UL

typedef struct _RCD_SUB_TRACE_ENTRY {
    unsigned long Sequence;       /* order among captured samples */
    unsigned long RequestNumber;  /* order among ALL READ SUB requests */
    unsigned long Target;
    unsigned long SnapshotSequence;
    unsigned long SnapshotCommand;
    unsigned long SnapshotAudioStatus;
    unsigned long SnapshotCurrentLba;
    unsigned long SnapshotStartLba;
    unsigned long SnapshotEndLba;
    unsigned long NtStatus;
    unsigned long SrbStatus;
    unsigned long ScsiStatus;
    unsigned long ReplyLength;
    unsigned char Cdb[RCD_SUB_CDB_BYTES];
    unsigned char Reply[RCD_SUB_REPLY_BYTES];
} RCD_SUB_TRACE_ENTRY, *PRCD_SUB_TRACE_ENTRY;

typedef struct _RCD_SUB_TRACE_LOG {
    unsigned long Version;
    unsigned long TotalRequests;
    unsigned long TotalCaptured;
    unsigned long TotalSkipped;
    RCD_SUB_TRACE_ENTRY Entries[RCD_SUB_TRACE_SLOTS];
} RCD_SUB_TRACE_LOG, *PRCD_SUB_TRACE_LOG;

/* 0.66A7 D5: tiny 9x user/kernel CDDA mailbox ABI. No kernel pointers. */
#define RCD_AUDIO_BRIDGE_VERSION 0x00006679UL
#define RCD_AUDIO_CMD_NONE      0UL
#define RCD_AUDIO_CMD_PLAY      1UL
#define RCD_AUDIO_CMD_PAUSE     2UL
#define RCD_AUDIO_CMD_RESUME    3UL
#define RCD_AUDIO_CMD_STOP      4UL
#define RCD_AUDIO_ST_PLAYING    0x11UL
#define RCD_AUDIO_ST_PAUSED     0x12UL
#define RCD_AUDIO_ST_FINISHED   0x13UL
#define RCD_AUDIO_ST_FAILED     0x14UL
#define RCD_AUDIO_ST_IDLE       0x15UL

typedef struct _RCD_AUDIO_MESSAGE {
    unsigned long Version;
    unsigned long Target;
    unsigned long Sequence;
    unsigned long Command;
    unsigned long StartLba;
    unsigned long EndLba;  /* exclusive disc LBA */
    unsigned long CurrentLba;
    unsigned long AudioStatus;
    unsigned long MediaPresent;
    /* D9: output ports 0/1 map to DirectSound left/right. Ports 2/3 are
       reported and retained but have no separate physical output. */
    unsigned long VolumeSequence;
    unsigned char AudioChannel[4]; /* 0 mute, 1 left, 2 right, 3 L+R */
    unsigned char AudioVolume[4];  /* 0..255 */
} RCD_AUDIO_MESSAGE, *PRCD_AUDIO_MESSAGE;


/* x86 Win9x user/kernel/PDR wire-layout contract.  VC5 compatible:
 * a mismatched size or offset is a compile error, not a runtime check. */
#if defined(_WIN32) || defined(_M_IX86)
#include <stddef.h>
/* GET_DISC_MAP returns the full fixed-size map snapshot on both buses.
 * Keep its binary contract identical for the CLI and CD-Audio worker. */
typedef char RCD_ABI_DISC_MAP_DIAG_5044[(sizeof(RCD_DISC_MAP_DIAG) == 5044) ? 1 : -1];
typedef char RCD_ABI_DISC_MAP_DIAG_TRACKS292[(offsetof(RCD_DISC_MAP_DIAG, Tracks) == 292) ? 1 : -1];
typedef char RCD_ABI_DISC_HEADER_292[(sizeof(RCD_DISC_MAP_HEADER) == 292) ? 1 : -1];
typedef char RCD_ABI_DISC_HEADER_PATH32[(offsetof(RCD_DISC_MAP_HEADER, CuePath) == 32) ? 1 : -1];
typedef char RCD_ABI_DISC_FILE_296[(sizeof(RCD_DISC_FILE_DESC) == 296) ? 1 : -1];
typedef char RCD_ABI_DISC_FILE_SIZE276[(offsetof(RCD_DISC_FILE_DESC, SizeLow) == 276) ? 1 : -1];
typedef char RCD_ABI_DISC_TRACK_48[(sizeof(RCD_DISC_TRACK_DESC) == 48) ? 1 : -1];
typedef char RCD_ABI_DISC_TRACK_LBA32[(offsetof(RCD_DISC_TRACK_DESC, DiscStartLba) == 32) ? 1 : -1];
typedef char RCD_ABI_DISC_TRACK_PAYLOAD40[(offsetof(RCD_DISC_TRACK_DESC, PayloadOffset) == 40) ? 1 : -1];
typedef char RCD_ABI_DISC_NRG_OFFSET_8[(sizeof(RCD_DISC_NRG_OFFSET) == 8) ? 1 : -1];
typedef char RCD_ABI_DISC_CCD_EXTRA_268[(sizeof(RCD_DISC_CCD_EXTRA) == 268) ? 1 : -1];
typedef char RCD_ABI_DISC_CCD_INDEX_12[(sizeof(RCD_DISC_CCD_INDEX) == 12) ? 1 : -1];
typedef char RCD_ABI_DISC_DPM_16[(sizeof(RCD_DPM_PROFILE) == 16) ? 1 : -1];
typedef char RCD_ABI_AUDIO_MSG_48[(sizeof(RCD_AUDIO_MESSAGE) == 48) ? 1 : -1];
typedef char RCD_ABI_AUDIO_MSG_LBA24[(offsetof(RCD_AUDIO_MESSAGE, CurrentLba) == 24) ? 1 : -1];
typedef char RCD_ABI_AUDIO_MSG_CHANNEL40[(offsetof(RCD_AUDIO_MESSAGE, AudioChannel) == 40) ? 1 : -1];
typedef char RCD_ABI_AUDIO_MSG_VOLUME44[(offsetof(RCD_AUDIO_MESSAGE, AudioVolume) == 44) ? 1 : -1];
#endif

#endif
