/* WIN95_R0_STREAM_1
 * RetroCD Win95-compatible WDM bus
 * RCDBUS.SYS - Win98 WDM parent + dynamic virtual SCSI target count
 *
 * Goal of this revision:
 *   1. Keep the private PDR <-> WDM bridge recovered from DT 3.47.
 *   2. Act as a minimal WDM bus enumerator.
 *   3. Report exactly one child PDO whose hardware ID is
 *          *RCDPRT&0&0&0
 *      so Windows 98 can match RCDPRT.INF and load RCDPRT.PDR via *IOS.
 *
 * 0.65 keeps the proven 0.44d8 ISO2048/PDR path and the strict
 * drive-letter policy from 0.45g, and adds persistent target/letter
 * configuration across reboot.  The PDR/SYS contract remains:
 *   - d347prt calls Dispatch(Context, Srb)
 *   - backend returns AL=0 only after SrbStatus/DataBuffer are final
 *   - PDR completes through the IOS callback-entry chain
 *   - no worker retains an IOS IOP after PDR returns
 */

#include "..\RCD_RELEASE.H"
#include "../GENERAL/RCD_VERSION.H"
#define RCD_GD3_BUS95 1
#include "..\\GENERAL\\BUS_SHARED_CONSTANTS.H"
#include <wdm.h>
#include <string.h>
#include "..\RCDDISC.H"
#include "..\GENERAL\DPM_PROFILE.H"
#include "..\FORMATS\MDS\DPM_MAP.H"
#include "..\FORMATS\CCD\FULL_TOC.H"
#include "..\FORMATS\CCD\MODE_SENSE_2A.H"
#include "..\SECTOR\SUBCHANNEL.H"
#include "..\FORMATS\NRG\TRACK_BYTE_OFFSETS.H"
#include "..\GENERAL\BUS_DISC_MAP_VALIDATE.H"
#include "..\GENERAL\BUS_PVD_VALIDATE.H"
/* DEV27 A/B: same slicing-by-4 EDC as DEV25 Win98.  Only the CRC
 * arithmetic changes; raw-sector classification, ECC, IFSMgr and
 * the DEV26 CPU profiler are unchanged. */
#define RCD_FAST_EDC_SLICE4
#include "..\SECTOR\CD_INTEGRITY.H"
#include "../SECTOR/XA_HEADER.H"
#undef RCD_FAST_EDC_SLICE4
#if !RCD_RELEASE_BUILD
#include "..\DIAG\PDR_TRACE.H"
#endif
#include "..\FORMATS\MDX\MOUNT_PACKET.H"
#include "..\SECTOR\SECTOR_ERROR.H"
#include "..\FORMATS\MDX\INFLATE.H"
#include "..\FORMATS\MDX\MULTITRACK_RUNTIME.H"
#include "..\SECTOR\READ_CD_MSF.H"

/*
 * Win95 strict-import load probe.
 *
 * Keep every static NTOSKRNL/HAL import inside the set already proven to
 * load in DAEMON Tools 3.47 on this exact Win95 machine.  These local
 * wrappers deliberately remove the four remaining RcdBus-only imports:
 *   DbgPrint, KeGetCurrentIrql, memcpy, memset.
 *
 * This Win95 branch keeps the import set inside the subset proven by the
 * real DAEMON Tools 3.47 d347bus.sys import table.
 *
 * WIN95_R0_STREAM_1 does NOT preload an ISO into RAM and does NOT traverse
 * Win95 NTKERN FILE_OBJECT/DEVICE_OBJECT layouts.  Instead, RCDPRT.PDR
 * exposes three locked callbacks backed by IFSMgr_Ring0_FileIO:
 *   +10 open/get-size
 *   +14 read
 *   +18 close
 * RCDBUS keeps only a small per-unit ring-0 file handle and reads sectors
 * on demand in chunks of at most 64 KiB.
 */
static VOID RcdMemZero(PVOID Destination, ULONG Length)
{
    PUCHAR p = (PUCHAR)Destination;
    while (Length != 0) {
        *p++ = 0;
        --Length;
    }
}

/* Keep the Win95 REP MOVSD copy on 386/486. */

/* 0.71: retain the existing GET_DIAG ABI for installation and recovery,
 * but compile costly D90 timers and per-IOS-hit profiling out of release.
 * Set to 1 only in a dedicated diagnostic build. */
#define RCD_071_PERF_DIAGNOSTICS 0

static VOID RcdMemCopy(PVOID Destination, const VOID *Source, ULONG ByteCount)
{
    /* ByteCount must not be named Length: MASM LENGTH is an operator,
     * and MSVC's inline assembler rejects 'mov ecx, Length' (C2400).
     * Preserve nonvolatile registers, ES and EFLAGS (including DF). The
     * destination of MOVS uses ES, which is made equal to the C data DS.
     * Source/destination may be unaligned; REP MOVSD works on 386/486.
     * DWORDs first, then 0..3 remaining bytes; zero Length is legal. */
    __asm {
        pushfd
        push esi
        push edi
        push es
        push ds
        pop es
        mov edi, Destination
        mov esi, Source
        mov ecx, ByteCount
        mov edx, ecx
        shr ecx, 2
        cld
        rep movsd
        mov ecx, edx
        and ecx, 3
        rep movsb
        pop es
        pop edi
        pop esi
        popfd
    }
}

static ULONG __cdecl RcdNoDbgPrint(PCSTR Format, ...)
{
    UNREFERENCED_PARAMETER(Format);
    return 0;
}

static KIRQL RcdGetCurrentIrql(VOID)
{
    /* Loader probe only: avoid the extra HAL import on Win95. */
    return PASSIVE_LEVEL;
}

#ifdef RtlZeroMemory
#undef RtlZeroMemory
#endif
#define RtlZeroMemory(Destination,Length) \
    RcdMemZero((Destination),(ULONG)(Length))

#ifdef RtlCopyMemory
#undef RtlCopyMemory
#endif
#define RtlCopyMemory(Destination,Source,Length) \
    RcdMemCopy((Destination),(Source),(ULONG)(Length))

#define DbgPrint                    RcdNoDbgPrint
#define KeGetCurrentIrql            RcdGetCurrentIrql





#include "..\GENERAL\RCD_CONTROL_CODES.H"

/* DEV26: Win95 opt-in Pentium read-profile ABI, matching BUS98. */



/* D86: two reusable single-sector requests per target (8 * 2 * 2 KiB).
 * Multi-sector SRBs keep the exact D83 dynamic-buffer path. */
#define RCD_FAST_READ_SLOTS_PER_UNIT 2UL
/* Win95 CUE/BIN: at most 37,632 bytes of temporary raw-sector data. */
#define RCD_CUE_RAW_MAX_FRAME   2448UL
/* Four shared 128-KiB windows. D89 stores the original physical CUE
 * sectors (2352 bytes) in these buffers, without unpacking a second
 * normalized copy. ISO remains logical 2048-byte sectors. Keep total
 * nonpaged window payload at 512 KiB for 8-16 MB Win95 systems. */
/* D88: a ready window may complete SCSI READ directly in the IOS callback.
 * Misses still follow D86's original asynchronous VMM file worker. */
#define RCD_WINDOW_SLOT_COUNT   4UL
#define RCD_WINDOW_BLOCKS       64UL
#define RCD_WINDOW_BYTES        (RCD_WINDOW_BLOCKS * RCD_SECTOR_SIZE)
/* Bounded copy under the existing IOS/worker cache lock (16 KiB).
 * Applies only to fast DPM filesystem reads, not StarForce probes. */
#define RCD_95_CACHE_COPY_MAX_BLOCKS 8UL
/* DEV16 A/B: bounded CCD prefetch after DEV15 EDC-only cooked checking.
 * 32 * 2448 bytes still fits the existing 128-KiB Win95 raw window. */
#define RCD_95_CCD_PREFETCH_BLOCKS 32UL


typedef VOID (NTAPI *PRCD_DIAG_SNAPSHOT)(
    PVOID Context,
    PULONG Values,
    ULONG DwordCount
    );

typedef ULONG (NTAPI *PRCD_MEDIA_NOTIFY)(
    ULONG Target,
    ULONG Present
    );

typedef ULONG (NTAPI *PRCD_GET_DRIVE_LETTER)(ULONG Target);
typedef VOID (NTAPI *PRCD_PDR_ASYNC_COUNT)(PVOID Context, PVOID Srb);
/* Optional historical diagnostic callback; matched PDR publishes zero. */
#if !RCD_RELEASE_BUILD
typedef ULONG (NTAPI *PRCD_PDR_TRACE_SNAPSHOT)(PVOID Buffer, ULONG Capacity, ULONG Clear);
#endif
typedef ULONG (NTAPI *PRCD_GET_TARGET_CONFIG)(ULONG Target);

/* Win95-only PDR -> IFSMgr file-I/O bridge. */
typedef ULONG (NTAPI *PRCD_FILE_OPEN)(PCSTR Path, PULONG SizeOut);
typedef ULONG (NTAPI *PRCD_FILE_READ)(
    ULONG FileHandle,
    PVOID Buffer,
    ULONG Length,
    ULONG Offset,
    PULONG BytesRead
    );
typedef ULONG (NTAPI *PRCD_FILE_CLOSE)(ULONG FileHandle);

typedef struct _RCD_DT_INTERFACE {
    ULONG InFlags;              /* +00, PDR supplies 1 */
    ULONG UnitCount;            /* +04, PDR supplies 8 */
    PVOID PdrCallback08;        /* +08 */
    PVOID PdrCallback0C;        /* +0C */
    PVOID PdrCallback10;        /* +10 Win95 file open/get-size */
    PVOID PdrCallback14;        /* +14 Win95 file read */
    PVOID PdrCallback18;        /* +18 Win95 file close */
    PVOID ScsiDispatch;         /* +1C backend SCSI dispatcher */
    PVOID Callback20;           /* +20 future async IOP completion check */
    PVOID Callback24;           /* +24 pinned target drive letter */
    PVOID Reserved28;           /* +28 PDR async reset */
    PVOID Reserved2C;           /* +2C PDR async notify */
    PVOID Reserved30;           /* +30 */
    PVOID Callback34;           /* +34 */
    PVOID Callback38;           /* +38 */
    PVOID Callback3C;           /* +3C */
    PVOID Callback40;           /* +40 */
    PVOID BackendGlobal44;      /* +44 */
} RCD_DT_INTERFACE, *PRCD_DT_INTERFACE;

typedef char RCD_DT_INTERFACE_MUST_BE_48[
    (sizeof(RCD_DT_INTERFACE) == 0x48) ? 1 : -1
];

#include "..\GENERAL\BUS_CONTEXT.H"

typedef struct _RCD_MOUNT_REQUEST {
    ULONG Target;
    WCHAR Path[RCD_MAX_PATH];


    /*
     * Exact Win9x ANSI pathname bytes supplied by RetroCD.exe.
     * BUS98 has a shorter request structure and safely ignores this
     * trailing Win95-only extension.
     */
    CHAR AnsiPath[RCD_MAX_PATH];
} RCD_MOUNT_REQUEST, *PRCD_MOUNT_REQUEST;

#include "..\GENERAL\RCD_UNIT_ABI.H"

typedef struct _RCD_UNIT_STATE {
    volatile ULONG Active;
    ULONG DesiredLetter;
    ULONG IsoRingHandle;         /* IFSMgr global ring-0 file handle */
    volatile ULONG MediaPresent;
    volatile ULONG SectorCount;
    ULONG ReadCount;
    ULONG LastLba;
    ULONG LastBlocks;
    ULONG LastStatus;
    ULONG LastOpcode;
    ULONG LastIrql;
    UCHAR SenseKey;
    UCHAR SenseAsc;
    UCHAR SenseAscq;
    UCHAR UnitAttention;
    BOOLEAN SenseInformationValid;
    ULONG SenseInformationLba;
    volatile ULONG ReadBlockBytes; /* 2048 cooked or real 2352 raw READ(10) */
    WCHAR MountedPath[RCD_MAX_PATH];
    ULONG MountedImageType;
    ULONG CueFileCount;
    ULONG CueFileHandles[RCD_DISC_MAP_MAX_FILES];
    ULONG CcdSubHandle;  /* optional IFSMgr sidecar, on-demand only */
    ULONG CcdSubBytes;
    PVOID DiscMap;
    ULONG DiscMapBytes;
    /* Shared per-disc DPM; MDS borrows mapped data, MDX owns a copy. */
    PRCD_DPM_PROFILE DpmProfile;
    PRCD_DPM_PROFILE DpmOwnedProfile;
    ULONG DpmPhaseOriginMs;      /* fixed spindle epoch for this disc */
    ULONG DpmPhaseOriginAngle256; /* DPM sector angle at epoch */
    ULONG ReadSpeedKbps;
    BOOLEAN DpmPositionValid;
    volatile BOOLEAN DpmEnabled;
    /* Lightweight access-pattern policy; no clock or locking in non-DPM path. */
    ULONG DpmReadLastEndLba;
    ULONG DpmReadLinearStreak;
    BOOLEAN DpmReadSeen;
} RCD_UNIT_STATE, *PRCD_UNIT_STATE;

#include "..\GENERAL\DPM_UNIT_STATE.H"
#include "..\GENERAL\DPM_TIMING.H"

/* 0.75 MDX: the same bounded runtime as Win98, held in DiscMap. The
 * only Win95-specific resource is the existing PDR/IFSMgr file handle. */
#include "..\GENERAL\BUS_MDX_RUNTIME.H"

typedef struct _RCD_MDX_READ_CONTEXT95 {
    ULONG Handle;
    ULONG FileBytes;
} RCD_MDX_READ_CONTEXT95, *PRCD_MDX_READ_CONTEXT95;

#include "..\GENERAL\BUS_PERSIST_CONFIG.H"

typedef enum _RCD_WORK_TYPE {
    RcdWorkUnmount = 1,
    RcdWorkRead = 2,
    RcdWorkScsiEject = 3,
    RcdWorkAsyncImageRead = 4,
    RcdWorkAsyncScsiResume = 5,
    RcdWorkStop = 6
} RCD_WORK_TYPE;

/* DT347 shutdown sentinel has the same Link/Type prefix as a work item. */
#include "..\GENERAL\BUS_STOP_ITEM.H"

typedef struct _RCD_WORK_ITEM {
    LIST_ENTRY Link;
    RCD_WORK_TYPE Type;
    ULONG Target;
    BOOLEAN WaitForCompletion;
    UCHAR Reserved[3];
    KEVENT DoneEvent;
    NTSTATUS Status;
    PVOID Srb;
    ULONG Lba;
    ULONG Blocks;
    ULONG ReadBlockBytes;
    ULONG FailureLba;
    BOOLEAN FailureLbaValid;
    PUCHAR AsyncBuffer;
    ULONG AsyncBytes;
    volatile LONG AsyncReady;
    struct _RCD_WORK_ITEM *AsyncOwner;
    UCHAR AsyncSubQuery;
    PVOID FastReadSlot;       /* D86 internal owner; NULL for D83 allocation */
    ULONG QueuedAtMs;        /* D90 timestamp, never exposed to PDR/IOS */
    ULONG DpmBeginMs;        /* CDB admission time; DPM worker only */
    BOOLEAN DpmTimingRead;  /* captured at admission, not reconstructed later */
} RCD_WORK_ITEM, *PRCD_WORK_ITEM;

enum {
    RcdFastSlotFree = 0,
    RcdFastSlotClaimed = 1,
    RcdFastSlotAwaitAck = 2
};

/* No 520-KiB DT cache or D85 read-ahead. The two work items and 2-KiB
 * payload live together so an ordinary one-sector READ has zero pool
 * allocations. The slot is not reusable until IOS completion is ACKed. */
typedef struct _RCD_FAST_READ_SLOT {
    ULONG State;             /* protected by gRcdAsyncLock */
    RCD_WORK_ITEM Owner;
    RCD_WORK_ITEM Load;
    UCHAR Data[RCD_SECTOR_SIZE];
} RCD_FAST_READ_SLOT, *PRCD_FAST_READ_SLOT;

/* Only the existing single Win95 VMM worker accesses these records or
 * their Data buffers.  Media changes only advance an epoch after the
 * established no-pending-IOS gate; they do not free worker-owned RAM. */
typedef struct _RCD_READ_WINDOW {
    PUCHAR Data;
    ULONG Target;
    ULONG MediaEpoch;
    ULONG StartLba;
    ULONG Blocks;
    ULONG LastUse;
    ULONG Ready;
    ULONG StorageSectorBytes;  /* 2048 ISO, 2048/2352 CUE */
    ULONG PayloadOffset;      /* 0 ISO, +16 MODE1, +24 MODE2 */
    ULONG ProfileTracked;
    ULONG ProfileUsedMask;    /* opt-in unique use of 32 CCD sectors */
} RCD_READ_WINDOW, *PRCD_READ_WINDOW;

typedef struct _RCD_DIAG_STATE {
    ULONG Signature;
    ULONG Version;
    ULONG DriverLoaded;
    ULONG ControlReady;
    ULONG ChildCreated;
    ULONG ChildStarted;
    ULONG PdrConnectCount;
    ULONG BridgeAcceptedCount;
    ULONG PingCount;
    ULONG LastClientDevNode;
    ULONG RequestedVersion;
    ULONG SnapshotCount;

    /* Exact order of the 17 DWORD diagnostics exported by RCDPRT.PDR. */
    ULONG Stage;
    ULONG Error;
    ULONG LastAep;
    ULONG AepCount;
    ULONG ChildDevNode;
    ULONG ParentDevNode;
    ULONG ParentStatus;
    ULONG ParentProblem;
    ULONG PrivateDword;
    ULONG FastIo;
    ULONG BridgeContext;
    ULONG Ddb;
    ULONG RegResult;
    ULONG InquiryCount;
    ULONG ConfigCount;
    ULONG LastIspResult;
    ULONG LastTarget;

    /* Win95 ISO mount diagnostics. */
    ULONG MountStage;
    ULONG MountStatus;
    ULONG MountBytesRead;
    ULONG MountPvdDword0;
    ULONG MountPvdDword1;

    /* D78: append-only counters for the failing Win95 D77 pending-IOS
     * path. Existing PDR/diagnostic fields retain their exact offsets. */
    ULONG ReadCdbCount;
    ULONG ReadQueuedCount;
    ULONG WorkerEnteredCount;
    ULONG WorkerReadCount;
    ULONG WorkerReadOkCount;
    ULONG WorkerReadFailCount;
    ULONG LastWorkerReadStatus;
    ULONG ResumeNotifyCount;
    ULONG AsyncCheckCount;
    ULONG AsyncCheckReadyCount;
    ULONG AsyncCopyOkCount;
    ULONG AsyncCopyFailCount;
    ULONG AsyncAckCount;
    ULONG FileReadRequested;
    ULONG FileReadActual;
    ULONG FileReadReturn;

    /* D79: append-only diagnostics for READ CDBs rejected before enqueue.
     * Do not move the legacy 34 DWORDs or the D78 16 DWORDs. */
    ULONG ReadGateAttempts;
    ULONG ReadGateNoQueue;
    ULONG ReadGateLastReason;
    ULONG ReadGateReasonMask;
    ULONG ReadGateLastLba;
    ULONG ReadGateLastBlocks;
    ULONG ReadGateSrbBytes;
    ULONG ReadGateRequestedBytes;
    ULONG ReadGateFlags;
    ULONG ReadGateLastStatus;

    /* D83 Win95 CUE throughput profile.  Append only; D78/D79 ABI stays. */
    ULONG CueReadRequests;
    ULONG CueReadSingleRequests;
    ULONG CueReadMultiRequests;
    ULONG CueReadLogicalBlocks;
    ULONG CueReadMaxBlocks;
    ULONG CueIfsCalls;
    ULONG CueIfsBatchedCalls;
    ULONG CueIfsBytesRequested;

    /* D86 append-only Win95 reusable request-object diagnostics. */
    ULONG FastPoolQueued;
    ULONG FastPoolDynamic;
    ULONG FastPoolRetired;
    ULONG FastPoolRecycled;

    /* D87 append-only window-cache counters. Win98 ABI is unchanged. */
    ULONG WindowHits;
    ULONG WindowMisses;
    ULONG WindowFills;
    ULONG WindowFillFailures;
    ULONG WindowEvictions;
    ULONG WindowBlocksLoaded;
    ULONG WindowAllocated;
    ULONG WindowFallbacks;

    /* D88 append-only: bypassed worker vs. sent to existing worker. */
    ULONG SyncCacheHits;
    ULONG SyncCacheMisses;
    ULONG SyncCacheGated;

    /* D90 append-only Win95 millisecond diagnostics. No pre-D90 offsets
     * or completion/ACK contracts change. All accumulators are worker-
     * owned; counters may wrap after long uptime or >=4 GiB reads. */
    ULONG PerfQueueWaitMs;
    ULONG PerfQueueWaitMaxMs;
    ULONG PerfQueueSamples;
    ULONG PerfWorkerReadMs;
    ULONG PerfWorkerReadMaxMs;
    ULONG PerfWorkerSamples;
    ULONG PerfWindowFillMs;
    ULONG PerfWindowFillMaxMs;
    ULONG PerfWindowSamples;
    ULONG PerfFileReadMs;
    ULONG PerfFileReadMaxMs;
    ULONG PerfFileReadCalls;
    ULONG PerfFileReadBytes;
} RCD_DIAG_STATE, *PRCD_DIAG_STATE;

#include "..\GENERAL\BUS_DEVICE_EXTENSION.H"

/*
 * Live DT 3.47 / Win95 object sizes:
 *   FDO DeviceExtensionSize = 0x74
 *   child PDO DeviceExtensionSize = 0x34
 * Our private fields occupy only the prefix; allocate/zero the full DT-sized
 * regions so the WDM objects have the same visible allocation contract.
 */
#define RCD_DT_FDO_EXTENSION_SIZE 0x74
#define RCD_DT_PDO_EXTENSION_SIZE 0x34

/*
 * Win98 FAST_IO_DISPATCH is 0x70 bytes on x86.  DT 3.47 uses an extended
 * 0x74-byte object with a private callback pointer immediately after it.
 */
#include "..\GENERAL\BUS_FASTIO_BRIDGE.H"

#include "..\GENERAL\BUS_FASTIO_SIZE_ASSERT.H"

static RCD_FASTIO_BRIDGE gRcdFastIo;
static RCD_BUS_CONTEXT gRcdBusContext;

/* 9.2 diagnostics only. Never modifies SRB, audio status, or file data. */

#if !RCD_RELEASE_BUILD
static KSPIN_LOCK gRcdAudioLogLock;
static RCD_AUDIO_CDB_LOG gRcdAudioLog;
/* D10 independent sampled READ SUB-CHANNEL ring and filter state. */
static KSPIN_LOCK gRcdSubTraceLock;
static RCD_SUB_TRACE_LOG gRcdSubTrace;
#endif
#if !RCD_RELEASE_BUILD
static ULONG gRcdSubLastLba;
static ULONG gRcdSubLastSequence;
static ULONG gRcdSubLastCommand;
static ULONG gRcdSubLastAudioStatus;
static UCHAR gRcdSubLastStatus;
static UCHAR gRcdSubLastTrack;
static UCHAR gRcdSubLastRequestKind;
#endif

static RCD_DIAG_STATE gRcdDiag;
static PRCD_MEDIA_NOTIFY gRcdMediaNotify;
#if !RCD_RELEASE_BUILD
static PRCD_PDR_TRACE_SNAPSHOT gRcdPdrTraceSnapshot;
#endif
static PRCD_GET_DRIVE_LETTER gRcdGetDriveLetter;
static PRCD_FILE_OPEN gRcdFileOpen;
static PRCD_FILE_READ gRcdFileRead;
static PRCD_FILE_CLOSE gRcdFileClose;
/* Only the existing Win95 VMM worker writes the live sample.  Published
 * per-target totals are synchronized by gRcdAsyncLock; the IOS hit path
 * updates its hit counters while holding that same existing lock. */
static RCD_CPU_PROFILE gRcdCpuProfiles95[RCD_DT_UNIT_COUNT];
static RCD_CPU_PROFILE gRcdCpuWorkSample95;
static BOOLEAN gRcdCpuWorkActive95;
static PRCD_PDR_ASYNC_COUNT gRcdAsyncNotify;
static PRCD_PDR_ASYNC_COUNT gRcdAsyncReset;
static KSPIN_LOCK gRcdAsyncLock;
static PRCD_WORK_ITEM gRcdAsyncPending[RCD_DT_UNIT_COUNT];
static RCD_FAST_READ_SLOT
    gRcdFastReadSlots[RCD_DT_UNIT_COUNT][RCD_FAST_READ_SLOTS_PER_UNIT];
static RCD_READ_WINDOW gRcdReadWindows[RCD_WINDOW_SLOT_COUNT];
/* DEV17: all snapshot/hit/fill edits share the existing async lock. */
static RCD_CCD_PROFILE gRcdCcdProfiles[RCD_DT_UNIT_COUNT];
static ULONG gRcdReadWindowClock;
static volatile ULONG gRcdReadMediaEpoch[RCD_DT_UNIT_COUNT];
static BOOLEAN gRcdMediaUpdating[RCD_DT_UNIT_COUNT];
/* SCSI admission and deferred eject; protected by existing async lock.
 * Win95 has only ONE VMM worker and may not wait for its own queued READ. */
static ULONG gRcdScsiActive95[RCD_DT_UNIT_COUNT];
static PRCD_WORK_ITEM gRcdDeferredScsiEject95[RCD_DT_UNIT_COUNT];
/* Avoid an extra spinlock and an 8-target scan for every READ on 486. */
static volatile ULONG gRcdDeferredScsiEjectCount95;
static LONG gRcdPreventRemoval[RCD_DT_UNIT_COUNT];
static BOOLEAN gRcdAdapterRefreshing;
static ULONG gRcdIosCompletionInFlight;
static PDEVICE_OBJECT gRcdControlDevice;
static BOOLEAN gRcdControlLinkCreated;
static volatile BOOLEAN gRcdAdapterPresent;
static volatile ULONG gRcdActiveUnitCount;
static KEVENT gRcdChildRemovedEvent;
static HANDLE gRcdRegistryKey;

/* Per-target ISO/media state. Only the worker thread owns image handles. */
static RCD_UNIT_STATE gRcdUnits[RCD_DT_UNIT_COUNT];
static VOID RcdAudioResetTarget(ULONG Target);
#include "..\DIAG\SUBCHANNEL_Q_DIAG.H"

/* PASSIVE_LEVEL backend worker queue. */
static LIST_ENTRY gRcdWorkQueue;
static KSPIN_LOCK gRcdWorkLock;
static ULONG gRcdVmmSemaphore;
static volatile ULONG gRcdVmmThreadHandle;
static volatile BOOLEAN gRcdWorkerStop;
static volatile BOOLEAN gRcdWorkerStarted;
static BOOLEAN gRcdWorkerStarting; /* protected by gRcdAsyncLock */

/* IDs returned by the child PDO. */
/* Win95/NTKERN follows the same child identity pattern observed in DT 3.47:
 * a bus-qualified DeviceID creates Enum\PCI\...; the star-prefixed string
 * is a HardwareID used by RcdPrt.inf for matching. */
static WCHAR gRcdDeviceId[] = L"PCI\\RCDPRT&0&0&0";
static WCHAR gRcdHardwareIds[] = L"*RCDPRT&0&0&0\0";
static WCHAR gRcdCompatibleIds[] = L"GEN_SCSIADAPTER\0";
static WCHAR gRcdInstanceId[] = L"0000";
static WCHAR gRcdDescription[] = L"RetroCD IOS Bridge " RCD_VERSION_WSTRING;
static WCHAR gRcdLocation[] = L"RetroCD virtual SCSI bus";

static ULONG NTAPI RcdScsiDispatch(PVOID Context, PVOID Request);
static ULONG __stdcall RcdWorkerThread(PVOID ThreadSlot);
static ULONG RcdVmmCreateSemaphore(VOID);
static VOID RcdVmmDestroySemaphore(ULONG Semaphore);
static VOID RcdVmmWaitSemaphore(ULONG Semaphore);
static VOID RcdVmmSignalSemaphore(ULONG Semaphore);
static ULONG RcdVmmCreateThread(PVOID Slot);
static VOID RcdVmmBoostThread(ULONG ThreadHandle);
static NTSTATUS RcdStartWorker(VOID);
static VOID RcdStopWorker(VOID);
static VOID RcdQueueWork(PRCD_WORK_ITEM Item);
static NTSTATUS RcdSubmitControlWork(PRCD_WORK_ITEM Item);
static NTSTATUS RcdWorkerAsyncImageRead(PRCD_WORK_ITEM Item);
static BOOLEAN RcdWindowReadSingle95(ULONG Target, PRCD_UNIT_STATE Unit,
                                    ULONG Lba, PUCHAR Dest);
static BOOLEAN RcdWindowReadMdxDpm95(ULONG Target, PRCD_UNIT_STATE Unit,
                                    ULONG Lba, PUCHAR Dest,
                                    PRCD_MDX_READ_CONTEXT95 Io);
static BOOLEAN RcdWindowCopyHitLocked95(ULONG Target, ULONG Lba,
                                        PUCHAR Dest);
static ULONG RcdWindowCopyCachedRun95(ULONG Target, ULONG Lba,
                                    ULONG Blocks, PUCHAR Dest);
static BOOLEAN RcdWindowTrySyncRead95(PVOID Srb, ULONG Target,
                                      ULONG Lba, ULONG Blocks);
static VOID RcdWindowInvalidateTarget95(ULONG Target);
static VOID RcdWindowFreeAll95(VOID);
static NTSTATUS RcdQueueAsyncImageRead(PVOID Srb, ULONG Target,
                                      ULONG Lba, ULONG Blocks,
                                      ULONG BlockBytes);
static PRCD_FAST_READ_SLOT RcdClaimFastReadSlot(ULONG Target);
static VOID RcdAbortFastReadSlot(PRCD_FAST_READ_SLOT Slot);
static VOID RcdRetireFastReadSlot(PRCD_FAST_READ_SLOT Slot);
static VOID NTAPI RcdAsyncCheck(PVOID Context, ULONG Target);
static VOID NTAPI RcdAsyncAck(PVOID Context);
static BOOLEAN RcdBeginMediaUpdate(ULONG Target);
static BOOLEAN RcdBeginMediaQuiesce95(ULONG Target);
static BOOLEAN RcdBeginScsiEject95(ULONG Target);
static BOOLEAN RcdScsiSetPreventRemoval95(ULONG Target, BOOLEAN Prevent);
static BOOLEAN RcdWaitMediaDrain95(ULONG Target);
static BOOLEAN RcdPostponeScsiEject95(PRCD_WORK_ITEM Item);
static VOID RcdScheduleDeferredScsiEject95(VOID);
static VOID RcdEndMediaUpdate(ULONG Target);
static NTSTATUS RcdMountUserFile(
    PRCD_MOUNT_REQUEST Request,
    ULONG Target
    );
static VOID NTAPI RcdDiagSnapshot(PVOID Context, PULONG Values, ULONG DwordCount);
static NTSTATUS RcdCreateControlDevice(PDRIVER_OBJECT DriverObject);
static VOID RcdDeleteControlDevice(VOID);
static ULONG NTAPI RcdPdrConnect(
    ULONG DvtLoadHandle,
    PVOID RegistryDescriptor,
    ULONG Cookie,
    PRCD_DT_INTERFACE Interface,
    PVOID *ContextOut
    );

static NTSTATUS RcdStartCompletion(
    PDEVICE_OBJECT DeviceObject,
    PIRP Irp,
    PVOID Context
    );
static NTSTATUS RcdForwardStartSynchronously(
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp
    );

static NTSTATUS RcdAddDevice(
    PDRIVER_OBJECT DriverObject,
    PDEVICE_OBJECT PhysicalDeviceObject
    );
static NTSTATUS RcdDispatch(PDEVICE_OBJECT DeviceObject, PIRP Irp);
static VOID RcdUnload(PDRIVER_OBJECT DriverObject);

static NTSTATUS RcdFdoPnp(
    PDEVICE_OBJECT DeviceObject,
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp,
    PIO_STACK_LOCATION IrpSp
    );
static NTSTATUS RcdPdoPnp(
    PDEVICE_OBJECT DeviceObject,
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp,
    PIO_STACK_LOCATION IrpSp
    );
static NTSTATUS RcdEnsureChildPdo(PRCD_DEVICE_EXTENSION FdoExt);
static NTSTATUS RcdBuildBusRelations(PRCD_DEVICE_EXTENSION FdoExt, PIRP Irp);
static NTSTATUS RcdRefreshAdapter(VOID);
static NTSTATUS RcdFinishAdapterRefresh(VOID);
static NTSTATUS RcdPrepareUninstall(VOID);
static VOID RcdArmWin95NtKernReenumeration(PDEVICE_OBJECT PhysicalDeviceObject);
static NTSTATUS RcdAddUnit(ULONG Letter, PULONG TargetOut);
static NTSTATUS RcdRemoveUnit(ULONG Target);
static NTSTATUS RcdUnmountTarget(ULONG Target);
static VOID RcdFreeDiscMap(ULONG Target);
static VOID RcdCloseCueFiles95(PRCD_UNIT_STATE Unit);
static NTSTATUS RcdCueReadSector95(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest);
static NTSTATUS RcdCueValidateSector95(PRCD_UNIT_STATE Unit, ULONG Lba,
                                      PUCHAR RawFrame, BOOLEAN StrictEcc);
static NTSTATUS RcdRawReadSector95(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest);
static BOOLEAN RcdRawBlockAvailable(PRCD_UNIT_STATE Unit);
static NTSTATUS RcdCueReadBlocks95(PRCD_UNIT_STATE Unit, ULONG Lba,
                                  ULONG Blocks, PUCHAR Dest, PUCHAR *Scratch,
                                  PULONG FailedLba);
static NTSTATUS RcdMountDiscMap95(PVOID Buffer, ULONG InputBytes);
static NTSTATUS RcdMountMdx95(PVOID Buffer, ULONG InputBytes, ULONG Target);
static NTSTATUS RcdMountMdxMulti95(PVOID Buffer, ULONG InputBytes, ULONG Target);
static int RcdMdxRingRead95(void *Context, RCD_MDX_U32 Position,
                            RCD_MDX_U8 *Buffer, RCD_MDX_U32 Bytes);
static NTSTATUS RcdGetDiscMapDiag(ULONG Target, PRCD_DISC_MAP_DIAG Diag);
static ULONG RcdNotifyMediaChange(ULONG Target, ULONG Present);
static VOID RcdAnnounceMountedMedia(ULONG Target, ULONG WasPresent);
static ULONG RcdResolveTarget(ULONG Target);
static ULONG NTAPI RcdGetDesiredLetter(ULONG Target);
static NTSTATUS RcdOpenConfigKey(PUNICODE_STRING RegistryPath);
static NTSTATUS RcdSavePersistentConfig(VOID);
/* Obsolete PnP Trace* registry probes are omitted in release builds. */
#define RcdTraceRegDword(Name, Value) ((VOID)0)
static NTSTATUS RcdReturnAllocated(
    PIRP Irp,
    PVOID Source,
    ULONG Bytes
    );
static NTSTATUS RcdComplete(
    PIRP Irp,
    NTSTATUS Status,
    ULONG Information
    );


/*
 * Win98 IOS/SRB layout proven by 0.43a and by the Win98 DDK.
 */
#include "..\GENERAL\BUS_SRB_LAYOUT.H"

#include "..\GENERAL\BUS_SRB.H"

#include "..\GENERAL\BUS_TARGET.H"


/* 0.70 D36: preserve the old reader for reference, never restore CD-ROMs at boot. */


#include "..\GENERAL\BUS_PERSIST.H"

#include "..\GENERAL\BUS_SENSE_FORMAT.H"

#include "..\GENERAL\BUS_SENSE.H"

/* Port the already-tested Win98 CCD-only Full TOC and capabilities
 * responses. They are transport-independent and do no file I/O. */
#include "..\GENERAL\BUS_IS_CCD.H"

/* DEV26 Win95 baseline: reuse the DEV24 IOCTL structure, but collect
 * only the Win95 IFSMgr/VMM-worker stages.  All instrumentation is
 * disabled until CPUCLEAR.  In particular the original bytewise EDC
 * function and its bad-sector decisions are not modified. */
#if !RCD_RELEASE_BUILD
#include "../GENERAL/BUS_CPU_PROFILE.H"

#if !RCD_RELEASE_BUILD
static ULONG
RcdCpuFileRead95(ULONG Handle, PVOID Dest, ULONG Bytes,
                 ULONG Offset, PULONG Actual)
{
    ULONG ok;
    ULONGLONG start;
    if (!gRcdCpuWorkActive95)
        return gRcdFileRead(Handle, Dest, Bytes, Offset, Actual);
    start = RcdCpuReadTsc();
    ok = gRcdFileRead(Handle, Dest, Bytes, Offset, Actual);
    RcdCpuAddWords(&gRcdCpuWorkSample95.FileCyclesLo,
                     &gRcdCpuWorkSample95.FileCyclesHi,
                     RcdCpuReadTsc() - start);
    ++gRcdCpuWorkSample95.FileCalls;
    return ok;
}

static VOID
RcdCpuCopy95(PVOID Dest, const VOID *Source, ULONG Bytes)
{
    ULONGLONG start;
    if (!gRcdCpuWorkActive95) {
        RtlCopyMemory(Dest, Source, Bytes);
        return;
    }
    start = RcdCpuReadTsc();
    RtlCopyMemory(Dest, Source, Bytes);
    RcdCpuAddWords(&gRcdCpuWorkSample95.CopyCyclesLo,
                     &gRcdCpuWorkSample95.CopyCyclesHi,
                     RcdCpuReadTsc() - start);
    ++gRcdCpuWorkSample95.CopyCalls;
    gRcdCpuWorkSample95.CopyBytes += Bytes;
}

#else
#define RcdCpuFileRead95(Handle,Dest,Bytes,Offset,Actual) \
    gRcdFileRead((Handle),(Dest),(Bytes),(Offset),(Actual))
#define RcdCpuCopy95(Dest,Source,Bytes) \
    RtlCopyMemory((Dest),(Source),(Bytes))
#endif

static VOID
RcdCpuEndWorker95(ULONG Target, ULONG Blocks, ULONGLONG Elapsed)
{
    PRCD_CPU_PROFILE p;
    RCD_CPU_PROFILE *s = &gRcdCpuWorkSample95;
    ULONGLONG maximum;
    KIRQL irq;

    gRcdCpuWorkActive95 = FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    p = &gRcdCpuProfiles95[Target];
    if (p->Enabled) {
        ++p->WorkItems;
        p->RequestedSectors += Blocks;
        p->DecodedFrames += Blocks;
        p->FileCalls += s->FileCalls;
        p->EdcCalls += s->EdcCalls;
        p->CopyCalls += s->CopyCalls;
        p->CopyBytes += s->CopyBytes;
        p->TrackLookups += s->TrackLookups;
        p->WindowHits += s->WindowHits;
        p->WindowMisses += s->WindowMisses;
        p->WindowFills += s->WindowFills;
        p->FallbackReads += s->FallbackReads;
        RcdCpuAddWords(&p->TotalCyclesLo, &p->TotalCyclesHi, Elapsed);
        RcdCpuAddWords(&p->FileCyclesLo, &p->FileCyclesHi,
            (((ULONGLONG)s->FileCyclesHi) << 32) | s->FileCyclesLo);
        RcdCpuAddWords(&p->EdcCyclesLo, &p->EdcCyclesHi,
            (((ULONGLONG)s->EdcCyclesHi) << 32) | s->EdcCyclesLo);
        RcdCpuAddWords(&p->CopyCyclesLo, &p->CopyCyclesHi,
            (((ULONGLONG)s->CopyCyclesHi) << 32) | s->CopyCyclesLo);
        RcdCpuAddWords(&p->TrackCyclesLo, &p->TrackCyclesHi,
            (((ULONGLONG)s->TrackCyclesHi) << 32) | s->TrackCyclesLo);
        maximum = (((ULONGLONG)p->MaxWorkCyclesHi) << 32) |
                  p->MaxWorkCyclesLo;
        if (Elapsed > maximum) {
            p->MaxWorkCyclesLo = (ULONG)Elapsed;
            p->MaxWorkCyclesHi = (ULONG)(Elapsed >> 32);
        }
    }
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
}

#endif /* omit all Win95 CPU profiling functions */
#if RCD_RELEASE_BUILD
#define RcdCpuFileRead95(Handle,Dest,Bytes,Offset,Actual) \
    gRcdFileRead((Handle),(Dest),(Bytes),(Offset),(Actual))
#define RcdCpuCopy95(Dest,Source,Bytes) \
    RtlCopyMemory((Dest),(Source),(Bytes))
#endif

#include "..\GENERAL\BUS_TOC.H"

/* VMM ring-0 worker primitives, as used by DT347 on Win95/Win98.
 * The _Create_Thread selector differs on Win95 (00010105h); it is NOT
 * the Win98-only VMMCreateThreadEx (000101B4h). */

static ULONG
RcdVmmCreateSemaphore(VOID)
{
    ULONG sem = 0;
    __asm {
        xor ecx, ecx
        int 20h
        _emit 025h
        _emit 000h
        _emit 001h
        _emit 000h
        jc Rcd95SemFailed
        mov sem, eax
Rcd95SemFailed:
    }
    return sem;
}

static VOID
RcdVmmDestroySemaphore(ULONG Sem)
{
    __asm {
        mov eax, Sem
        int 20h
        _emit 026h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

static VOID
RcdVmmWaitSemaphore(ULONG Sem)
{
    __asm {
        mov eax, Sem
        mov ecx, 015h
        int 20h
        _emit 027h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

static VOID
RcdVmmSignalSemaphore(ULONG Sem)
{
    __asm {
        mov eax, Sem
        int 20h
        _emit 028h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

/* EDX is the pointer to our TCB slot.  Matching the original DT thunk,
 * the worker returns its former TCB in EAX; EDI is the required input of
 * VMMTerminateThread (00010107h). */
__declspec(naked) static VOID
RcdVmmThreadEntry(VOID)
{
    __asm {
        push edx
        call RcdWorkerThread
        mov edi, eax
        int 20h
        _emit 007h
        _emit 001h
        _emit 001h
        _emit 000h
Rcd95ThreadShouldNotReturn:
        jmp Rcd95ThreadShouldNotReturn
    }
}

static ULONG
RcdVmmCreateThread(PVOID Slot)
{
    ULONG thread = 0;
    __asm {
        mov eax, Slot
        push eax                    /* refData */
        push OFFSET RcdVmmThreadEntry
        xor eax, eax
        push eax                    /* ThreadType */
        push eax                    /* ES */
        push eax                    /* DS */
        push eax                    /* EIP */
        push eax                    /* CS */
        push eax                    /* ESP */
        push eax                    /* SS */
        int 20h
        _emit 005h                 /* Win95 VMMCreateThread */
        _emit 001h
        _emit 001h
        _emit 000h
        add esp, 36
        mov thread, eax
    }
    return thread;
}

static VOID
RcdVmmBoostThread(ULONG Thread)
{
    __asm {
        mov edi, Thread
        mov eax, 010h
        int 20h
        _emit 014h
        _emit 001h
        _emit 001h
        _emit 000h
    }
}

static VOID
RcdQueueWork(PRCD_WORK_ITEM Item)
{
    KIRQL oldIrql;

    /* RcdWorkStop is a shorter sentinel with only Link/Type. Never
     * write an extended field unless this is a real async-load item.
     * D88/D89 synchronous cache hits never get here. */
#if RCD_071_PERF_DIAGNOSTICS
    if (Item->Type == RcdWorkAsyncImageRead)
        Item->QueuedAtMs = RcdDpmGetTimeMs();
#endif
    KeAcquireSpinLock(&gRcdWorkLock, &oldIrql);
    InsertTailList(&gRcdWorkQueue, &Item->Link);
    KeReleaseSpinLock(&gRcdWorkLock, oldIrql);
    RcdVmmSignalSemaphore(gRcdVmmSemaphore);
}

#include "..\GENERAL\BUS_CONTROL_WORK.H"




static NTSTATUS
RcdMountUserFile(
    PRCD_MOUNT_REQUEST Request,
    ULONG Target
    )
{
    ULONG fileHandle;
    ULONG oldHandle;
    ULONG imageBytes;
    PUCHAR pvd;
    ULONG bytesRead;
    ULONG sectors;
    ULONG i;
    PRCD_UNIT_STATE unit;
    CHAR fallbackPath[RCD_MAX_PATH];
    PCSTR ansiPath;

    gRcdDiag.MountStage = 1;
    gRcdDiag.MountStatus = (ULONG)STATUS_SUCCESS;
    gRcdDiag.MountBytesRead = 0;
    gRcdDiag.MountPvdDword0 = 0;
    gRcdDiag.MountPvdDword1 = 0;

    if (Request == NULL ||
        Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Target].Active ||
        gRcdFileOpen == NULL ||
        gRcdFileRead == NULL ||
        gRcdFileClose == NULL) {
        gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_DEVICE_STATE;
        return STATUS_INVALID_DEVICE_STATE;
    }

    /*
     * RetroCD.exe supplies the exact Win9x path bytes in AnsiPath.  The
     * low-byte WCHAR conversion is only a compatibility fallback for older
     * user-mode binaries and is intentionally limited to single-byte paths.
     */
    ansiPath = Request->AnsiPath;
    if (ansiPath[0] == 0) {
        for (i = 0; i < RCD_MAX_PATH - 1 && Request->Path[i] != 0; i++) {
            if ((Request->Path[i] & 0xFF00) != 0) {
                gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_PARAMETER;
                return STATUS_INVALID_PARAMETER;
            }
            fallbackPath[i] = (CHAR)(Request->Path[i] & 0xFF);
        }
        fallbackPath[i] = 0;
        ansiPath = fallbackPath;
    }

    if (ansiPath[0] == 0) {
        gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_PARAMETER;
        return STATUS_INVALID_PARAMETER;
    }

    /*
     * Open through the locked RCDPRT.PDR callback.  The PDR is a real Win9x
     * VxD/IOS component and can call IFSMgr_Ring0_FileIO directly.  The
     * returned handle is global (R0_OPENCREATFILE), so it remains valid for
     * later SCSI reads regardless of caller process context.
     */
    gRcdDiag.MountStage = 2;
    imageBytes = 0;
    fileHandle = gRcdFileOpen(ansiPath, &imageBytes);

    if (fileHandle == 0 || imageBytes < (17UL * RCD_SECTOR_SIZE)) {
        if (fileHandle != 0) {
            (VOID)gRcdFileClose(fileHandle);
        }
        gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_HANDLE;
        return STATUS_INVALID_HANDLE;
    }

    pvd = (PUCHAR)ExAllocatePool(NonPagedPool, RCD_SECTOR_SIZE);
    if (pvd == NULL) {
        (VOID)gRcdFileClose(fileHandle);
        gRcdDiag.MountStatus = (ULONG)STATUS_INSUFFICIENT_RESOURCES;
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    bytesRead = 0;
    gRcdDiag.MountStage = 3;
    if (gRcdFileRead(fileHandle,
                     pvd,
                     RCD_SECTOR_SIZE,
                     16UL * RCD_SECTOR_SIZE,
                     &bytesRead) == 0) {
        ExFreePool(pvd);
        (VOID)gRcdFileClose(fileHandle);
        gRcdDiag.MountStatus = (ULONG)STATUS_UNSUCCESSFUL;
        return STATUS_UNSUCCESSFUL;
    }

    gRcdDiag.MountStage = 7;
    gRcdDiag.MountBytesRead = bytesRead;
    gRcdDiag.MountPvdDword0 = *((PULONG)(pvd + 0));
    gRcdDiag.MountPvdDword1 = *((PULONG)(pvd + 4));

    if (bytesRead != RCD_SECTOR_SIZE ||
        !RcdPvdPrimaryIdValid(pvd)) {
        ExFreePool(pvd);
        (VOID)gRcdFileClose(fileHandle);
        gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_PARAMETER;
        return STATUS_INVALID_PARAMETER;
    }

    sectors = RcdPvdVolumeSectors(pvd);
    ExFreePool(pvd);

    if (!RcdIsoPvdExtent(sectors, imageBytes, &sectors)) {
        (VOID)gRcdFileClose(fileHandle);
        gRcdDiag.MountStatus = (ULONG)STATUS_INVALID_PARAMETER;
        return STATUS_INVALID_PARAMETER;
    }

    unit = &gRcdUnits[Target];
    oldHandle = unit->IsoRingHandle;

    /* Replacing a CUE/BIN mount with ISO: release its file set only after
       the new ISO has passed PVD validation. */
    RcdCloseCueFiles95(unit);
    /* Retire old format and DPM state while the media update is fenced. */
    RcdFreeDiscMap(Target);

    unit->IsoRingHandle = fileHandle;
    unit->MountedImageType = RCD_IMAGE_TYPE_ISO;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->SectorCount = sectors;

    for (i = 0; i < RCD_MAX_PATH - 1 && Request->Path[i] != 0; i++) {
        unit->MountedPath[i] = Request->Path[i];
    }
    unit->MountedPath[i] = 0;

    RcdAudioResetTarget(Target);
    unit->MediaPresent = 1;
    RcdWindowInvalidateTarget95(Target);
    unit->UnitAttention = 0; /* D14: insertion UA is armed by RcdAnnounceMountedMedia. */
    unit->LastStatus = STATUS_SUCCESS;
    gRcdDiag.MountStage = 9;
    gRcdDiag.MountStatus = (ULONG)STATUS_SUCCESS;
    RcdRememberUnitSense(Target, 0, 0, 0);

    if (oldHandle != 0) {
        (VOID)gRcdFileClose(oldHandle);
    }

    return STATUS_SUCCESS;
}



static NTSTATUS
RcdWorkerUnmount(PRCD_WORK_ITEM Item)
{
    PRCD_UNIT_STATE unit;
    ULONG oldHandle;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT) {
        return STATUS_INVALID_PARAMETER;
    }

    unit = &gRcdUnits[Item->Target];

    oldHandle = unit->IsoRingHandle;
    unit->IsoRingHandle = 0;

    if (oldHandle != 0 && gRcdFileClose != NULL) {
        (VOID)gRcdFileClose(oldHandle);
    }

    RcdCloseCueFiles95(unit);

    unit->MediaPresent = 0;
    unit->SectorCount = 0;
    unit->MountedImageType = 0;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->MountedPath[0] = 0;
    RcdFreeDiscMap(Item->Target);
    RcdWindowInvalidateTarget95(Item->Target);
    unit->UnitAttention = 0;
    unit->LastStatus = STATUS_SUCCESS;
    RcdRememberUnitSense(Item->Target, 0x02, 0x3A, 0x00);

    return STATUS_SUCCESS;
}

/* MDX reads only from the existing VMM file worker. The PDR/IOS path
 * still owns SCSI completion and never makes an IFSMgr call. */
static int
RcdMdxRingRead95(void *Context, RCD_MDX_U32 Position,
                 RCD_MDX_U8 *Buffer, RCD_MDX_U32 Bytes)
{
    PRCD_MDX_READ_CONTEXT95 io = (PRCD_MDX_READ_CONTEXT95)Context;
    ULONG actual;
    if (io == NULL || Buffer == NULL || io->Handle == 0 ||
        gRcdFileRead == NULL || Bytes > RCD_READ_CHUNK ||
        Position > io->FileBytes || Bytes > io->FileBytes - Position)
        return 0;
    actual = 0;
    return gRcdFileRead(io->Handle,Buffer,Bytes,Position,&actual) != 0 &&
           actual == Bytes;
}


static NTSTATUS
RcdWorkerRead(PRCD_WORK_ITEM Item)
{
    PUCHAR dest;
    ULONG totalBytes;
    ULONG remaining;
    ULONG chunk;
    ULONG bytesRead;
    ULONG offset;
    ULONG i;
    NTSTATUS status;
    PRCD_UNIT_STATE unit;
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_READ_CONTEXT95 mdxIo;
    int mdxCode;

    if (Item == NULL || Item->Srb == NULL ||
        Item->Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active) {
        return STATUS_INVALID_PARAMETER;
    }

    unit = &gRcdUnits[Item->Target];

    if (!unit->MediaPresent) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x02, 0x3A, 0x00);
        return STATUS_DEVICE_NOT_READY;
    }

    if (Item->Blocks == 0) {
        RcdScsiSuccess(Item->Srb, 0);
        return STATUS_SUCCESS;
    }

    if (!RcdScsiRangeFits(Item->Lba, Item->Blocks, unit->SectorCount) ||
        Item->Blocks > (0xFFFFFFFFUL / RCD_SECTOR_SIZE)) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x21, 0x00);
        return STATUS_INVALID_PARAMETER;
    }

    totalBytes = Item->Blocks * RCD_SECTOR_SIZE;
    dest = (PUCHAR)RcdSrbDataBuffer(Item->Srb);
    if (dest == NULL || RcdSrbDataLength(Item->Srb) < totalBytes) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x24, 0x00);
        return STATUS_INVALID_PARAMETER;
    }

    if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        for (i = 0; i < Item->Blocks; i++) {
            status = RcdCueReadSector95(unit,
                                       Item->Lba + i,
                                       dest + i * RCD_SECTOR_SIZE);
            if (!NT_SUCCESS(status)) {
                if (status == STATUS_NOT_SUPPORTED) {
                    RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x64, 0x00);
                } else if (status == STATUS_INVALID_PARAMETER) {
                    RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x21, 0x00);
                } else if (status == STATUS_UNSUCCESSFUL) {
                    RcdScsiCheckUnitAtLba(Item->Srb, Item->Target,
                                          0x03, 0x11, 0x00, Item->Lba + i);
                } else {
                    RcdScsiCheckUnit(Item->Srb, Item->Target, 0x03, 0x11, 0x00);
                }
                unit->LastStatus = status;
                return status;
            }
        }
    } else if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) {
        RCD_MDX_MULTI_RUNTIME *multi=(RCD_MDX_MULTI_RUNTIME *)unit->DiscMap;
        if (!multi || !unit->IsoRingHandle) return STATUS_DEVICE_NOT_READY;
        mdxIo.Handle=unit->IsoRingHandle;
        mdxIo.FileBytes=multi->Disc->ImageBytes;
        for (i=0;i<Item->Blocks;++i) {
            mdxCode=RcdMultiReadData(multi,Item->Lba+i,
                                     dest+i*RCD_SECTOR_SIZE,&mdxIo);
            if (mdxCode==RCD_MDX_MAPPED_ERROR) {
                RcdScsiCheckUnitAtLba(Item->Srb,Item->Target,
                                      0x03,0x11,0,Item->Lba+i);
                unit->LastStatus=STATUS_UNSUCCESSFUL;
                return STATUS_UNSUCCESSFUL;
            }
            if (mdxCode!=RCD_MDX_OK) {
                RcdScsiCheckUnit(Item->Srb,Item->Target,0x03,0x11,0);
                return STATUS_END_OF_FILE;
            }
        }
    } else if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX) {
        if (unit->IsoRingHandle == 0 || unit->DiscMap == NULL ||
            unit->DiscMapBytes != 0)
            return STATUS_DEVICE_NOT_READY;
        mdx = (PRCD_MDX_RUNTIME)unit->DiscMap;
        mdxIo.Handle = unit->IsoRingHandle;
        mdxIo.FileBytes = mdx->Image.ImageBytes;
        for (i = 0; i < Item->Blocks; ++i) {
            mdxCode = RcdMdxReadSector(&mdx->Image,Item->Lba+i,
                         dest+i*RCD_SECTOR_SIZE,&mdxIo,
                         RcdMdxRingRead95,RcdMdxInflateRaw);
            if (mdxCode != RCD_MDX_OK) {
                RcdScsiCheckUnit(Item->Srb,Item->Target,0x03,0x11,0);
                unit->LastStatus = STATUS_END_OF_FILE;
                return STATUS_END_OF_FILE;
            }
            if (RcdSectorErrorMdxCooked(&mdx->Image,
                                 dest+i*RCD_SECTOR_SIZE)) {
                RcdScsiCheckUnitAtLba(Item->Srb,Item->Target,
                                      0x03,0x11,0,Item->Lba+i);
                unit->LastStatus=STATUS_UNSUCCESSFUL;
                return STATUS_UNSUCCESSFUL;
            }
        }
    } else {
        if (unit->IsoRingHandle == 0 || gRcdFileRead == NULL) {
            RcdScsiCheckUnit(Item->Srb, Item->Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }

        /* Stable 0.65 ISO path: contiguous 2048-byte logical sectors. */
        offset = Item->Lba * RCD_SECTOR_SIZE;
        remaining = totalBytes;

        while (remaining != 0) {
            chunk = remaining;
            if (chunk > RCD_READ_CHUNK) {
                chunk = RCD_READ_CHUNK;
            }

            bytesRead = 0;
            if (gRcdFileRead(unit->IsoRingHandle,
                             dest,
                             chunk,
                             offset,
                             &bytesRead) == 0 ||
                bytesRead != chunk) {
                RcdScsiCheckUnit(Item->Srb, Item->Target, 0x03, 0x11, 0x00);
                unit->LastStatus = STATUS_END_OF_FILE;
                return STATUS_END_OF_FILE;
            }

            dest += chunk;
            offset += chunk;
            remaining -= chunk;
        }
    }

    RcdScsiSuccess(Item->Srb, totalBytes);
    unit->ReadCount++;
    unit->LastLba = Item->Lba;
    unit->LastBlocks = Item->Blocks;
    unit->LastStatus = STATUS_SUCCESS;
    return STATUS_SUCCESS;
}

#include "..\GENERAL\BUS_SUB_SOURCE.H"
#define RCD_SUB_BUS95 1
#include "..\GENERAL\BUS_SUB_READ.H"
#undef RCD_SUB_BUS95

static NTSTATUS
RcdWorkerAsyncImageRead(PRCD_WORK_ITEM Item)
{
    PRCD_UNIT_STATE unit;
    ULONG offset;
    ULONG remaining;
    ULONG chunk;
    ULONG bytesRead;
    ULONG fileReadOk;
    PUCHAR dest;
    PUCHAR cueScratch;
    PUCHAR mdxRawScratch;
    NTSTATUS status;
#if !RCD_RELEASE_BUILD
    KIRQL oldIrql;
#endif
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_READ_CONTEXT95 mdxIo;
    ULONG i;
    UCHAR sub96[96];
    int qResult;
    int mdxCode;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT ||
        Item->AsyncBuffer == NULL || Item->AsyncBytes == 0)
        return STATUS_INVALID_PARAMETER;

    unit = &gRcdUnits[Item->Target];
    if (!unit->Active || !unit->MediaPresent)
        return STATUS_DEVICE_NOT_READY;

    if (Item->AsyncSubQuery) {
        qResult=RCD_SUB_Q_OTHER;
        status=Item->AsyncBytes==16?
            RcdBusReadSub(unit,Item->Lba,sub96):
            STATUS_INVALID_PARAMETER;
        if(NT_SUCCESS(status))
            qResult=RcdSubQApplyEx(Item->AsyncBuffer,sub96,Item->Lba,
                                  Item->Blocks!=0);
        RcdQRecordSub(Item->Target,Item->Lba,status,qResult,Item->AsyncBuffer);
        return status;
    }

    if (Item->ReadBlockBytes == 2352UL) {
        if (!RcdRawBlockAvailable(unit) ||
            Item->Blocks > 0xFFFFFFFFUL / 2352UL ||
            Item->AsyncBytes != Item->Blocks * 2352UL)
            return STATUS_INVALID_PARAMETER;
        for (i = 0; i < Item->Blocks; ++i) {
            status = RcdRawReadSector95(unit, Item->Lba + i,
                                       Item->AsyncBuffer + i * 2352UL);
            if (!NT_SUCCESS(status)) {
                if (status == STATUS_UNSUCCESSFUL) {
                    Item->FailureLba = Item->Lba + i;
                    Item->FailureLbaValid = TRUE;
                }
                return status;
            }
        }
        return STATUS_SUCCESS;
    }

    /* No SRB may be dereferenced on this VMM data-loader stack.  Win95's
     * IFSMgr ring-0 streaming bridge accepts the caller's nonpaged buffer;
     * unlike Win98's R0_NO_CACHE path it has no 4 KB alignment contract. */
    if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        /* D83 CUE throughput counters are diagnostic only.
         * Do not take an IOS/worker spinlock just for them in retail. */
#if !RCD_RELEASE_BUILD
        KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
        gRcdDiag.CueReadRequests++;
        gRcdDiag.CueReadLogicalBlocks += Item->Blocks;
        if (Item->Blocks == 1)
            gRcdDiag.CueReadSingleRequests++;
        else
            gRcdDiag.CueReadMultiRequests++;
        if (Item->Blocks > gRcdDiag.CueReadMaxBlocks)
            gRcdDiag.CueReadMaxBlocks = Item->Blocks;
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
#endif
        if (Item->Blocks == 1 &&
            Item->AsyncBytes == RCD_SECTOR_SIZE &&
            RcdWindowReadSingle95(Item->Target, unit, Item->Lba,
                                  Item->AsyncBuffer))
            return STATUS_SUCCESS;
        cueScratch = NULL;
        Item->FailureLbaValid = FALSE;
        /* A previous single-sector read may already have populated part
         * of this MDS/MDF transfer. Consume only validated cache prefixes.
         * The existing batched sector reader handles every cache miss and
         * preserves its original raw EDC and failing-LBA behavior. */
        i = 0;
        if (unit->DpmEnabled && !Item->DpmTimingRead && Item->Blocks > 1) {
            while (i < Item->Blocks) {
                ULONG hit = RcdWindowCopyCachedRun95(
                    Item->Target, Item->Lba + i, Item->Blocks - i,
                    Item->AsyncBuffer + i * RCD_SECTOR_SIZE);
                if (hit == 0)
                    break;
                i += hit;
            }
        }
        status = (i == Item->Blocks) ? STATUS_SUCCESS :
            RcdCueReadBlocks95(unit, Item->Lba + i, Item->Blocks - i,
                               Item->AsyncBuffer + i * RCD_SECTOR_SIZE,
                               &cueScratch, &Item->FailureLba);
        if (status == STATUS_UNSUCCESSFUL)
            Item->FailureLbaValid = TRUE;
        if (cueScratch != NULL)
            ExFreePool(cueScratch);
        return status;
    }

    if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) {
        RCD_MDX_MULTI_RUNTIME *multi=(RCD_MDX_MULTI_RUNTIME *)unit->DiscMap;
        if (!multi || !unit->IsoRingHandle ||
            Item->Blocks>0xFFFFFFFFUL/RCD_SECTOR_SIZE ||
            Item->AsyncBytes!=Item->Blocks*RCD_SECTOR_SIZE)
            return STATUS_DEVICE_NOT_READY;
        mdxIo.Handle=unit->IsoRingHandle;
        mdxIo.FileBytes=multi->Disc->ImageBytes;
        Item->FailureLbaValid=FALSE;
        for (i=0;i<Item->Blocks;) {
            if (unit->DpmEnabled && !Item->DpmTimingRead) {
                ULONG copied=RcdWindowCopyCachedRun95(
                    Item->Target, Item->Lba+i, Item->Blocks-i,
                    Item->AsyncBuffer+i*RCD_SECTOR_SIZE);
                if (copied) {
                    i+=copied;
                    continue;
                }
                if (RcdWindowReadMdxDpm95(Item->Target,unit,Item->Lba+i,
                           Item->AsyncBuffer+i*RCD_SECTOR_SIZE,&mdxIo)) {
                    ++i;
                    continue;
                }
            }
            mdxCode=RcdMultiReadData(multi,Item->Lba+i,
                  Item->AsyncBuffer+i*RCD_SECTOR_SIZE,&mdxIo);
            if (mdxCode==RCD_MDX_MAPPED_ERROR) {
                Item->FailureLba=Item->Lba+i;
                Item->FailureLbaValid=TRUE;
                return STATUS_UNSUCCESSFUL;
            }
            if (mdxCode!=RCD_MDX_OK)
                return STATUS_END_OF_FILE;
            ++i;
        }
        return STATUS_SUCCESS;
    }
    if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX) {
        if (unit->IsoRingHandle == 0 || unit->DiscMap == NULL ||
            unit->DiscMapBytes != 0 ||
            Item->Blocks > 0xFFFFFFFFUL / RCD_SECTOR_SIZE ||
            Item->AsyncBytes != Item->Blocks * RCD_SECTOR_SIZE)
            return STATUS_DEVICE_NOT_READY;
        mdx = (PRCD_MDX_RUNTIME)unit->DiscMap;
        mdxIo.Handle = unit->IsoRingHandle;
        mdxIo.FileBytes = mdx->Image.ImageBytes;
        Item->FailureLbaValid=FALSE;
        mdxRawScratch = NULL;
        for (i = 0; i < Item->Blocks; ) {
            if (unit->DpmEnabled && !Item->DpmTimingRead) {
                ULONG copied=RcdWindowCopyCachedRun95(
                    Item->Target, Item->Lba+i, Item->Blocks-i,
                    Item->AsyncBuffer+i*RCD_SECTOR_SIZE);
                if (copied) {
                    i+=copied;
                    continue;
                }
                if (RcdWindowReadMdxDpm95(Item->Target,unit,Item->Lba+i,
                           Item->AsyncBuffer+i*RCD_SECTOR_SIZE,&mdxIo)) {
                    ++i;
                    continue;
                }
            }
            /* Batch only ordinary uncompressed 2048-byte MDX reads.
             * DPM/StarForce timing and 2144/2336 layouts retain the
             * verified per-sector behavior. Retry a failed batch from
             * its first LBA to preserve the first failing sector. */
            if (!unit->DpmEnabled && !Item->DpmTimingRead &&
                Item->Blocks - i >= 2 &&
                mdx->Image.TableOffset == 0 &&
                mdx->Image.RawSectorBytes == RCD_SECTOR_SIZE &&
                mdx->Image.PayloadOffset == 0) {
                ULONG batch = Item->Blocks - i;
                ULONG j;
                if (batch > RCD_MDX_FLAT_BATCH_SECTORS)
                    batch = RCD_MDX_FLAT_BATCH_SECTORS;
                mdxCode = RcdMdxReadFlatBlocks(&mdx->Image, Item->Lba + i,
                            batch, Item->AsyncBuffer + i * RCD_SECTOR_SIZE,
                            &mdxIo, RcdMdxRingRead95);
                if (mdxCode == RCD_MDX_OK) {
                    for (j = 0; j < batch; ++j) {
                        if (RcdSectorErrorMdxCooked(&mdx->Image,
                              Item->AsyncBuffer+(i+j)*RCD_SECTOR_SIZE)) {
                            Item->FailureLba = Item->Lba+i+j;
                            Item->FailureLbaValid = TRUE;
                            return STATUS_UNSUCCESSFUL;
                        }
                    }
                    i += batch;
                    continue;
                }
            }
            /* MODE1/2144 stores 96 bytes after each 2048-byte payload.
             * Read only requested frames in bounded physical batches;
             * preserve all existing medium-error / failure-LBA checks.
             * No special transport for protected or DPM-timed reads. */
            if (!unit->DpmEnabled && !Item->DpmTimingRead &&
                Item->Blocks - i >= 2 &&
                mdx->Image.TableOffset == 0 &&
                mdx->Image.RawSectorBytes == 2144UL &&
                mdx->Image.SectorBytes == RCD_SECTOR_SIZE &&
                mdx->Image.PayloadOffset == 0) {
                ULONG batch = Item->Blocks - i;
                ULONG j;
                if (batch > RCD_MDX_STRIDE2144_BATCH_SECTORS)
                    batch = RCD_MDX_STRIDE2144_BATCH_SECTORS;
                if (mdxRawScratch == NULL)
                    mdxRawScratch = (PUCHAR)ExAllocatePool(NonPagedPool,
                                      RCD_MDX_STRIDE2144_SCRATCH_BYTES);
                if (mdxRawScratch != NULL) {
                    mdxCode = RcdMdxReadStride2144Blocks(&mdx->Image,
                        Item->Lba+i,batch,
                        Item->AsyncBuffer+i*RCD_SECTOR_SIZE,
                        mdxRawScratch,RCD_MDX_STRIDE2144_SCRATCH_BYTES,
                        &mdxIo,RcdMdxRingRead95);
                    if (mdxCode == RCD_MDX_OK) {
                        for (j = 0; j < batch; ++j) {
                            if (RcdSectorErrorMdxCooked(&mdx->Image,
                                Item->AsyncBuffer+(i+j)*RCD_SECTOR_SIZE)) {
                                Item->FailureLba=Item->Lba+i+j;
                                Item->FailureLbaValid=TRUE;
                                ExFreePool(mdxRawScratch);
                                return STATUS_UNSUCCESSFUL;
                            }
                        }
                        i += batch;
                        continue;
                    }
                    /* Batch failed: use original one-sector reads below. */
                }
            }
            mdxCode = RcdMdxReadSector(&mdx->Image,Item->Lba+i,
                      Item->AsyncBuffer+i*RCD_SECTOR_SIZE,&mdxIo,
                      RcdMdxRingRead95,RcdMdxInflateRaw);
            if (mdxCode != RCD_MDX_OK) {
                if (mdxRawScratch != NULL) ExFreePool(mdxRawScratch);
                return STATUS_END_OF_FILE;
            }
            if (RcdSectorErrorMdxCooked(&mdx->Image,
                                 Item->AsyncBuffer+i*RCD_SECTOR_SIZE)) {
                Item->FailureLba=Item->Lba+i;
                Item->FailureLbaValid=TRUE;
                if (mdxRawScratch != NULL) ExFreePool(mdxRawScratch);
                return STATUS_UNSUCCESSFUL;
            }
            ++i;
        }
        if (mdxRawScratch != NULL) ExFreePool(mdxRawScratch);
        return STATUS_SUCCESS;
    }

    if (unit->MountedImageType != RCD_IMAGE_TYPE_ISO ||
        unit->IsoRingHandle == 0 || gRcdFileRead == NULL ||
        Item->Lba > 0xFFFFFFFFUL / RCD_SECTOR_SIZE)
        return STATUS_DEVICE_NOT_READY;

    if (Item->Blocks == 1 &&
        Item->AsyncBytes == RCD_SECTOR_SIZE &&
        RcdWindowReadSingle95(Item->Target, unit, Item->Lba,
                              Item->AsyncBuffer))
        return STATUS_SUCCESS;

    offset = Item->Lba * RCD_SECTOR_SIZE;
    remaining = Item->AsyncBytes;
    dest = Item->AsyncBuffer;
    while (remaining != 0) {
        chunk = (remaining > RCD_READ_CHUNK) ? RCD_READ_CHUNK : remaining;
        bytesRead = 0;
#if !RCD_RELEASE_BUILD
        gRcdDiag.FileReadRequested = chunk;
#endif
        fileReadOk = RcdCpuFileRead95(unit->IsoRingHandle, dest, chunk, offset,
                                  &bytesRead);
#if !RCD_RELEASE_BUILD
        gRcdDiag.FileReadReturn = fileReadOk;
        gRcdDiag.FileReadActual = bytesRead;
#endif
        if (fileReadOk == 0 || bytesRead != chunk)
            return STATUS_END_OF_FILE;
        remaining -= chunk;
        dest += chunk;
        offset += chunk;
    }
    return STATUS_SUCCESS;
}

/* MOUNT/UNMOUNT cannot replace or free backing file handles while a data
 * loader or its IOS callback owns the old media.  The flag also prevents a
 * new READ from entering between the quiet check and the media mutation. */
static BOOLEAN
RcdBeginMediaUpdate(ULONG Target)
{
    /* A direct MOUNT over a disc must be allowed while an installer is
     * reading. Stop admitting old-sector requests, let already accepted
     * IOS requests retire, then replace the backing. Never hold the
     * only Win95 VMM worker blocked waiting for itself. */
    if (!RcdBeginMediaQuiesce95(Target))
        return FALSE;
    if (!RcdWaitMediaDrain95(Target)) {
        RcdEndMediaUpdate(Target);
        return FALSE;
    }
    return TRUE;
}

/* Explicit UNMOUNT may begin while a read is in flight. The gate excludes
 * new SCSI traffic, then waits for already admitted requests to finish.
 * Open application files are not a reason to refuse disc replacement. */
static BOOLEAN
RcdBeginMediaQuiesce95(ULONG Target)
{
    KIRQL irq;
    BOOLEAN ok;
    if (Target >= RCD_DT_UNIT_COUNT) return FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    ok = !gRcdAdapterRefreshing && !gRcdMediaUpdating[Target];
    if (ok) gRcdMediaUpdating[Target] = TRUE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return ok;
}

static BOOLEAN
RcdBeginScsiEject95(ULONG Target)
{
    KIRQL irq;
    BOOLEAN ok;
    if (Target >= RCD_DT_UNIT_COUNT) return FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    ok = !gRcdAdapterRefreshing && !gRcdMediaUpdating[Target] &&
         gRcdPreventRemoval[Target] == 0;
    if (ok) gRcdMediaUpdating[Target] = TRUE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return ok;
}

static BOOLEAN
RcdScsiSetPreventRemoval95(ULONG Target, BOOLEAN Prevent)
{
    KIRQL irq;
    BOOLEAN ok;
    if (Target >= RCD_DT_UNIT_COUNT) return FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    ok = !gRcdAdapterRefreshing && !gRcdMediaUpdating[Target];
    if (ok) gRcdPreventRemoval[Target] = Prevent ? 1 : 0;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return ok;
}

static BOOLEAN
RcdMediaDrained95Locked(ULONG Target)
{
    return gRcdScsiActive95[Target] == 0 &&
           gRcdAsyncPending[Target] == NULL &&
           gRcdIosCompletionInFlight == 0;
}

static BOOLEAN
RcdWaitMediaDrain95(ULONG Target)
{
    LARGE_INTEGER delay;
    KIRQL irq;
    ULONG i;
    BOOLEAN idle;
    delay.QuadPart = -100000; /* 10 ms, relative */
    for (i = 0; i < 250; ++i) {
        KeAcquireSpinLock(&gRcdAsyncLock, &irq);
        idle = RcdMediaDrained95Locked(Target);
        KeReleaseSpinLock(&gRcdAsyncLock, irq);
        if (idle) return TRUE;
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    return FALSE;
}

/* The single Win95 worker cannot sleep waiting for a deferred IOS READ
 * whose load/resume work it must itself execute. Park the eject item and
 * requeue it only when the last accepted IOS request has retired. */
static BOOLEAN
RcdPostponeScsiEject95(PRCD_WORK_ITEM Item)
{
    KIRQL irq;
    BOOLEAN busy;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    busy = !RcdMediaDrained95Locked(Item->Target);
    if (busy) {
        gRcdDeferredScsiEject95[Item->Target] = Item;
        ++gRcdDeferredScsiEjectCount95;
    }
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return busy;
}

static VOID
RcdScheduleDeferredScsiEject95(VOID)
{
    PRCD_WORK_ITEM ready[RCD_DT_UNIT_COUNT];
    KIRQL irq;
    ULONG i;
    if (gRcdDeferredScsiEjectCount95 == 0)
        return;
    RtlZeroMemory(ready, sizeof(ready));
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    for (i = 0; i < RCD_DT_UNIT_COUNT; ++i) {
        if (gRcdDeferredScsiEject95[i] != NULL &&
            RcdMediaDrained95Locked(i)) {
            ready[i] = gRcdDeferredScsiEject95[i];
            gRcdDeferredScsiEject95[i] = NULL;
            --gRcdDeferredScsiEjectCount95;
        }
    }
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    for (i = 0; i < RCD_DT_UNIT_COUNT; ++i)
        if (ready[i] != NULL)
            RcdQueueWork(ready[i]);
}

static VOID
RcdEndMediaUpdate(ULONG Target)
{
    KIRQL oldIrql;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    gRcdMediaUpdating[Target] = FALSE;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
}

/* D79: observe one READ decision without touching the SRB, queue or IOS.
 * Reasons: 1=zero blocks, 2=no media/backing file, 3=range,
 * 4=SRB buffer/size, 5=worker or PDR callbacks, 6/7/8=allocations,
 * 9=adapter/media/pending gate, 10=successfully queued,
 * 11=D88 synchronous cache hit (not an admission failure).
 * Flags: 0=worker, 1=stopping, 2=PDR notify, 3=PDR reset,
 * 4=adapter refresh, 5=media update, 6=pending owner, 7=ISO handle,
 * 8=CUE map, 9=CUE file count, 10=media, 11=ISO type, 12=CUE type.
 * These diagnostic snapshots are intentionally approximate under races;
 * they never participate in control flow. */
#if !RCD_RELEASE_BUILD
static VOID
RcdTraceReadGate(ULONG Reason, NTSTATUS Status, PVOID Srb,
                 ULONG Target, ULONG Lba, ULONG Blocks)
{
    ULONG flags = 0;
    PRCD_UNIT_STATE unit;

    gRcdDiag.ReadGateAttempts++;
    if (Reason != 10 && Reason != 11)
        gRcdDiag.ReadGateNoQueue++;
    gRcdDiag.ReadGateLastReason = Reason;
    if (Reason < 32)
        gRcdDiag.ReadGateReasonMask |= (1UL << Reason);
    gRcdDiag.ReadGateLastLba = Lba;
    gRcdDiag.ReadGateLastBlocks = Blocks;
    gRcdDiag.ReadGateRequestedBytes =
        Blocks <= 0xFFFFFFFFUL / RCD_SECTOR_SIZE
        ? Blocks * RCD_SECTOR_SIZE : 0xFFFFFFFFUL;
    if (gRcdWorkerStarted) flags |= 0x0001;
    if (gRcdWorkerStop) flags |= 0x0002;
    if (gRcdAsyncNotify != NULL) flags |= 0x0004;
    if (gRcdAsyncReset != NULL) flags |= 0x0008;
    if (gRcdAdapterRefreshing) flags |= 0x0010;
    if (Target < RCD_DT_UNIT_COUNT) {
        unit = &gRcdUnits[Target];
        if (gRcdMediaUpdating[Target]) flags |= 0x0020;
        if (gRcdAsyncPending[Target] != NULL) flags |= 0x0040;
        if (unit->IsoRingHandle != 0) flags |= 0x0080;
        if (unit->DiscMap != NULL) flags |= 0x0100;
        if (unit->CueFileCount != 0) flags |= 0x0200;
        if (unit->MediaPresent) flags |= 0x0400;
        if (unit->MountedImageType == RCD_IMAGE_TYPE_ISO) flags |= 0x0800;
        if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) flags |= 0x1000;
    }
    gRcdDiag.ReadGateFlags = flags;
    gRcdDiag.ReadGateLastStatus = (ULONG)Status;
}
#else
/* Keep all existing call sites, but generate no D79 bookkeeping in retail. */
#define RcdTraceReadGate(Reason,Status,Srb,Target,Lba,Blocks) ((void)0)
#endif

/* Only the free/claimed/retired state is shared between IOS and the worker.
 * Keep all state transitions under the existing Win95 async spin lock. */
static PRCD_FAST_READ_SLOT
RcdClaimFastReadSlot(ULONG Target)
{
    PRCD_FAST_READ_SLOT slot;
    KIRQL oldIrql;
    ULONG i;

    if (Target >= RCD_DT_UNIT_COUNT)
        return NULL;

    slot = NULL;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    for (i = 0; i < RCD_FAST_READ_SLOTS_PER_UNIT; i++) {
        if (gRcdFastReadSlots[Target][i].State == RcdFastSlotFree) {
            slot = &gRcdFastReadSlots[Target][i];
            slot->State = RcdFastSlotClaimed;
            break;
        }
    }
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    return slot;
}

/* The gate may reject the SRB after a slot has been claimed. At that point
 * neither IOS nor the VMM worker has received its address. */
static VOID
RcdAbortFastReadSlot(PRCD_FAST_READ_SLOT Slot)
{
    KIRQL oldIrql;
    if (Slot == NULL)
        return;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (Slot->State == RcdFastSlotClaimed)
        Slot->State = RcdFastSlotFree;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
}

/* Called after the copied payload is no longer owned by Bus+20.  The PDR
 * may still be executing its IOS completion callback, so keep the slot
 * quarantined until the last in-flight callback reaches Bus+30 ACK. */
static VOID
RcdRetireFastReadSlot(PRCD_FAST_READ_SLOT Slot)
{
    KIRQL oldIrql;
    if (Slot == NULL)
        return;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (Slot->State == RcdFastSlotClaimed) {
        Slot->State = RcdFastSlotAwaitAck;
#if !RCD_RELEASE_BUILD
        gRcdDiag.FastPoolRetired++;
#endif
    }
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
}

static NTSTATUS
RcdQueueAsyncImageRead(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks,
                       ULONG BlockBytes)
{
    PRCD_WORK_ITEM owner;
    PRCD_WORK_ITEM load;
    PRCD_FAST_READ_SLOT slot;
    PRCD_UNIT_STATE unit;
    KIRQL oldIrql;
    ULONG bytes;
    BOOLEAN dpmTimingRead;

    /* RcdScsiCheckUnit zeroes SRB.DataTransferLength on rejection.
     * Capture the input size BEFORE any error completion changes it. */
#if !RCD_RELEASE_BUILD
    gRcdDiag.ReadGateSrbBytes = Srb ? RcdSrbDataLength(Srb) : 0;
#endif
    if (Target >= RCD_DT_UNIT_COUNT) {
        RcdTraceReadGate(2, STATUS_INVALID_PARAMETER, Srb, Target, Lba, Blocks);
        return STATUS_INVALID_PARAMETER;
    }
    unit = &gRcdUnits[Target];
    if (Blocks == 0) {
        RcdScsiSuccess(Srb, 0);
        RcdTraceReadGate(1, STATUS_SUCCESS, Srb, Target, Lba, Blocks);
        return STATUS_SUCCESS;
    }
    if (!unit->MediaPresent ||
        (unit->MountedImageType == RCD_IMAGE_TYPE_ISO &&
         unit->IsoRingHandle == 0) ||
        ((unit->MountedImageType == RCD_IMAGE_TYPE_MDX ||
          unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) &&
         (unit->IsoRingHandle == 0 || unit->DiscMap == NULL)) ||
        (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
         (unit->DiscMap == NULL || unit->CueFileCount == 0))) {
        RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
        RcdTraceReadGate(2, STATUS_DEVICE_NOT_READY, Srb, Target, Lba, Blocks);
        return STATUS_DEVICE_NOT_READY;
    }
    if (!RcdScsiRangeFits(Lba, Blocks, unit->SectorCount) ||
        (BlockBytes != RCD_SECTOR_SIZE && BlockBytes != 2352UL) ||
        Blocks > 0xFFFFFFFFUL / BlockBytes) {
        RcdScsiCheckUnit(Srb, Target, 0x05, 0x21, 0);
        RcdTraceReadGate(3, STATUS_INVALID_PARAMETER, Srb, Target, Lba, Blocks);
        return STATUS_INVALID_PARAMETER;
    }
    bytes = Blocks * BlockBytes;
    if (RcdSrbDataBuffer(Srb) == NULL || RcdSrbDataLength(Srb) < bytes) {
        RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
        RcdTraceReadGate(4, STATUS_INVALID_PARAMETER, Srb, Target, Lba, Blocks);
        return STATUS_INVALID_PARAMETER;
    }
    if (!gRcdWorkerStarted || gRcdWorkerStop ||
        gRcdAsyncNotify == NULL || gRcdAsyncReset == NULL) {
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        RcdTraceReadGate(5, STATUS_INVALID_DEVICE_STATE, Srb, Target, Lba, Blocks);
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* Select phase timing BEFORE the synchronous cache gate. A streaming
     * copy uses the proven normal cache; non-linear StarForce probes cannot
     * bypass phase alignment via a cached sector. */
    dpmTimingRead = RcdDpmReadNeedsTiming(unit, Lba, Blocks);

    /* D88: IOS can complete an already cached READ without waking VMM.
     * This path never invokes IFSMgr, allocates a job or changes PDR/IOS.
     * A single existing spinlock protects the 2-KiB copy and media gate. */
    if (BlockBytes == RCD_SECTOR_SIZE &&
        !dpmTimingRead &&
        RcdWindowTrySyncRead95(Srb, Target, Lba, Blocks)) {
        /* D92: the IOS cache-hit path already passed all admission checks.
         * Preserve D79 attempts/reason/LBA/size/status accounting without
         * re-reading 13 separate flags and media fields for every SRB.
         * ReadGateFlags deliberately remains the last FULL gate snapshot;
         * it is NOT a current snapshot when LastReason is 11. */
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.ReadGateAttempts++;
        gRcdDiag.ReadGateLastReason = 11;
        gRcdDiag.ReadGateReasonMask |= (1UL << 11);
        gRcdDiag.ReadGateLastLba = Lba;
        gRcdDiag.ReadGateLastBlocks = Blocks;
        gRcdDiag.ReadGateRequestedBytes = RCD_SECTOR_SIZE;
        gRcdDiag.ReadGateLastStatus = (ULONG)STATUS_SUCCESS;
#endif
        return STATUS_SUCCESS; /* RcdScsiDispatch returns AL=0 */
    }

    /* Fixed D86 slots are only 2048 bytes: raw 2352 always uses
     * the existing dynamically-sized async owner allocation. */
    slot = (Blocks == 1 && BlockBytes == RCD_SECTOR_SIZE) ?
           RcdClaimFastReadSlot(Target) : NULL;
    if (slot != NULL) {
        owner = &slot->Owner;
        load = &slot->Load;
        RtlZeroMemory(owner, sizeof(*owner));
        RtlZeroMemory(load, sizeof(*load));
        owner->AsyncBuffer = slot->Data;
        owner->FastReadSlot = slot;
        load->FastReadSlot = slot;
    } else {
        /* Exact D83 allocation path for multi-block SRBs or full pool. */
        owner = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*owner));
        if (owner == NULL) {
            RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
            RcdTraceReadGate(6, STATUS_INSUFFICIENT_RESOURCES, Srb, Target, Lba, Blocks);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(owner, sizeof(*owner));
        owner->AsyncBuffer = (PUCHAR)ExAllocatePool(NonPagedPool, bytes);
        if (owner->AsyncBuffer == NULL) {
            ExFreePool(owner);
            RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
            RcdTraceReadGate(7, STATUS_INSUFFICIENT_RESOURCES, Srb, Target, Lba, Blocks);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        load = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*load));
        if (load == NULL) {
            ExFreePool(owner->AsyncBuffer);
            ExFreePool(owner);
            RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
            RcdTraceReadGate(8, STATUS_INSUFFICIENT_RESOURCES, Srb, Target, Lba, Blocks);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(load, sizeof(*load));
    }
    owner->Type = RcdWorkAsyncScsiResume;
    owner->Target = Target;
    owner->Srb = Srb; /* identity only until PDR calls Bus+20 */
    owner->Lba = Lba;
    owner->Blocks = Blocks;
    owner->ReadBlockBytes = BlockBytes;
    owner->AsyncBytes = bytes;

    load->Type = RcdWorkAsyncImageRead;
    load->Target = Target;
    load->Lba = Lba;
    load->Blocks = Blocks;
    load->ReadBlockBytes = BlockBytes;
    load->AsyncBytes = bytes;
    load->AsyncBuffer = owner->AsyncBuffer; /* borrowed */
    load->AsyncOwner = owner;

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdAdapterRefreshing || gRcdMediaUpdating[Target] ||
        gRcdAsyncPending[Target] != NULL || gRcdWorkerStop) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        if (slot != NULL) {
            RcdAbortFastReadSlot(slot);
        } else {
            ExFreePool(load);
            ExFreePool(owner->AsyncBuffer);
            ExFreePool(owner);
        }
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        RcdTraceReadGate(9, STATUS_DEVICE_BUSY, Srb, Target, Lba, Blocks);
        return STATUS_DEVICE_BUSY;
    }
    gRcdAsyncPending[Target] = owner;
#if !RCD_RELEASE_BUILD
    if (slot != NULL)
        gRcdDiag.FastPoolQueued++;
    else
        gRcdDiag.FastPoolDynamic++;
#endif
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

#if !RCD_RELEASE_BUILD
    gRcdDiag.ReadQueuedCount++;
#endif
    RcdTraceReadGate(10, STATUS_PENDING, Srb, Target, Lba, Blocks);
    load->DpmTimingRead = dpmTimingRead;
    if (dpmTimingRead)
        load->DpmBeginMs = RcdDpmGetTimeMs();
    RcdQueueWork(load);
    return STATUS_PENDING; /* PDR keeps the current IOS IOP pending */
}

#define RCD_ASYNC_SUB_BUS95 1
#include "..\GENERAL\BUS_ASYNC_SUB_POSITION.H"
#undef RCD_ASYNC_SUB_BUS95

/* Invoked from PDR+20 with (Context,Target).  PDR holds SRB+48 until the
 * data task has completed and invokes PDR+28 to release that ownership. */
#define RCD_ASYNC_DONE_BUS95 1
#include "..\GENERAL\BUS_ASYNC_COMPLETE.H"
#undef RCD_ASYNC_DONE_BUS95

/* Called by PDR+30 only AFTER IOS has returned from the completion
 * callback.  The old SRB or IOP must no longer be accessed. */
static VOID NTAPI
RcdAsyncAck(PVOID Context)
{
    KIRQL oldIrql;
    ULONG i;
    ULONG j;
    if (Context != &gRcdBusContext)
        return;
#if !RCD_RELEASE_BUILD
    gRcdDiag.AsyncAckCount++;
#endif
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdIosCompletionInFlight != 0) {
        gRcdIosCompletionInFlight--;
        if (gRcdIosCompletionInFlight == 0) {
            for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
                for (j = 0; j < RCD_FAST_READ_SLOTS_PER_UNIT; j++) {
                    if (gRcdFastReadSlots[i][j].State == RcdFastSlotAwaitAck) {
                        gRcdFastReadSlots[i][j].State = RcdFastSlotFree;
#if !RCD_RELEASE_BUILD
                        gRcdDiag.FastPoolRecycled++;
#endif
                    }
                }
            }
        }
    }
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    RcdScheduleDeferredScsiEject95();
}

static NTSTATUS
RcdSubmitReadSync(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks,
                  ULONG BlockBytes)
{
    /* D77: no Win95 IFSMgr calls from the active IOS SCSI dispatcher. */
    return RcdQueueAsyncImageRead(Srb, Target, Lba, Blocks, BlockBytes);
}


static ULONG __stdcall
RcdWorkerThread(PVOID ThreadSlot)
{
    PRCD_WORK_ITEM item;
    PLIST_ENTRY entry;
    KIRQL oldIrql;
    ULONG i;
    ULONG threadHandle;

#if !RCD_RELEASE_BUILD
    gRcdDiag.WorkerEnteredCount++;
#endif
    for (;;) {
        RcdVmmWaitSemaphore(gRcdVmmSemaphore);

        for (;;) {
            item = NULL;

            KeAcquireSpinLock(&gRcdWorkLock, &oldIrql);
            if (!IsListEmpty(&gRcdWorkQueue)) {
                entry = RemoveHeadList(&gRcdWorkQueue);
                item = CONTAINING_RECORD(entry, RCD_WORK_ITEM, Link);
            }
            KeReleaseSpinLock(&gRcdWorkLock, oldIrql);

            if (item == NULL)
                break;

            if (item->Type == RcdWorkStop)
                goto WorkerExit;

            if (item->Type == RcdWorkUnmount) {
                item->Status = RcdWorkerUnmount(item);
            } else if (item->Type == RcdWorkScsiEject) {
                /* Ownership was reserved in the SCSI callback. If IOS
                 * still has the old disc, defer without blocking our
                 * sole VMM worker. The last IOS ACK wakes this item. */
                if (RcdPostponeScsiEject95(item))
                    continue;
                /* As on explicit Win95 -u, an IOS callback returning
                 * zero is not a reason to retain the mounted image.
                 * The transaction has already drained old reads; complete
                 * the actual media removal even if IOS declines notice. */
                (VOID)RcdNotifyMediaChange(item->Target, 0);
                RcdAudioResetTarget(item->Target);
                item->Status = RcdWorkerUnmount(item);
                if (NT_SUCCESS(item->Status))
                    gRcdPreventRemoval[item->Target] = 0;
                RcdEndMediaUpdate(item->Target);
            } else if (item->Type == RcdWorkRead) {
                item->Status = RcdWorkerRead(item);
            } else if (item->Type == RcdWorkAsyncImageRead) {
                PRCD_WORK_ITEM owner = item->AsyncOwner;
                NTSTATUS readStatus;
                BOOLEAN cpuProfiling;
                ULONGLONG cpuStart = 0;
#if RCD_071_PERF_DIAGNOSTICS
                ULONG readStartMs;
                ULONG elapsedMs;
                ULONG waitMs;
#endif

                /* Only one VMM worker writes these D90 accumulators.
                 * Read-start minus queue stamp is real enqueue latency,
                 * not time spent in IFSMgr. Neither sample changes IOS. */
#if RCD_071_PERF_DIAGNOSTICS
                readStartMs = RcdDpmGetTimeMs();
                waitMs = readStartMs - item->QueuedAtMs;
                gRcdDiag.PerfQueueSamples++;
                gRcdDiag.PerfQueueWaitMs += waitMs;
                if (waitMs > gRcdDiag.PerfQueueWaitMaxMs)
                    gRcdDiag.PerfQueueWaitMaxMs = waitMs;
#endif
#if !RCD_RELEASE_BUILD
                gRcdDiag.WorkerReadCount++;
#endif
#if !RCD_RELEASE_BUILD
                cpuProfiling =
                    item->Target < RCD_DT_UNIT_COUNT &&
                    item->ReadBlockBytes == RCD_SECTOR_SIZE &&
                    !item->AsyncSubQuery &&
                    gRcdCpuProfiles95[item->Target].Enabled &&
                    gRcdCpuProfiles95[item->Target].TscSupported;
                if (cpuProfiling) {
                    RtlZeroMemory(&gRcdCpuWorkSample95,
                                  sizeof(gRcdCpuWorkSample95));
                    gRcdCpuWorkActive95 = TRUE;
                    cpuStart = RcdCpuReadTsc();
                }
#endif
                readStatus = RcdWorkerAsyncImageRead(item);
                /* DPM-only continuous spindle model. The media read is
                 * already complete; phase alignment runs on this worker
                 * before the IOS/PDR resume, never in the SCSI callback. */
                if (NT_SUCCESS(readStatus) && !item->AsyncSubQuery &&
                    item->DpmTimingRead &&
                    item->Target < RCD_DT_UNIT_COUNT &&
                    gRcdUnits[item->Target].DpmEnabled) {
                    RcdDpmCompleteRead(
                        &gRcdUnits[item->Target], item->DpmBeginMs,
                        item->Lba, item->Blocks);
                }
#if !RCD_RELEASE_BUILD
                if (cpuProfiling)
                    RcdCpuEndWorker95(item->Target, item->Blocks,
                                       RcdCpuReadTsc() - cpuStart);
#if RCD_071_PERF_DIAGNOSTICS
                elapsedMs = RcdDpmGetTimeMs() - readStartMs;
                gRcdDiag.PerfWorkerSamples++;
                gRcdDiag.PerfWorkerReadMs += elapsedMs;
                if (elapsedMs > gRcdDiag.PerfWorkerReadMaxMs)
                    gRcdDiag.PerfWorkerReadMaxMs = elapsedMs;
#endif
#endif
#if !RCD_RELEASE_BUILD
                if (NT_SUCCESS(readStatus))
                    gRcdDiag.WorkerReadOkCount++;
                else
                    gRcdDiag.WorkerReadFailCount++;
                gRcdDiag.LastWorkerReadStatus = (ULONG)readStatus;
#endif
                /* Copy failure metadata before releasing the loader. */
                owner->FailureLbaValid = item->FailureLbaValid;
                owner->FailureLba = item->FailureLba;
                if (item->FastReadSlot == NULL)
                    ExFreePool(item);
                /* Publish the result under the same lock Bus+20 reads. */
                KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
                owner->Status = readStatus;
                owner->AsyncReady = 1;
                KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
                /* DT347 1F260 -> 1ED90 -> registered completion callback
                 * invokes the PDR +2C notify in the SAME worker invocation.
                 * No gRcdWorkLock or gRcdAsyncLock is held at this point.
                 * PDR->Bus+20 takes ownership and may free owner synchronously:
                 * neither owner nor item is touched after this call. */
#if !RCD_RELEASE_BUILD
                gRcdDiag.ResumeNotifyCount++;
#endif
                gRcdAsyncNotify(&gRcdBusContext, owner->Srb);
                continue;
            } else if (item->Type == RcdWorkAsyncScsiResume) {
                /* PDR->Bus+20 now owns and frees this resume request. */
#if !RCD_RELEASE_BUILD
                gRcdDiag.ResumeNotifyCount++;
#endif
                gRcdAsyncNotify(&gRcdBusContext, item->Srb);
                continue;
            } else {
                item->Status = STATUS_INVALID_PARAMETER;
            }

            if (item->WaitForCompletion) {
                KeSetEvent(&item->DoneEvent, IO_NO_INCREMENT, FALSE);
            } else {
                ExFreePool(item);
            }
        }
    }

WorkerExit:
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdUnits[i].IsoRingHandle != 0 && gRcdFileClose != NULL) {
            (VOID)gRcdFileClose(gRcdUnits[i].IsoRingHandle);
            gRcdUnits[i].IsoRingHandle = 0;
        }
        RcdCloseCueFiles95(&gRcdUnits[i]);
        RcdFreeDiscMap(i);
        gRcdUnits[i].MediaPresent = 0;
        gRcdUnits[i].SectorCount = 0;
        gRcdUnits[i].MountedPath[0] = 0;
    }
    RcdWindowFreeAll95();
    threadHandle = *(volatile ULONG *)ThreadSlot;
    *(volatile ULONG *)ThreadSlot = 0;
    return threadHandle;
}

static NTSTATUS
RcdStartWorker(VOID)
{
    ULONG thread;
    KIRQL irq;
    NTSTATUS status;

    /* Per-target media fences allow simultaneous first mounts. Only one
     * caller may initialize the shared FIFO, semaphore and worker. */
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    if (gRcdWorkerStarting || (gRcdWorkerStarted && gRcdWorkerStop)) {
        KeReleaseSpinLock(&gRcdAsyncLock, irq);
        return STATUS_DEVICE_BUSY;
    }
    if (gRcdWorkerStarted) {
        KeReleaseSpinLock(&gRcdAsyncLock, irq);
        return STATUS_SUCCESS;
    }
    gRcdWorkerStarting = TRUE;
    gRcdWorkerStop = FALSE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);

    status = STATUS_INSUFFICIENT_RESOURCES;
    if (!RcdMdxInitInflate())
        goto Done;
    InitializeListHead(&gRcdWorkQueue);
    /* Win95 NTKERN 0.66A7: a zeroed lock is unlocked; avoid adding an
     * unverified KeInitializeSpinLock import on the Windows 95 path. */
    gRcdWorkLock = 0;
    gRcdVmmThreadHandle = 0;
    gRcdVmmSemaphore = RcdVmmCreateSemaphore();
    if (gRcdVmmSemaphore == 0)
        goto Done;

    thread = RcdVmmCreateThread((PVOID)&gRcdVmmThreadHandle);
    if (thread == 0) {
        RcdVmmDestroySemaphore(gRcdVmmSemaphore);
        gRcdVmmSemaphore = 0;
        goto Done;
    }
    gRcdVmmThreadHandle = thread;
    RcdVmmBoostThread(thread);
    status = STATUS_SUCCESS;

Done:
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    if (NT_SUCCESS(status))
        gRcdWorkerStarted = TRUE;
    gRcdWorkerStarting = FALSE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return status;
}

static VOID
RcdStopWorker(VOID)
{
    RCD_STOP_ITEM stop;
    LARGE_INTEGER delay;

    if (!gRcdWorkerStarted) {
        return;
    }

    RtlZeroMemory(&stop, sizeof(stop));
    stop.Type = RcdWorkStop;
    gRcdWorkerStop = TRUE;
    RcdQueueWork((PRCD_WORK_ITEM)&stop);
    /* Win98's proven VMM-thread shutdown: avoid a KeWait on an event
     * signalled from VMM context; poll until the thunk clears the TCB. */
    delay.QuadPart = -10000;
    while (gRcdVmmThreadHandle != 0)
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    RcdVmmDestroySemaphore(gRcdVmmSemaphore);
    gRcdVmmSemaphore = 0;
    gRcdWorkerStarted = FALSE;
}

/*
 * Capture a small selected set of CD/MMC commands at the existing SRB
 * dispatch boundary, without changing the SRB status or SCSI response.
 * ValidBytes is limited by SRB.Length; never read past the actual SRB.
 */
/* Win95 CDDA diagnostic build: bounded, read-only CDB capture. */
#if !RCD_RELEASE_BUILD
#include "..\GENERAL\BUS_AUDIO_CDB_LOG.H"

/* Snapshot the synchronous SCSI result and up to 96 response bytes.
 * Called after RcdHandleScsi while SRB.DataBuffer is still valid.
 * A sequence guard prevents reusing slots corrupted by a wraparound.
 */
static VOID
RcdAudioLogResult(ULONG Sequence, PVOID Srb, NTSTATUS Result)
{
    PUCHAR p;
    PUCHAR buffer;
    ULONG slot;
    ULONG bytes;
    ULONG i;
    KIRQL oldIrql;
    PRCD_AUDIO_CDB_ENTRY ent;

    if (Sequence == 0 || Srb == NULL)
        return;

    p = (PUCHAR)Srb;
    bytes = RcdSrbDataLength(Srb);
    buffer = (PUCHAR)RcdSrbDataBuffer(Srb);
    if (buffer == NULL || bytes > RCD_AUDIO_REPLY_MAX)
        bytes = buffer == NULL ? 0UL : RCD_AUDIO_REPLY_MAX;

    KeAcquireSpinLock(&gRcdAudioLogLock, &oldIrql);
    slot = (Sequence - 1UL) % RCD_AUDIO_LOG_SLOTS;
    ent = &gRcdAudioLog.Entries[slot];
    if (ent->Sequence == Sequence) {
        ent->NtStatus = (ULONG)Result;
        ent->SrbStatus = (ULONG)p[RCD_SRB_STATUS_OFFSET];
        ent->ScsiStatus = (ULONG)p[RCD_SRB_SCSI_STATUS_OFFSET];
        ent->TransferLength = RcdSrbDataLength(Srb);
        ent->ReplyLength = (ent->ScsiStatus == RCD_SCSI_STATUS_GOOD) ? bytes : 0UL;
        for (i = 0; i < ent->ReplyLength; ++i)
            ent->Reply[i] = buffer[i];
        ent->Completed = 1UL;
    }
    KeReleaseSpinLock(&gRcdAudioLogLock, oldIrql);
}
#endif /* release removes audio CDB capture */
/* D5 audio command mailbox: per-target data only, one live user-mode owner.
 * No allocation, waiting, or file I/O from the IOS/SCSI callback. */
static KSPIN_LOCK gRcdAudioCtlLock;
static PFILE_OBJECT gRcdAudioOwner;
static RCD_AUDIO_MESSAGE gRcdAudioMailbox[RCD_DT_UNIT_COUNT];

#include "..\GENERAL\BUS_AUDIO_STATE.H"


/* D10 diagnostic: sample the actual completed READ SUB-CHANNEL SRB.
 * Keep the high-volume stream out of the D9 AUDIOLOG ring. No additional
 * SCSI dispatch, no changes to the command result and no disk I/O.
 */
/* Win95 CDDA diagnostic build: decimated, read-only SUB-Q snapshots. */
#if !RCD_RELEASE_BUILD
#include "..\GENERAL\BUS_SUB_TRACE_COMPLETED.H"
#endif /* release removes READ SUB-CHANNEL trace */
/* Returns FALSE when no service is registered, never returns success for
 * real PLAY when the consumer is missing. */
#define RCD_SCSI_EJECT_BUS95 1
#include "..\GENERAL\BUS_AUDIO_QUEUE.H"
#undef RCD_SCSI_EJECT_BUS95

/* 0.82gd2: common dispatcher; platform-specific statements are
 * selected at preprocessing, before compilation. */
#define RCD_GENERAL_BUS95 1
#include "..\GENERAL\BUS_SCSI_DISPATCH.H"
#undef RCD_GENERAL_BUS95


/*
 * DT-like synchronous PDR -> WDM SCSI boundary.
 *
 * Confirmed on DT 3.47:
 *   d347prt calls d347bus as Dispatch(Context, Srb).
 *   d347bus returns only after SrbStatus/DataBuffer are final.
 *   PDR then completes the IOP through the normal IOS callback chain.
 *
 * Return value is deliberately zero, matching the observed data-read path.
 */
static ULONG NTAPI
RcdScsiDispatch(PVOID Context, PVOID Srb)
{
    PRCD_BUS_CONTEXT bus;
    PUCHAR p;
    USHORT length;
    UCHAR function;
    UCHAR cdbLength;
    NTSTATUS status;
    ULONG traceSequence;

    bus = (PRCD_BUS_CONTEXT)Context;

    if (bus == NULL ||
        bus->Signature != RCD_BUS_SIGNATURE ||
        Srb == NULL) {
        return 0;
    }

    bus->PingCount++;
    gRcdDiag.PingCount = bus->PingCount;
    bus->LastSrb = (ULONG)Srb;
    bus->LastIrql = (ULONG)KeGetCurrentIrql();

    p = (PUCHAR)Srb;
    length = *(PUSHORT)p;

    /*
     * Exact front-end checks observed in d347bus 3.47 dispatcher 1E460:
     *   SRB.PathId (+05) must be zero; otherwise SrbStatus = 07h.
     *   SRB.TargetId (+06) must be below the number of active virtual units;
     *   an absent target completes as ScsiStatus=FFh, SrbStatus=0Ah.
     *
     * D347PRT scans targets 0..7; the backend decides how many virtual
     * CD-ROM targets currently exist.  At boot no targets are active;
     * ADD/REMOVE changes the active target set and rescans the adapter.
     */
    gRcdDiag.LastTarget = (ULONG)p[0x06];

    if (p[0x05] != 0) {
        p[RCD_SRB_STATUS_OFFSET] = 0x07;
        bus->LastBackendStatus = STATUS_NO_SUCH_DEVICE;
        return 0;
    }

    if ((ULONG)p[0x06] >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[p[0x06]].Active) {
        p[RCD_SRB_SCSI_STATUS_OFFSET] = 0xFF;
        p[RCD_SRB_STATUS_OFFSET] = 0x0A;
        bus->LastBackendStatus = STATUS_NO_SUCH_DEVICE;
        return 0;
    }

    /*
     * D347PRT itself handles non-EXECUTE SRB Function values before calling
     * the backend.  Keep this guard only as a defensive check.
     */
    if (length < 0x0CUL) {
        bus->LastBackendStatus = STATUS_INVALID_DEVICE_REQUEST;
        return 0;
    }

    function = p[RCD_SRB_FUNCTION_OFFSET];
    if (function != RCD_SRB_FUNCTION_EXECUTE_SCSI) {
        p[RCD_SRB_STATUS_OFFSET] = RCD_SRB_STATUS_SUCCESS;
        p[RCD_SRB_SCSI_STATUS_OFFSET] = RCD_SCSI_STATUS_GOOD;
        bus->LastBackendStatus = STATUS_SUCCESS;
        return 0;
    }

    cdbLength = p[RCD_SRB_CDB_LENGTH_OFFSET];
    if (length < RCD_SRB_MIN_CDB0_LENGTH || cdbLength == 0) {
        RcdScsiCheckUnit(Srb, p[0x06], 0x05, 0x24, 0x00);
        bus->LastBackendStatus = STATUS_INVALID_DEVICE_REQUEST;
        return 0;
    }

    bus->SrbValidCount++;
    bus->LastOpcode = p[RCD_SRB_CDB_OFFSET];
    bus->SeenOpcodeMask |= RcdOpcodeBit((UCHAR)bus->LastOpcode);

    /* Observe selected requests at the actual PDR dispatch boundary.
     * Do not change any CDB, status, completion or deferred return value. */
#if !RCD_RELEASE_BUILD
    traceSequence = RcdAudioLogCdb(p[0x06],
                                   p + RCD_SRB_CDB_OFFSET,
                                   (ULONG)cdbLength,
                                   (ULONG)length - RCD_SRB_CDB_OFFSET);
#endif

    /*
     * Unlike 0.44b1, there is no special "not mounted => leave SRB untouched"
     * return.  The live DT contract is synchronous: d347bus returns AL=0
     * after SrbStatus/DataBuffer are final.  RcdHandleScsi already produces
     * the proper NOT READY / MEDIUM NOT PRESENT SRB result when no ISO is
     * mounted, so installation/no-media traffic uses the same contract.
     */
    /* All old-media commands admitted before UNMOUNT are counted until
     * their synchronous dispatcher exits; deferred READ ownership remains
     * in gRcdAsyncPending / gRcdIosCompletionInFlight until IOS ACK.
     * INQUIRY, REQUEST SENSE and STOP PLAY remain serviceable while ejecting. */
    {
        KIRQL irq;
        BOOLEAN admitted;
        UCHAR op = p[RCD_SRB_CDB_OFFSET];
        KeAcquireSpinLock(&gRcdAsyncLock, &irq);
        admitted = !gRcdMediaUpdating[p[0x06]] || RcdMmcDuringMediaUpdate(op);
        if (admitted)
            ++gRcdScsiActive95[p[0x06]];
        KeReleaseSpinLock(&gRcdAsyncLock, irq);
        if (admitted) {
            status = RcdHandleScsi(Srb, p[0x06]);
            KeAcquireSpinLock(&gRcdAsyncLock, &irq);
            --gRcdScsiActive95[p[0x06]];
            KeReleaseSpinLock(&gRcdAsyncLock, irq);
            RcdScheduleDeferredScsiEject95();
        } else {
            RcdScsiCheckUnit(Srb, p[0x06], 0x02, 0x3A, 0x00);
            status = STATUS_DEVICE_NOT_READY;
        }
    }
    /* IOS retains the IOP when the deferred IFSMgr load is in flight. */
    if (status == STATUS_PENDING) {
        bus->LastBackendStatus = STATUS_PENDING;
        return 1;
    }
#if !RCD_RELEASE_BUILD
    RcdAudioLogResult(traceSequence, Srb, status);
    RcdSubTraceCompleted(p[0x06], Srb, status);
#endif
    bus->LastBackendStatus = status;
    gRcdUnits[p[0x06]].LastStatus = status;

    /* Confirmed live DT synchronous return value. */
    return 0;
}


#include "..\GENERAL\BUS_DIAG_SNAPSHOT.H"


/*
 * Five DWORD arguments intentionally mirror the five-argument bridge shape
 * recovered from d347bus.sys/d347prt.pdr.  The semantics here are ours.
 */
static ULONG NTAPI
RcdPdrConnect(
    ULONG DvtLoadHandle,
    PVOID RegistryDescriptor,
    ULONG Cookie,
    PRCD_DT_INTERFACE Interface,
    PVOID *ContextOut
    )
{
    UNREFERENCED_PARAMETER(RegistryDescriptor);

    gRcdDiag.PdrConnectCount++;
    gRcdDiag.RequestedVersion = Cookie;

    if (ContextOut != NULL) {
        *ContextOut = NULL;
    }

    if (Cookie != RCD_DT_COOKIE ||
        Interface == NULL ||
        ContextOut == NULL ||
        Interface->InFlags != 1 ||
        Interface->UnitCount != RCD_DT_UNIT_COUNT) {

#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: DT bridge rejected cookie/interface\n");
#else
((void)0);
#endif
        return 0;
    }

    /* RetroCD extension: +08 is a locked PDR callback used only for
     * IOS media-arrival/removal notification. */
    gRcdMediaNotify = (PRCD_MEDIA_NOTIFY)Interface->PdrCallback08;
    /* +28 is an async reset callback; only diag may consume +34. */
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = (PRCD_PDR_TRACE_SNAPSHOT)Interface->Callback34;
#endif
    gRcdGetDriveLetter = (PRCD_GET_DRIVE_LETTER)Interface->PdrCallback0C;
    gRcdFileOpen = (PRCD_FILE_OPEN)Interface->PdrCallback10;
    gRcdFileRead = (PRCD_FILE_READ)Interface->PdrCallback14;
    gRcdFileClose = (PRCD_FILE_CLOSE)Interface->PdrCallback18;
    gRcdAsyncReset = (PRCD_PDR_ASYNC_COUNT)Interface->Reserved28;
    gRcdAsyncNotify = (PRCD_PDR_ASYNC_COUNT)Interface->Reserved2C;

    /* D76 Win95: reserve +20 for the future asynchronous IOS completion
     * checker, exactly as Win98/DT347.  The existing drive-letter callback
     * moves to +24; PDR95's two call sites are moved with it.  Preserve
     * the PDR-published +28/+2C async functions across bridge connect;
     * current BUS95 READ remains synchronous and never calls them yet. */
    Interface->ScsiDispatch    = (PVOID)RcdScsiDispatch;
    Interface->Callback20      = (PVOID)RcdAsyncCheck;
    Interface->Callback24      = (PVOID)RcdGetDesiredLetter;
    Interface->Reserved30      = (PVOID)RcdAsyncAck;
    Interface->Callback34      = NULL;
    Interface->Callback38      = NULL;
    Interface->Callback3C      = NULL;
    Interface->Callback40      = NULL;
    Interface->BackendGlobal44 = (PVOID)&gRcdBusContext;

    *ContextOut = &gRcdBusContext;

    gRcdBusContext.ConnectCount++;
    gRcdDiag.BridgeAcceptedCount = gRcdBusContext.ConnectCount;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 bridge connected load=%08lX child=%08lX\n",
             DvtLoadHandle,
             gRcdDiag.LastClientDevNode);
#else
((void)0);
#endif

    return 1;
}


NTSTATUS
DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    ULONG i;
    NTSTATUS configStatus;

    RtlZeroMemory(&gRcdFastIo, sizeof(gRcdFastIo));
    RtlZeroMemory(&gRcdBusContext, sizeof(gRcdBusContext));
    RtlZeroMemory(&gRcdDiag, sizeof(gRcdDiag));
    /* 0.66A7 D1: no new Win95 NTKERN imports; 0 is unlocked spinlock. */
    #if !RCD_RELEASE_BUILD
    gRcdAudioLogLock = 0;
    RtlZeroMemory(&gRcdAudioLog, sizeof(gRcdAudioLog));
    gRcdAudioLog.Version = RCD_AUDIO_LOG_VERSION;
    gRcdSubTraceLock = 0;
    RtlZeroMemory(&gRcdSubTrace, sizeof(gRcdSubTrace));
    gRcdSubTrace.Version = RCD_SUB_TRACE_VERSION;
    #endif
#if !RCD_RELEASE_BUILD
    gRcdSubLastLba = 0;
    gRcdSubLastSequence = 0;
    gRcdSubLastCommand = 0;
    gRcdSubLastAudioStatus = 0;
    gRcdSubLastStatus = 0xFF;
    gRcdSubLastTrack = 0xFF;
    gRcdSubLastRequestKind = 0xFF;
#endif
    gRcdAudioCtlLock = 0;
    gRcdAudioOwner = NULL;
    RtlZeroMemory(gRcdAudioMailbox, sizeof(gRcdAudioMailbox));
    gRcdControlDevice = NULL;
    gRcdControlLinkCreated = FALSE;
    gRcdRegistryKey = NULL;
    gRcdMediaNotify = NULL;
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = NULL;
#endif
    gRcdGetDriveLetter = NULL;
    gRcdFileOpen = NULL;
    gRcdFileRead = NULL;
    gRcdFileClose = NULL;
    gRcdAsyncReset = NULL;
    gRcdAsyncNotify = NULL;
    gRcdAsyncLock = 0;
    #if !RCD_RELEASE_BUILD
    gRcdQLock = 0; /* Win95 strict import set: no new init dependency */
    RtlZeroMemory(gRcdQStats, sizeof(gRcdQStats));
    #endif
    RtlZeroMemory(gRcdAsyncPending, sizeof(gRcdAsyncPending));
    RtlZeroMemory(gRcdFastReadSlots, sizeof(gRcdFastReadSlots));
    RtlZeroMemory(gRcdMediaUpdating, sizeof(gRcdMediaUpdating));
    RtlZeroMemory(gRcdScsiActive95, sizeof(gRcdScsiActive95));
    RtlZeroMemory(gRcdDeferredScsiEject95, sizeof(gRcdDeferredScsiEject95));
    gRcdDeferredScsiEjectCount95 = 0;
    RtlZeroMemory(gRcdPreventRemoval, sizeof(gRcdPreventRemoval));
    gRcdAdapterRefreshing = FALSE;
    gRcdIosCompletionInFlight = 0;
    gRcdVmmThreadHandle = 0;
    gRcdVmmSemaphore = 0;
    gRcdWorkerStop = FALSE;
    gRcdWorkerStarted = FALSE;
    gRcdWorkerStarting = FALSE;
    gRcdAdapterPresent = TRUE;
    /* No virtual CD-ROM is published until RETROCD ADD (launcher action). */
    gRcdActiveUnitCount = 0;
    KeInitializeEvent(&gRcdChildRemovedEvent, NotificationEvent, FALSE);
    RtlZeroMemory(gRcdUnits, sizeof(gRcdUnits));
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        #if !RCD_RELEASE_BUILD
        gRcdQStats[i].Version = RCD_Q_STATUS_VERSION;
        gRcdQStats[i].Target = i;
        #endif
        gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;
        gRcdUnits[i].SenseKey = 0x02;
        gRcdUnits[i].SenseAsc = 0x3A;
        gRcdUnits[i].SenseAscq = 0x00;
    }

    /* Keep the existing config handle for optional per-session drive changes,
     * but NEVER reactivate saved targets on installation or OS reboot.
     * A legacy DriveConfig ActiveMask from 0.68/0.70 D35 must be ignored. */
    configStatus = RcdOpenConfigKey(RegistryPath);
    if (!NT_SUCCESS(configStatus)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: 0.70 settings key unavailable %08lX; configuration will be volatile\n",
                 configStatus);
#else
((void)0);
#endif
    }

    /* Clear persistent Win95 PnP trace values on every driver load. */
    RcdTraceRegDword(L"TraceBoot", 1);
    RcdTraceRegDword(L"TraceControlStatus", 0);
    RcdTraceRegDword(L"TraceAddDevice", 0);
    RcdTraceRegDword(L"TraceChildCreated", 0);
    RcdTraceRegDword(L"TraceFdoPnp", 0);
    RcdTraceRegDword(L"TraceLastFdoMinor", 0);
    RcdTraceRegDword(L"TraceStartEnter", 0);
    RcdTraceRegDword(L"TraceStartLowerStatus", 0);
    RcdTraceRegDword(L"TraceStartFinalStatus", 0);
    RcdTraceRegDword(L"TraceFdoStarted", 0);
    RcdTraceRegDword(L"TraceReenumContext", 0);
    RcdTraceRegDword(L"TraceReenumDevNode", 0);
    RcdTraceRegDword(L"TraceReenumFlagOld", 0);
    RcdTraceRegDword(L"TraceReenumFlagNew", 0);
    RcdTraceRegDword(L"TraceFdoCreateStatus", 0);
    RcdTraceRegDword(L"TraceAttachLower", 0);
    RcdTraceRegDword(L"TraceChildCreateStatus", 0);
    RcdTraceRegDword(L"TraceFdoFlagsReady", 0);
    RcdTraceRegDword(L"TraceFdoCharacteristics", 0);
    RcdTraceRegDword(L"TraceFdoDeviceType", 0);
    RcdTraceRegDword(L"TraceFdoStackSize", 0);
    RcdTraceRegDword(L"TraceAddDeviceDone", 0);
    RcdTraceRegDword(L"TraceBusRelations", 0);
    RcdTraceRegDword(L"TraceBusReturned", 0);
    RcdTraceRegDword(L"TracePdoPnp", 0);
    RcdTraceRegDword(L"TraceLastPdoMinor", 0);
    RcdTraceRegDword(L"TraceQueryId", 0);
    RcdTraceRegDword(L"TraceQueryCaps", 0);
    RcdTraceRegDword(L"TraceChildStarted", 0);

    gRcdDiag.Signature = RCD_DIAG_SIGNATURE;
    gRcdDiag.Version = RCD_DIAG_VERSION;
    gRcdDiag.DriverLoaded = 1;

    gRcdBusContext.Signature = RCD_BUS_SIGNATURE;
    gRcdBusContext.DriverObject = DriverObject;

    /*
     * The first DWORD deliberately advertises 0x74, matching the DT object.
     * The documented FAST_IO_DISPATCH prefix is 0x70 bytes; our private
     * callback occupies the extra DWORD at +70h.
     */
    gRcdFastIo.FastIo.SizeOfFastIoDispatch = sizeof(gRcdFastIo);
    gRcdFastIo.PrivateBridge = (PVOID)RcdPdrConnect;
    DriverObject->FastIoDispatch = &gRcdFastIo.FastIo;

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = RcdDispatch;
    }

    DriverObject->DriverExtension->AddDevice = RcdAddDevice;
    DriverObject->DriverUnload = RcdUnload;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 DriverEntry FastIo=%08lX bridge=%08lX\n",
             (ULONG)&gRcdFastIo.FastIo,
             (ULONG)RcdPdrConnect);
#else
((void)0);
#endif

    /* Worker is intentionally NOT started during driver/PDR installation. */
    /* It is created lazily by the first ISO OPEN request. */

    /* Diagnostic/mount control device is independent from the PnP child. */
    configStatus = RcdCreateControlDevice(DriverObject);
    RcdTraceRegDword(L"TraceControlStatus", (ULONG)configStatus);

    return STATUS_SUCCESS;
}


#include "..\GENERAL\BUS_CONTROL_DEVICE.H"


static NTSTATUS
RcdAddDevice(PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT PhysicalDeviceObject)
{
    NTSTATUS status;
    PDEVICE_OBJECT fdo = NULL;
    PRCD_DEVICE_EXTENSION ext;

    /* Win95 PnP trace: fixed ABI + registry mirror (no control device needed). */
    gRcdDiag.Error++;              /* AddDeviceCount */
    RcdTraceRegDword(L"TraceAddDevice", gRcdDiag.Error);

    /*
     * DTBUS_SHELL_1: reproduce every live-observed DT FDO creation property
     * except FILE_DEVICE_SECURE_OPEN.  SecureOpen is deliberately left at 0
     * because the earlier isolated test made Win95 report Code 2.  This leaves
     * exactly one visible IoCreateDevice characteristic unmatched while making
     * Flags, DeviceType, allocation size and initialization timing DT-like.
     *
     * Live DT 3.47:
     *   DeviceExtensionSize = 0x74
     *   DeviceType          = FILE_DEVICE_BUS_EXTENDER (0x2A)
     *   Characteristics     = FILE_DEVICE_SECURE_OPEN (0x100) [omitted here]
     *   Exclusive           = TRUE
     */
    status = IoCreateDevice(
        DriverObject,
        RCD_DT_FDO_EXTENSION_SIZE,
        NULL,
        FILE_DEVICE_BUS_EXTENDER,
        0,                          /* only deliberate DT mismatch */
        TRUE,
        &fdo
        );

    RcdTraceRegDword(L"TraceFdoCreateStatus", (ULONG)status);

    if (!NT_SUCCESS(status)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: IoCreateDevice(FDO) failed %08lX\n", status);
#else
((void)0);
#endif
        return status;
    }

    ext = (PRCD_DEVICE_EXTENSION)fdo->DeviceExtension;
    RtlZeroMemory(fdo->DeviceExtension, RCD_DT_FDO_EXTENSION_SIZE);

    ext->Signature = RCD_BUS_SIGNATURE;
    ext->Kind = RCD_KIND_FDO;
    ext->Self = fdo;
    ext->PhysicalDeviceObject = PhysicalDeviceObject;
    ext->LowerDeviceObject = IoAttachDeviceToDeviceStack(fdo, PhysicalDeviceObject);

    RcdTraceRegDword(L"TraceAttachLower", (ULONG)ext->LowerDeviceObject);

    if (ext->LowerDeviceObject == NULL) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: IoAttachDeviceToDeviceStack failed\n");
#else
((void)0);
#endif
        IoDeleteDevice(fdo);
        return STATUS_UNSUCCESSFUL;
    }

    gRcdBusContext.FunctionalDeviceObject = fdo;

    /* DT already owns its child PDO(s) before AddDevice returns. */
    status = RcdEnsureChildPdo(ext);
    RcdTraceRegDword(L"TraceChildCreateStatus", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        IoDetachDevice(ext->LowerDeviceObject);
        gRcdBusContext.FunctionalDeviceObject = NULL;
        IoDeleteDevice(fdo);
        return status;
    }

    /*
     * DT does not set DO_POWER_PAGABLE on this FDO.  Exclusive=TRUE above
     * leaves the live-observed final Flags value at 0x00000008 once the
     * initialization bit is cleared.  Clear DO_DEVICE_INITIALIZING only after
     * the child object/list is ready, matching DT's AddDevice ordering.
     */
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;

    RcdTraceRegDword(L"TraceFdoFlagsReady", (ULONG)fdo->Flags);
    RcdTraceRegDword(L"TraceFdoCharacteristics", (ULONG)fdo->Characteristics);
    RcdTraceRegDword(L"TraceFdoDeviceType", (ULONG)fdo->DeviceType);
    RcdTraceRegDword(L"TraceFdoStackSize", (ULONG)fdo->StackSize);
    RcdTraceRegDword(L"TraceAddDeviceDone", 1);

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: AddDevice FDO=%08lX PDO=%08lX lower=%08lX flags=%08lX char=%08lX type=%08lX stack=%lu\n",
             (ULONG)fdo,
             (ULONG)PhysicalDeviceObject,
             (ULONG)ext->LowerDeviceObject,
             (ULONG)fdo->Flags,
             (ULONG)fdo->Characteristics,
             (ULONG)fdo->DeviceType,
             (ULONG)fdo->StackSize);
#else
((void)0);
#endif

    return STATUS_SUCCESS;
}


static NTSTATUS
RcdEnsureChildPdo(PRCD_DEVICE_EXTENSION FdoExt)
{
    NTSTATUS status;
    PDEVICE_OBJECT pdo;
    PRCD_DEVICE_EXTENSION childExt;

    if (FdoExt->ChildPdo != NULL) {
        return STATUS_SUCCESS;
    }

    pdo = NULL;

    status = IoCreateDevice(
        gRcdBusContext.DriverObject,
        RCD_DT_PDO_EXTENSION_SIZE,
        NULL,
        FILE_DEVICE_CONTROLLER,
        FILE_AUTOGENERATED_DEVICE_NAME,
        FALSE,
        &pdo
        );

    if (!NT_SUCCESS(status)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: IoCreateDevice(child PDO) failed %08lX\n", status);
#else
((void)0);
#endif
        return status;
    }

    childExt = (PRCD_DEVICE_EXTENSION)pdo->DeviceExtension;
    RtlZeroMemory(pdo->DeviceExtension, RCD_DT_PDO_EXTENSION_SIZE);

    childExt->Signature = RCD_BUS_SIGNATURE;
    childExt->Kind = RCD_KIND_PDO;
    childExt->Self = pdo;
    childExt->ParentFdo = FdoExt->Self;
    childExt->Present = TRUE;
    childExt->Started = FALSE;

    /*
     * Match the Win95 d347bus PDO exactly: IoCreateDevice uses
     * FILE_DEVICE_CONTROLLER + FILE_AUTOGENERATED_DEVICE_NAME and
     * the driver only clears DO_DEVICE_INITIALIZING here.
     */
    pdo->Flags &= ~DO_DEVICE_INITIALIZING;

    FdoExt->ChildPdo = pdo;
    gRcdDiag.ChildCreated = 1;
    RcdTraceRegDword(L"TraceChildCreated", 1);

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: child PDO created %08lX device=PCI\\RCDPRT&0&0&0 hardware=*RCDPRT&0&0&0\n",
             (ULONG)pdo);
#else
((void)0);
#endif

    return STATUS_SUCCESS;
}


#include "..\GENERAL\BUS_RELATIONS.H"


static NTSTATUS
RcdRefreshAdapter(VOID)
{
    PDEVICE_OBJECT fdo;
    PRCD_DEVICE_EXTENSION fdoExt;
    PRCD_DEVICE_EXTENSION childExt;
    KIRQL oldIrql;
    ULONG i;

    /*
     * WIN95_RUNTIME_1 two-phase adapter refresh.
     *
     * Phase 1 is initiated by ADD/REMOVE:
     *   - omit the SCSI-adapter child from BusRelations;
     *   - arm the Win95 NTKERN re-enumeration flag;
     *   - return to user mode.
     *
     * RetroCD.exe then calls CM_Reenumerate_DevNode(ROOT\RCDBUS\0000).
     * The child receives REMOVE_DEVICE and parentExt->ChildPdo becomes NULL.
     *
     * Phase 2 is IOCTL_RCD_REFRESH_FINISH. It makes the adapter present again,
     * arms the flag once more, then RetroCD.exe re-enumerates the root again.
     * IOS therefore reloads RcdPrt.pdr and rescans the active target table.
     */
    fdo = gRcdBusContext.FunctionalDeviceObject;
    if (fdo == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    fdoExt = (PRCD_DEVICE_EXTENSION)fdo->DeviceExtension;
    if (fdoExt == NULL ||
        fdoExt->Signature != RCD_BUS_SIGNATURE ||
        fdoExt->Kind != RCD_KIND_FDO ||
        fdoExt->PhysicalDeviceObject == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* IOS is rebuilding the adapter: block any pending or new async IOS
     * callbacks until refresh finishes, retaining the PDR function slots
     * just as this Win95 path already retains its IFSMgr file callbacks. */
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdIosCompletionInFlight != 0) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return STATUS_DEVICE_BUSY;
    }
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdAsyncPending[i] != NULL || gRcdMediaUpdating[i]) {
            KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
            return STATUS_DEVICE_BUSY;
        }
    }
    gRcdAdapterRefreshing = TRUE;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

    if (fdoExt->ChildPdo != NULL) {
        childExt = (PRCD_DEVICE_EXTENSION)fdoExt->ChildPdo->DeviceExtension;
        if (childExt != NULL &&
            childExt->Signature == RCD_BUS_SIGNATURE &&
            childExt->Kind == RCD_KIND_PDO) {
            childExt->Present = FALSE;
        }
    }

    /* Win95 can keep the PDR loaded without a second bridge reconnect
     * during ADD/REMOVE. Retain the media notification callback across
     * the two-phase adapter rescan, as already done for PDR file/async
     * callbacks. gRcdAdapterPresent gates calls during the refresh.
     * Uninstall/parent removal still clear this callback. */
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = NULL;
#endif
    gRcdGetDriveLetter = NULL;
    /* D80 Win95: ADD/REMOVE does not guarantee a second PDR bridge
     * connection after the two-phase adapter refresh.  D77-D79 cleared
     * these two callbacks here and never restored them in the no-reconnect
     * case: READ was rejected before enqueue (D79 gate reason 5).
     *
     * Preserve their addresses exactly as we already preserve the live
     * PDR IFSMgr FileOpen/Read/Close callbacks across this same refresh.
     * gRcdAdapterRefreshing plus the no-pending check above prevent
     * invoking either async callback while IOS rebuilds the adapter.
     * Any real PDR re-connect overwrites both pointers in RcdPdrConnect.
     * DriverEntry and the full-uninstall path still clear the pointers. */
    gRcdAdapterPresent = FALSE;

    RcdArmWin95NtKernReenumeration(fdoExt->PhysicalDeviceObject);
    return STATUS_SUCCESS;
}


static NTSTATUS
RcdFinishAdapterRefresh(VOID)
{
    PDEVICE_OBJECT fdo;
    PRCD_DEVICE_EXTENSION fdoExt;
    PRCD_DEVICE_EXTENSION childExt;

    fdo = gRcdBusContext.FunctionalDeviceObject;
    if (fdo == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    fdoExt = (PRCD_DEVICE_EXTENSION)fdo->DeviceExtension;
    if (fdoExt == NULL ||
        fdoExt->Signature != RCD_BUS_SIGNATURE ||
        fdoExt->Kind != RCD_KIND_FDO ||
        fdoExt->PhysicalDeviceObject == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    /*
     * WIN95_RUNTIME_5:
     *
     * Win95/NTKERN does not reliably send IRP_MN_REMOVE_DEVICE to this
     * software PDO when ConfigMgr removes the RCDPRT child.  Runtime_1..4
     * incorrectly waited for parentExt->ChildPdo to become NULL and therefore
     * timed out even though IOS had already removed the logical CD-ROM.
     *
     * Keep one persistent PDO for the lifetime of RCDBUS.  ConfigMgr/IOS may
     * remove and recreate its devnode around that same PDO.  Make the PDO
     * visible again and re-enumerate the parent; RcdBuildBusRelations will
     * return the existing object instead of requiring REMOVE_DEVICE first.
     */
    if (fdoExt->ChildPdo != NULL) {
        childExt = (PRCD_DEVICE_EXTENSION)fdoExt->ChildPdo->DeviceExtension;
        if (childExt != NULL &&
            childExt->Signature == RCD_BUS_SIGNATURE &&
            childExt->Kind == RCD_KIND_PDO) {
            childExt->Present = TRUE;
        }
    }

    gRcdAdapterPresent = TRUE;
    gRcdAdapterRefreshing = FALSE;
    RcdArmWin95NtKernReenumeration(fdoExt->PhysicalDeviceObject);
    return STATUS_SUCCESS;
}


static NTSTATUS
RcdPrepareUninstall(VOID)
{
    PDEVICE_OBJECT fdo;
    PRCD_DEVICE_EXTENSION fdoExt;
    PRCD_DEVICE_EXTENSION childExt;
    ULONG i;
    KIRQL oldIrql;

    /*
     * WIN95_RUNTIME_2:
     * Prepare the complete RetroCD tree for removal in one operation.
     *
     * Do not repeatedly remove/recreate the IOS adapter while uninstalling.
     * Instead:
     *   1. persist an empty target table;
     *   2. mark the one RCDPRT adapter PDO absent;
     *   3. arm Win95 NTKERN's re-enumeration flag.
     *
     * Uninstall.exe then calls CM_Reenumerate_DevNode(ROOT\RCDBUS\0000),
     * which removes the RCDPRT child through the normal PnP path, and only
     * after that removes the RCDBUS root subtree.
     */
    fdo = gRcdBusContext.FunctionalDeviceObject;
    if (fdo == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    fdoExt = (PRCD_DEVICE_EXTENSION)fdo->DeviceExtension;
    if (fdoExt == NULL ||
        fdoExt->Signature != RCD_BUS_SIGNATURE ||
        fdoExt->Kind != RCD_KIND_FDO ||
        fdoExt->PhysicalDeviceObject == NULL) {
        return STATUS_INVALID_DEVICE_STATE;
    }

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdAdapterRefreshing || gRcdIosCompletionInFlight != 0) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return STATUS_DEVICE_BUSY;
    }
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdAsyncPending[i] != NULL || gRcdMediaUpdating[i]) {
            KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
            return STATUS_DEVICE_BUSY;
        }
    }
    gRcdAdapterRefreshing = TRUE;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    /* Stop in the same VMM context in which IFSMgr file handles live;
     * never retire worker code while IOS still owns an IOP. */
    RcdStopWorker();

    gRcdMediaNotify = NULL;
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = NULL;
#endif
    gRcdGetDriveLetter = NULL;
    gRcdAsyncNotify = NULL;
    gRcdAsyncReset = NULL;

    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdUnits[i].IsoRingHandle != 0 && gRcdFileClose != NULL) {
            (VOID)gRcdFileClose(gRcdUnits[i].IsoRingHandle);
            gRcdUnits[i].IsoRingHandle = 0;
        }
        RcdCloseCueFiles95(&gRcdUnits[i]);

        RtlZeroMemory(&gRcdUnits[i], sizeof(gRcdUnits[i]));
        gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;
        gRcdUnits[i].SenseKey = 0x02;
        gRcdUnits[i].SenseAsc = 0x3A;
        gRcdUnits[i].SenseAscq = 0x00;
    }

    gRcdActiveUnitCount = 0;
    (VOID)RcdSavePersistentConfig();

    if (fdoExt->ChildPdo != NULL) {
        childExt = (PRCD_DEVICE_EXTENSION)fdoExt->ChildPdo->DeviceExtension;
        if (childExt != NULL &&
            childExt->Signature == RCD_BUS_SIGNATURE &&
            childExt->Kind == RCD_KIND_PDO) {
            childExt->Present = FALSE;
        }
    }

    gRcdAdapterPresent = FALSE;
    RcdArmWin95NtKernReenumeration(fdoExt->PhysicalDeviceObject);

    return STATUS_SUCCESS;
}


static ULONG
RcdNotifyMediaChange(ULONG Target, ULONG Present)
{
    ULONG i;
    PRCD_MEDIA_NOTIFY notify;
    ULONG result;
#if !RCD_RELEASE_BUILD
    const char *reason = "none";
    ULONG lastResult = 0;
#endif
    LARGE_INTEGER interval;

    if (Target >= RCD_DT_UNIT_COUNT) {
        return 0;
    }

    /*
     * MOUNT/UNMOUNT do not rebuild the adapter; the target DCB normally
     * already exists.  The old 100 x 100 ms retry loop could therefore add
     * up to ten seconds to every media change (and twice that to a remount).
     * Keep only a very short grace period for the rare moment when IOS is
     * still publishing the DCB after ADD/boot.
     */
    interval.QuadPart = -100000; /* 10 ms, relative */

    for (i = 0; i < 5; i++) {
        notify = gRcdMediaNotify;
        if (gRcdAdapterPresent && notify != NULL) {
            result = notify(Target, Present);
            /* PDR returns 1 only when IOS accepts the event.  A missing
             * DCB returns 0; 0001xxxxh encodes an IOS error result. */
            if (result == 1) {
#if !RCD_RELEASE_BUILD
                if (i != 0)
                    DbgPrint("RCDBUS: media notify target=%lu present=%lu accepted attempt=%lu previous=%s PDR=%08lX\n",
                             Target, Present, i + 1, reason, lastResult);
#endif
                return 1;
            }
#if !RCD_RELEASE_BUILD
            lastResult = result;
            reason = result == 0 ? "DCB unavailable" :
                     (result & 0x10000UL) != 0 ? "IOS rejected event" :
                     "unexpected PDR result";
#endif
        }
#if !RCD_RELEASE_BUILD
        else {
            reason = !gRcdAdapterPresent ? "adapter refreshing" :
                     "PDR callback unavailable";
            lastResult = 0;
        }
#endif

        if (i + 1 < 5) {
            KeDelayExecutionThread(KernelMode, FALSE, &interval);
        }
    }

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: media notify target=%lu present=%lu failed after %lu attempts: %s PDR=%08lX\n",
             Target, Present, i, reason, lastResult);
#else
((void)0);
#endif
    return 0;
}


/*
 * D14 controlled comparison with D13:
 *  D13: IOS DEVICE_ARRIVED with UA fallback.
 *  D14: one SCSI UNIT ATTENTION (06/28/00) on MOUNT; no
 *       ISP_DEVICE_ARRIVED from RcdAnnounceMountedMedia.
 * Existing removal notifications are intentionally unchanged.
 * This is an experimental diagnostic, not a proven fix.
 */
static VOID
RcdAnnounceMountedMedia(ULONG Target, ULONG WasPresent)
{
    KIRQL irq;
    if (Target >= RCD_DT_UNIT_COUNT)
        return;

    /* A newly inserted disc starts with its software tray unlocked.
     * Explicit -u/-r can always override PREVENT on the previous disc. */
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    gRcdPreventRemoval[Target] = 0;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);

    /* D14 diagnostic: use SCSI UNIT ATTENTION only for insertion.
     * Do not send ISP_DEVICE_ARRIVED to IOS for a MOUNT.
     * A replacement still explicitly removes the old medium first.
     * This change is NOT a confirmed fix for double AutoRun. */
    if (WasPresent)
        (VOID)RcdNotifyMediaChange(Target, 0);

    gRcdUnits[Target].UnitAttention = 1;
    RcdRememberUnitSense(Target, 0x06, 0x28, 0x00);
}

static VOID
RcdCloseCueFiles95(PRCD_UNIT_STATE Unit)
{
    ULONG i;

    if (Unit == NULL)
        return;

    if (Unit->CcdSubHandle != 0 && gRcdFileClose != NULL)
        (VOID)gRcdFileClose(Unit->CcdSubHandle);
    Unit->CcdSubHandle = 0;
    Unit->CcdSubBytes = 0;

    for (i = 0; i < Unit->CueFileCount && i < RCD_DISC_MAP_MAX_FILES; i++) {
        if (Unit->CueFileHandles[i] != 0 && gRcdFileClose != NULL) {
            (VOID)gRcdFileClose(Unit->CueFileHandles[i]);
        }
        Unit->CueFileHandles[i] = 0;
    }
    Unit->CueFileCount = 0;
}

static NTSTATUS
RcdCueReadSectorFromMap95(
    PRCD_DISC_MAP_HEADER Header,
    PULONG Handles,
    ULONG Lba,
    PUCHAR Dest,
    BOOLEAN ValidateXaHeader
    )
{
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    PRCD_DISC_FILE_DESC file;
    ULONG i;
    ULONG endLba;
    ULONG fileFrame;
    ULONG bytesRead;
    ULONGLONG byteOffset;
    UCHAR xaHeader[24];

    if (Header == NULL || Handles == NULL || Dest == NULL ||
        gRcdFileRead == NULL)
        return STATUS_INVALID_PARAMETER;

    files = (PRCD_DISC_FILE_DESC)((PUCHAR)Header + sizeof(*Header));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             Header->FileCount * sizeof(*files));

    track = NULL;
    for (i = 0; i < Header->TrackCount; i++) {
        endLba = (i + 1 < Header->TrackCount) ?
                 tracks[i + 1].DiscStartLba : Header->LeadOutLba;
        if (Lba >= tracks[i].DiscStartLba && Lba < endLba) {
            track = &tracks[i];
            break;
        }
    }

    if (track == NULL || track->FileIndex >= Header->FileCount)
        return STATUS_INVALID_PARAMETER;

    if (track->Mode != RCD_TRACK_MODE_MODE1_2048 &&
        track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
        track->Mode != RCD_TRACK_MODE_MODE2_2352)
        return STATUS_NOT_SUPPORTED;

    file = &files[track->FileIndex];
    fileFrame = track->Index01 + (Lba - track->DiscStartLba);
    if (fileFrame >= file->FrameCount)
        return STATUS_INVALID_PARAMETER;

    if (Handles[track->FileIndex] == 0)
        return STATUS_INVALID_HANDLE;

    /*
     * MODE2/2352 XA is sector-dependent.  Form 1 carries 2048 bytes
     * of filesystem data at +24; Form 2 carries 2324 bytes and is not
     * a normal 2048-byte CDFS logical block.
     */
    if (track->Mode == RCD_TRACK_MODE_MODE2_2352) {
        if ((track->SectorSize != 2352 &&
             track->SectorSize != 2448) ||
            track->PayloadOffset != 24 ||
            (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0)
            return STATUS_INVALID_PARAMETER;

        byteOffset = RcdDiscTrackByteOffset(Header,track,Lba);
        if (byteOffset > (ULONGLONG)0xFFFFFFFFUL ||
            byteOffset + (ULONGLONG)track->SectorSize > (ULONGLONG)file->SizeLow)
            return STATUS_INVALID_PARAMETER;

        if (ValidateXaHeader) {
            bytesRead = 0;
            if (RcdCpuFileRead95(Handles[track->FileIndex],
                             xaHeader,
                             sizeof(xaHeader),
                             (ULONG)byteOffset,
                             &bytesRead) == 0 ||
                bytesRead != sizeof(xaHeader))
                return STATUS_END_OF_FILE;

            /* Raw Mode 2 sector and duplicated XA subheader. */
            if (!RcdXaHeaderForm(xaHeader))
                return STATUS_INVALID_PARAMETER;

            /* XA submode bit 5 selects Form 2.  Stage 5 supports Form 1 for filesystem READs only. */
            if (RcdXaHeaderForm(xaHeader) == 2)
                return STATUS_NOT_SUPPORTED;
        }

        bytesRead = 0;
        if (RcdCpuFileRead95(Handles[track->FileIndex],
                         Dest,
                         RCD_SECTOR_SIZE,
                         (ULONG)(byteOffset + (ULONGLONG)24UL),
                         &bytesRead) == 0 ||
            bytesRead != RCD_SECTOR_SIZE)
            return STATUS_END_OF_FILE;

        return STATUS_SUCCESS;
    }

    if (track->PayloadSize != RCD_SECTOR_SIZE)
        return STATUS_NOT_SUPPORTED;

    byteOffset = RcdDiscTrackByteOffset(Header,track,Lba) +
                 (ULONGLONG)track->PayloadOffset;
    if (byteOffset > (ULONGLONG)0xFFFFFFFFUL ||
        byteOffset + RCD_SECTOR_SIZE > (ULONGLONG)file->SizeLow)
        return STATUS_INVALID_PARAMETER;

    bytesRead = 0;
    if (RcdCpuFileRead95(Handles[track->FileIndex],
                     Dest,
                     RCD_SECTOR_SIZE,
                     (ULONG)byteOffset,
                     &bytesRead) == 0 ||
        bytesRead != RCD_SECTOR_SIZE)
        return STATUS_END_OF_FILE;

    return STATUS_SUCCESS;
}

/* Both Win95 cooked read paths use the same validator as the Win98
 * R0 worker. This fixed 2352-byte buffer belongs to the single Win95
 * VMM file worker; it is never used by IOS or the PDR callback. */
static UCHAR gRcdIntegrityScratch95[2352];

static NTSTATUS
RcdCueValidateSector95(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR RawFrame,
                       BOOLEAN StrictEcc)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    ULONG i, end, actual, handle;
    ULONGLONG offset;
    ULONGLONG edcStart = 0;
    int integrity;

    if (Unit == NULL || Unit->DiscMap == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return STATUS_INVALID_DEVICE_STATE;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (RcdSectorErrorHasMap(hdr)) {
        /* The validated MDS v1 list is authoritative. No EDC/ECC scan
         * of other MDS sectors (including AOE2's ECC-Q-only LBA 1772). */
        return RcdSectorErrorMappedLba(hdr, Unit->DiscMapBytes, Lba) ?
               STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
    }
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             hdr->FileCount * sizeof(*files));
    track = NULL;
    for (i = 0; i < hdr->TrackCount; ++i) {
        end = (i + 1 < hdr->TrackCount) ?
              tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
        if (Lba >= tracks[i].DiscStartLba && Lba < end) {
            track = &tracks[i];
            break;
        }
    }
    if (track == NULL || track->FileIndex >= hdr->FileCount)
        return STATUS_INVALID_PARAMETER;
    if (hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2 ||
        hdr->Version == RCD_DISC_MAP_VERSION_MDS_V2_DPM ||
        (RCD_DISC_IS_MDS_V2_MULTI(hdr->Version) &&
         track->SectorSize == 2144UL)) {
        if (track->Mode != RCD_TRACK_MODE_MODE1_2048 ||
            track->SectorSize != 2144UL)
            return STATUS_INVALID_PARAMETER;
        if (RawFrame == NULL) {
            handle = Unit->CueFileHandles[track->FileIndex];
            offset = RcdDiscTrackByteOffset(hdr,track,Lba);
            if (!handle || offset > (ULONGLONG)0xFFFFFFFFUL ||
                offset > files[track->FileIndex].SizeLow ||
                2048UL > files[track->FileIndex].SizeLow-(ULONG)offset)
                return STATUS_INVALID_PARAMETER;
            actual = 0;
            if (!RcdCpuFileRead95(handle,gRcdIntegrityScratch95,2048UL,
                        (ULONG)offset,&actual) || actual != 2048UL)
                return STATUS_END_OF_FILE;
            RawFrame = gRcdIntegrityScratch95;
        }
        return RcdSectorErrorMdsV2Cooked(hdr,track,RawFrame) ?
               STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
    }
    if (track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
        track->Mode != RCD_TRACK_MODE_MODE2_2352)
        return STATUS_SUCCESS; /* MODE1/2048 has no stored EDC/ECC. */
    if ((track->SectorSize != 2352 && track->SectorSize != 2448) ||
        gRcdFileRead == NULL)
        return STATUS_INVALID_PARAMETER;

    if (RawFrame == NULL) {
        handle = Unit->CueFileHandles[track->FileIndex];
        offset = RcdDiscTrackByteOffset(hdr, track, Lba);
        if (handle == 0 || offset > (ULONGLONG)0xFFFFFFFFUL ||
            offset > (ULONGLONG)files[track->FileIndex].SizeLow ||
            2352UL > files[track->FileIndex].SizeLow - (ULONG)offset)
            return STATUS_INVALID_PARAMETER;
        actual = 0;
        if (!RcdCpuFileRead95(handle, gRcdIntegrityScratch95, 2352UL,
                          (ULONG)offset, &actual) || actual != 2352UL)
            return STATUS_END_OF_FILE;
        RawFrame = gRcdIntegrityScratch95;
    }
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95)
        edcStart = RcdCpuReadTsc();
#endif
    integrity = RcdSectorErrorRawIntegrity(hdr,RawFrame,
                   track->Mode == RCD_TRACK_MODE_MODE2_2352,StrictEcc);
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95) {
        RcdCpuAddWords(&gRcdCpuWorkSample95.EdcCyclesLo,
                         &gRcdCpuWorkSample95.EdcCyclesHi,
                         RcdCpuReadTsc() - edcStart);
        ++gRcdCpuWorkSample95.EdcCalls;
    }
#endif
    /* For cooked 2048-byte reads, an EDC-valid payload can be delivered
     * even with nonmatching stored P/Q. Raw 2352-byte SCSI reads retain
     * strict parity checks for protection probes. */
    if (RcdSectorErrorRejectRaw(integrity,StrictEcc))
        return STATUS_UNSUCCESSFUL;
    return STATUS_SUCCESS;
}

static NTSTATUS
RcdCueReadSector95(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest)
{
    NTSTATUS status;
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    ULONG i, end;
    if (Unit == NULL || Unit->DiscMap == NULL ||
        Dest == NULL || Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return STATUS_INVALID_DEVICE_STATE;

    status = RcdCueValidateSector95(Unit, Lba, NULL, FALSE);
    if (!NT_SUCCESS(status))
        return status;

    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    /* DEV14: the validator just read the complete raw frame into its
     * single-worker scratch buffer. Reuse its cooked bytes instead of
     * issuing a second IFSMgr read at payload offset +16/+24. An MDS
     * error map does not read into scratch, so keep its one-read path. */
    if (hdr->Version != RCD_DISC_MAP_VERSION_MDS_ERR) {
        files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
        tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
                         hdr->FileCount * sizeof(*files));
        track = NULL;
        for (i = 0; i < hdr->TrackCount; ++i) {
            end = (i + 1 < hdr->TrackCount) ?
                   tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
            if (Lba >= tracks[i].DiscStartLba && Lba < end) {
                track = &tracks[i];
                break;
            }
        }
        if (track != NULL && track->FileIndex < hdr->FileCount &&
            ((track->Mode == RCD_TRACK_MODE_MODE1_2352 &&
              track->PayloadOffset == 16 &&
              track->PayloadSize == RCD_SECTOR_SIZE) ||
             (track->Mode == RCD_TRACK_MODE_MODE2_2352 &&
              track->PayloadOffset == 24 &&
              (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) != 0)) &&
            (track->SectorSize == 2352 || track->SectorSize == 2448) &&
            track->PayloadOffset <= 2352UL - RCD_SECTOR_SIZE &&
            (ULONGLONG)track->Index01 +
                (ULONGLONG)(Lba - track->DiscStartLba) <
                (ULONGLONG)files[track->FileIndex].FrameCount) {
            RcdCpuCopy95(Dest,
                          gRcdIntegrityScratch95 + track->PayloadOffset,
                          RCD_SECTOR_SIZE);
            return STATUS_SUCCESS;
        }
    }
    return RcdCueReadSectorFromMap95(
        hdr,
        Unit->CueFileHandles,
        Lba,
        Dest,
        FALSE);
}

/* 0.80 parity: the Win98 MODE SELECT(6) block descriptor is meaningful
 * only when all READ(10) LBAs have genuine 2352-byte backing frames. */
#define RCD_RAW_HANDLE_FIELD CueFileHandles
#include "../GENERAL/BUS_RAW_BLOCK_AVAILABLE.H"
#undef RCD_RAW_HANDLE_FIELD

/* The 95 IFSMgr worker reads the original main-channel frame. No IOS
 * callback, PDR contract or extra cache is involved. */
static NTSTATUS
RcdRawReadSector95(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    ULONG i, end, handle, actual;
    ULONGLONG offset;
    NTSTATUS status;
    if (Unit == NULL || Unit->DiscMap == NULL || Dest == NULL ||
        gRcdFileRead == NULL ||
        Unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        Lba >= Unit->SectorCount)
        return STATUS_INVALID_PARAMETER;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (RcdSectorErrorMappedLba(hdr,Unit->DiscMapBytes,Lba))
        return STATUS_UNSUCCESSFUL;
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
                                  hdr->FileCount * sizeof(*files));
    track = NULL;
    for (i = 0; i < hdr->TrackCount; ++i) {
        end = (i + 1 < hdr->TrackCount) ?
              tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
        if (Lba >= tracks[i].DiscStartLba && Lba < end) {
            track = &tracks[i];
            break;
        }
    }
    if (track == NULL || track->FileIndex >= hdr->FileCount ||
        (track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
         track->Mode != RCD_TRACK_MODE_MODE2_2352) ||
        (track->SectorSize != 2352 && track->SectorSize != 2448))
        return STATUS_NOT_SUPPORTED;
    offset = RcdDiscTrackByteOffset(hdr, track, Lba);
    handle = Unit->CueFileHandles[track->FileIndex];
    if (handle == 0 || offset > (ULONGLONG)0xFFFFFFFFUL ||
        offset > (ULONGLONG)files[track->FileIndex].SizeLow ||
        2352UL > files[track->FileIndex].SizeLow - (ULONG)offset)
        return STATUS_INVALID_PARAMETER;
    actual = 0;
    if (!RcdCpuFileRead95(handle, Dest, 2352UL, (ULONG)offset, &actual) ||
        actual != 2352UL)
        return STATUS_END_OF_FILE;
    status = RcdCueValidateSector95(Unit, Lba, Dest, TRUE);
    return status;
}

/*
 * D82: Win95 async CUE data loader, based on the existing D26 Win98
 * contiguous-frame reader.  A single IFSMgr ring-0 read covers up to
 * 16 physical frames in one track/file; raw 2352-byte frames are unpacked
 * into successive 2048-byte SCSI logical blocks.  MODE2 Form 1 uses +24
 * exactly as the previously verified per-sector reader (the mount PVD
 * validator retains its independent XA header check).
 *
 * A one-frame request and allocation failure use the original reader.
 * Scratch is nonpaged, allocated lazily, and freed by the async worker on
 * every return path.  No IOS/SRB completion or media lifetime changes.
 */
static NTSTATUS
RcdCueReadBlocks95(PRCD_UNIT_STATE Unit, ULONG Lba, ULONG Blocks,
                   PUCHAR Dest, PUCHAR *Scratch, PULONG FailedLba)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    PRCD_DISC_FILE_DESC file;
    ULONGLONG frame64;
    ULONGLONG firstByte;
    ULONG trackEnd;
    ULONG fileFrame;
    ULONG sectorSize;
    ULONG payloadOffset;
    ULONG batch;
    ULONG bytes;
    ULONG bytesRead;
    ULONG fileReadOk;
    ULONG i;
    ULONG j;
    NTSTATUS status;

    if (Unit == NULL || Unit->DiscMap == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER) ||
        Dest == NULL || Scratch == NULL || gRcdFileRead == NULL)
        return STATUS_INVALID_PARAMETER;

    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             hdr->FileCount * sizeof(*files));

    while (Blocks != 0) {
        track = NULL;
        trackEnd = 0;
        for (i = 0; i < hdr->TrackCount; i++) {
            ULONG end = (i + 1 < hdr->TrackCount) ?
                        tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
            if (Lba >= tracks[i].DiscStartLba && Lba < end) {
                track = &tracks[i];
                trackEnd = end;
                break;
            }
        }
        if (track == NULL || track->FileIndex >= hdr->FileCount ||
            trackEnd <= Lba)
            return STATUS_INVALID_PARAMETER;
        if (track->Mode != RCD_TRACK_MODE_MODE1_2048 &&
            track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
            track->Mode != RCD_TRACK_MODE_MODE2_2352)
            return STATUS_NOT_SUPPORTED;

        file = &files[track->FileIndex];
        frame64 = (ULONGLONG)track->Index01 +
                  (ULONGLONG)(Lba - track->DiscStartLba);
        if (frame64 >= (ULONGLONG)file->FrameCount ||
            Unit->CueFileHandles[track->FileIndex] == 0)
            return STATUS_INVALID_PARAMETER;
        fileFrame = (ULONG)frame64;

        batch = Blocks;
        if (batch > RCD_CUE_BATCH_FRAMES)
            batch = RCD_CUE_BATCH_FRAMES;
        if (batch > trackEnd - Lba)
            batch = trackEnd - Lba;
        if (batch > file->FrameCount - fileFrame)
            batch = file->FrameCount - fileFrame;
        if (batch == 0)
            return STATUS_INVALID_PARAMETER;

        /* Do not add an allocation or alter the known single-block path. */
        if (batch == 1) {
#if !RCD_RELEASE_BUILD
            gRcdDiag.CueIfsCalls++;
            gRcdDiag.CueIfsBytesRequested += RCD_SECTOR_SIZE;
#endif
            status = RcdCueReadSector95(Unit, Lba, Dest);
            if (!NT_SUCCESS(status)) {
                if (FailedLba != NULL) *FailedLba = Lba;
                return status;
            }
            Dest += RCD_SECTOR_SIZE;
            ++Lba;
            --Blocks;
            continue;
        }

        sectorSize = track->SectorSize;
        payloadOffset = track->PayloadOffset;
        /* MODE2's disc-map PayloadSize may be zero (XA Form 1/2). */
        if (track->Mode != RCD_TRACK_MODE_MODE2_2352 &&
            track->PayloadSize != RCD_SECTOR_SIZE)
            return STATUS_NOT_SUPPORTED;

        if (track->Mode == RCD_TRACK_MODE_MODE1_2352 ||
            track->Mode == RCD_TRACK_MODE_MODE2_2352 ||
            (RCD_DISC_IS_MDS_V2(hdr->Version) &&
             track->Mode == RCD_TRACK_MODE_MODE1_2048 &&
             track->SectorSize == 2144UL)) {
            if (((sectorSize != RCD_CUE_RAW_FRAME &&
                  sectorSize != RCD_CUE_RAW_MAX_FRAME) &&
                 !(RCD_DISC_IS_MDS_V2(hdr->Version) &&
                   sectorSize == 2144UL && payloadOffset == 0)) ||
                (track->Mode == RCD_TRACK_MODE_MODE1_2352 &&
                 payloadOffset != 16) ||
                (track->Mode == RCD_TRACK_MODE_MODE2_2352 &&
                 (payloadOffset != 24 ||
                  (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0)))
                return STATUS_INVALID_PARAMETER;

            if (*Scratch == NULL)
                *Scratch = (PUCHAR)ExAllocatePool(NonPagedPool,
                             RCD_CUE_BATCH_FRAMES * RCD_CUE_RAW_MAX_FRAME);
            if (*Scratch == NULL) {
                /* Low-RAM 486/Win95 fallback: no new failure mode. */
                for (j = 0; j < batch; j++) {
#if !RCD_RELEASE_BUILD
                    gRcdDiag.CueIfsCalls++;
                    gRcdDiag.CueIfsBytesRequested += RCD_SECTOR_SIZE;
#endif
                    status = RcdCueReadSector95(Unit, Lba + j,
                                 Dest + j * RCD_SECTOR_SIZE);
                    if (!NT_SUCCESS(status)) {
                        if (FailedLba != NULL) *FailedLba = Lba + j;
                        return status;
                    }
                }
                Dest += batch * RCD_SECTOR_SIZE;
                Lba += batch;
                Blocks -= batch;
                continue;
            }
        } else {
            if (sectorSize != RCD_SECTOR_SIZE || payloadOffset != 0)
                return STATUS_INVALID_PARAMETER;
        }

        firstByte = RcdDiscTrackByteOffset(hdr,track,Lba);
        bytes = batch * sectorSize;
        if (firstByte > (ULONGLONG)0xFFFFFFFFUL ||
            firstByte + (ULONGLONG)bytes > (ULONGLONG)file->SizeLow)
            return STATUS_INVALID_PARAMETER;

        bytesRead = 0;
#if !RCD_RELEASE_BUILD
        gRcdDiag.CueIfsCalls++;
        gRcdDiag.CueIfsBatchedCalls++;
        gRcdDiag.CueIfsBytesRequested += bytes;
#endif
        fileReadOk = RcdCpuFileRead95(Unit->CueFileHandles[track->FileIndex],
                         (sectorSize == RCD_SECTOR_SIZE) ? Dest : *Scratch,
                         bytes, (ULONG)firstByte, &bytesRead);
        if (fileReadOk == 0 || bytesRead != bytes)
            return STATUS_END_OF_FILE;

        /* The Win95 IFSMgr batch and window paths must enforce the same
         * MDS read-error list / raw EDC+ECC policy as Win98. Validate
         * before extracting any cooked payload or publishing a cache hit. */
        for (j = 0; j < batch; ++j) {
            status = RcdCueValidateSector95(Unit, Lba + j,
                         (sectorSize == RCD_SECTOR_SIZE) ? NULL :
                         (*Scratch + j * sectorSize), FALSE);
            if (!NT_SUCCESS(status)) {
                if (FailedLba != NULL) *FailedLba = Lba + j;
                return status;
            }
        }

        if (sectorSize != RCD_SECTOR_SIZE) {
            for (j = 0; j < batch; j++) {
                RcdCpuCopy95(Dest + j * RCD_SECTOR_SIZE,
                              *Scratch + j * sectorSize + payloadOffset,
                              RCD_SECTOR_SIZE);
            }
        }
        Dest += batch * RCD_SECTOR_SIZE;
        Lba += batch;
        Blocks -= batch;
    }
    return STATUS_SUCCESS;
}

/* D89: prepare a single physically contiguous CUE window. Resolve its
 * backing file and byte offset before claiming a cache slot, and clamp
 * its length to one track, one file and 128 KiB of actual raw storage.
 * No IFSMgr access or allocation is performed by this helper. */
static ULONG
RcdWindowPrepareCue95(PRCD_UNIT_STATE Unit, ULONG Lba, ULONG Count,
                      PULONG Handle, PULONG ByteOffset,
                      PULONG SectorBytes, PULONG PayloadOffset)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    ULONG i;
    ULONG trackEnd;
    ULONG inTrack;
    ULONG fileRemaining;
    ULONG stride;
    ULONG payload;
    ULONGLONG firstByte;

    if (Unit->DiscMap == NULL || Unit->DiscMapBytes <
        sizeof(RCD_DISC_MAP_HEADER) || Handle == NULL ||
        ByteOffset == NULL || SectorBytes == NULL ||
        PayloadOffset == NULL)
        return 0;

    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (hdr->FileCount == 0 || hdr->FileCount > RCD_DISC_MAP_MAX_FILES ||
        hdr->TrackCount == 0 || hdr->TrackCount > RCD_DISC_MAP_MAX_TRACKS)
        return 0;
    if (Unit->DiscMapBytes < sizeof(*hdr) +
        hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
        hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC))
        return 0;

    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
            hdr->FileCount * sizeof(*files));
    for (i = 0; i < hdr->TrackCount; i++) {
        track = &tracks[i];
        trackEnd = (i + 1 < hdr->TrackCount) ?
                    tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
        if (Lba < track->DiscStartLba || Lba >= trackEnd)
            continue;
        if (track->FileIndex >= hdr->FileCount ||
            (track->Mode != RCD_TRACK_MODE_MODE1_2048 &&
             track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
             track->Mode != RCD_TRACK_MODE_MODE2_2352))
            return 0;
        stride = track->SectorSize;
        payload = track->PayloadOffset;
        if ((track->Mode == RCD_TRACK_MODE_MODE1_2048 &&
             (stride != RCD_SECTOR_SIZE || payload != 0 ||
              track->PayloadSize != RCD_SECTOR_SIZE)) ||
            (track->Mode == RCD_TRACK_MODE_MODE1_2352 &&
             ((stride != RCD_CUE_RAW_FRAME &&
               stride != RCD_CUE_RAW_MAX_FRAME) || payload != 16 ||
              track->PayloadSize != RCD_SECTOR_SIZE)) ||
            (track->Mode == RCD_TRACK_MODE_MODE2_2352 &&
             ((stride != RCD_CUE_RAW_FRAME &&
               stride != RCD_CUE_RAW_MAX_FRAME) || payload != 24 ||
              (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0)) ||
            payload > stride || RCD_SECTOR_SIZE > stride - payload ||
            Unit->CueFileHandles[track->FileIndex] == 0)
            return 0;
        if (Count > RCD_WINDOW_BYTES / stride)
            Count = RCD_WINDOW_BYTES / stride;
        if (Count > trackEnd - Lba)
            Count = trackEnd - Lba;
        inTrack = Lba - track->DiscStartLba;
        if (track->Index01 >= files[track->FileIndex].FrameCount ||
            inTrack >= files[track->FileIndex].FrameCount - track->Index01)
            return 0;
        fileRemaining = files[track->FileIndex].FrameCount -
                        track->Index01 - inTrack;
        if (Count > fileRemaining)
            Count = fileRemaining;
        firstByte = RcdDiscTrackByteOffset(hdr,track,Lba);
        if (firstByte > (ULONGLONG)0xFFFFFFFFUL ||
            firstByte >= (ULONGLONG)files[track->FileIndex].SizeLow)
            return 0;
        fileRemaining = (files[track->FileIndex].SizeLow -
                         (ULONG)firstByte) / stride;
        if (Count > fileRemaining)
            Count = fileRemaining;
        *Handle = Unit->CueFileHandles[track->FileIndex];
        *ByteOffset = (ULONG)firstByte;
        *SectorBytes = stride;
        *PayloadOffset = payload;
        return Count;
    }
    return 0;
}

/* D90: measure ONLY the two 64-KiB-window fill sites below.  Other
 * IFSMgr users (mount/PVD, read fallback, audio) retain D89 behavior
 * and are intentionally excluded from these per-window counters. */
static ULONG
RcdWindowTimedFileRead95(ULONG Handle, PUCHAR Dest, ULONG Bytes,
                         ULONG Offset, PULONG Actual)
{
#if RCD_071_PERF_DIAGNOSTICS
    ULONG startMs;
    ULONG elapsedMs;
    ULONG result;

    startMs = RcdDpmGetTimeMs();
    result = RcdCpuFileRead95(Handle, Dest, Bytes, Offset, Actual);
    elapsedMs = RcdDpmGetTimeMs() - startMs;
    gRcdDiag.PerfFileReadCalls++;
    gRcdDiag.PerfFileReadBytes += Bytes;
    gRcdDiag.PerfFileReadMs += elapsedMs;
    if (elapsedMs > gRcdDiag.PerfFileReadMaxMs)
        gRcdDiag.PerfFileReadMaxMs = elapsedMs;
    return result;
#else
    return RcdCpuFileRead95(Handle, Dest, Bytes, Offset, Actual);
#endif
}

#if RCD_RELEASE_BUILD
#define RCD_CPU_PROFILE_ENABLED95(Target) 0
#define RCD_CCD_PROFILE_ENABLED95(Target) 0
#else
#define RCD_CPU_PROFILE_ENABLED95(Target) gRcdCpuProfiles95[(Target)].Enabled
#define RCD_CCD_PROFILE_ENABLED95(Target) gRcdCcdProfiles[(Target)].Enabled
#endif

#include "../GENERAL/BUS_PROFILE_COUNT.H"
#define RCD_CCD_PROFILE_WINDOW PRCD_READ_WINDOW
#define RCD_CCD_PROFILE_LOCK gRcdAsyncLock
#define RCD_CCD_PROFILE_ENABLED(Target) RCD_CCD_PROFILE_ENABLED95(Target)
#include "../GENERAL/BUS_CCD_PROFILE.H"
#undef RCD_CCD_PROFILE_ENABLED
#undef RCD_CCD_PROFILE_LOCK
#undef RCD_CCD_PROFILE_WINDOW

/* D88 shared read side: caller MUST hold gRcdAsyncLock.  Writers never
 * change a Ready slot's data until they have cleared Ready under that same
 * lock.  In particular no file access or allocation occurs under the lock.
 * Both the IOS fast path and the existing VMM worker use this lookup. */
static BOOLEAN
RcdWindowCopyHitLocked95(ULONG Target, ULONG Lba, PUCHAR Dest)
{
    PRCD_READ_WINDOW slot;
    ULONG epoch;
    ULONG i;

    epoch = gRcdReadMediaEpoch[Target];
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; i++) {
        slot = &gRcdReadWindows[i];
        if (slot->Ready && slot->Data != NULL &&
            slot->Target == Target && slot->MediaEpoch == epoch &&
            Lba >= slot->StartLba &&
            Lba - slot->StartLba < slot->Blocks) {
            if (slot->StorageSectorBytes < RCD_SECTOR_SIZE ||
                slot->PayloadOffset > slot->StorageSectorBytes ||
                RCD_SECTOR_SIZE >
                    slot->StorageSectorBytes - slot->PayloadOffset)
                return FALSE;
            RtlCopyMemory(Dest,
                          slot->Data + (Lba - slot->StartLba) *
                          slot->StorageSectorBytes + slot->PayloadOffset,
                          RCD_SECTOR_SIZE);

#if !RCD_RELEASE_BUILD
            RcdCcdProfileHitLocked(Target, slot, Lba);
#else
    ((void)0);
#endif
            if (RCD_CPU_PROFILE_ENABLED95(Target))
                ++gRcdCpuProfiles95[Target].WindowHits;
            slot->LastUse = ++gRcdReadWindowClock;
#if RCD_071_PERF_DIAGNOSTICS
            gRcdDiag.WindowHits++;
#endif
            return TRUE;
        }
    }
    return FALSE;
}

/* Win95 equivalent of the Win98 published-window bulk copy.
 * Raw MDS sectors are stored with their physical stride and payload
 * offset; copy ONLY verified logical 2048-byte payloads. A published
 * prefix never contains a sector that failed EDC/error-map validation.
 * The caller is the deferred worker and owns the media; the same async
 * spinlock prevents concurrent eviction or unmount during the copy. */
static ULONG
RcdWindowCopyCachedRun95(ULONG Target, ULONG Lba, ULONG Blocks, PUCHAR Dest)
{
    PRCD_READ_WINDOW slot;
    KIRQL irq;
    ULONG epoch, i, j, copied, within, stride, payload;
    PUCHAR src;

    if (Target >= RCD_DT_UNIT_COUNT || Dest == NULL || Blocks == 0)
        return 0;
    if (Blocks > RCD_95_CACHE_COPY_MAX_BLOCKS)
        Blocks = RCD_95_CACHE_COPY_MAX_BLOCKS;

    copied = 0;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    epoch = gRcdReadMediaEpoch[Target];
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i) {
        slot = &gRcdReadWindows[i];
        if (!slot->Ready || slot->Data == NULL || slot->Target != Target ||
            slot->MediaEpoch != epoch || Lba < slot->StartLba)
            continue;
        within = Lba - slot->StartLba;
        if (within >= slot->Blocks)
            continue;
        stride = slot->StorageSectorBytes;
        payload = slot->PayloadOffset;
        if (stride < RCD_SECTOR_SIZE || payload > stride ||
            RCD_SECTOR_SIZE > stride - payload)
            continue;
        copied = slot->Blocks - within;
        if (copied > Blocks)
            copied = Blocks;
        src = slot->Data + within * stride + payload;
        for (j = 0; j < copied; ++j) {
            RcdCpuCopy95(Dest + j * RCD_SECTOR_SIZE,
                         src + j * stride, RCD_SECTOR_SIZE);
        }
        slot->LastUse = ++gRcdReadWindowClock;
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.WindowHits += copied;
#endif
        break;
    }
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return copied;
}

/* Ready-window hits complete synchronously in IOS (AL=0).  Neither the
 * callback-to-IFSMgr nor the VMM worker is allowed on this stack.  The
 * existing async lock also controls media-update admission, so a hit may
 * not straddle unmount, replacement or an outstanding async owner.  Keep
 * the entire 2-KiB copy and SRB status store inside that short lock. */
static BOOLEAN
RcdWindowTrySyncRead95(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks)
{
    PRCD_UNIT_STATE unit;
    KIRQL oldIrql;
    BOOLEAN hit;

    if (Blocks != 1 || Target >= RCD_DT_UNIT_COUNT || Srb == NULL)
        return FALSE;

    unit = &gRcdUnits[Target];
    hit = FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdAdapterRefreshing || gRcdMediaUpdating[Target] ||
        gRcdAsyncPending[Target] != NULL ||
        gRcdIosCompletionInFlight != 0 || gRcdWorkerStop ||
        !unit->Active || !unit->MediaPresent) {
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.SyncCacheGated++;
#endif
    } else if (RcdWindowCopyHitLocked95(Target, Lba,
                                        RcdSrbDataBuffer(Srb))) {
        RcdScsiSuccess(Srb, RCD_SECTOR_SIZE);
        if (RCD_CPU_PROFILE_ENABLED95(Target))
            ++gRcdCpuProfiles95[Target].RequestedSectors;
        if (RCD_CCD_PROFILE_ENABLED95(Target) &&
            RcdIsMountedCcd(unit))
            ++gRcdCcdProfiles[Target].SyncHits;
#if RCD_071_PERF_DIAGNOSTICS
        unit->ReadCount++;
        unit->LastLba = Lba;
        unit->LastBlocks = 1;
        unit->LastStatus = STATUS_SUCCESS;
#endif
#if RCD_071_PERF_DIAGNOSTICS
        if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
            /* D83 counters previously incremented only inside worker.
             * Preserve their meaning as all accepted CUE READ SRBs. */
            gRcdDiag.CueReadRequests++;
            gRcdDiag.CueReadSingleRequests++;
            gRcdDiag.CueReadLogicalBlocks++;
            if (gRcdDiag.CueReadMaxBlocks < 1)
                gRcdDiag.CueReadMaxBlocks = 1;
        }
        gRcdDiag.SyncCacheHits++;
#endif
        hit = TRUE;
    } else {
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.SyncCacheMisses++;
#endif
    }
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    return hit;
}

/* The Win95 VMM worker is the only writer/filler. For CUE, read raw frames
 * directly into a window in <=64-KiB IFSMgr chunks; publish physical
 * stride/offset for subsequent synchronous IOS hit copies. */
static BOOLEAN
RcdWindowReadSingle95(ULONG Target, PRCD_UNIT_STATE Unit,
                      ULONG Lba, PUCHAR Dest)
{
    PRCD_READ_WINDOW slot;
    PRCD_READ_WINDOW candidate;
    ULONG epoch;
    ULONG i;
    ULONG count;
    ULONG bytes;
    ULONG offset;
    ULONG copied;
    ULONG actual;
    ULONG fileReadOk;
    ULONG chooseEmpty;
    ULONG fileHandle;
    ULONG stride;
    ULONG payload;
    ULONGLONG trackStart = 0;
#if RCD_071_PERF_DIAGNOSTICS
    ULONG fillStartMs;
    ULONG fillElapsedMs;
#endif
    NTSTATUS status;
    KIRQL oldIrql;
    BOOLEAN filled;

    if (Target >= RCD_DT_UNIT_COUNT || Unit == NULL || Dest == NULL ||
        !Unit->MediaPresent || Lba >= Unit->SectorCount ||
        gRcdFileRead == NULL)
        return FALSE;

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    epoch = gRcdReadMediaEpoch[Target];
    if (RcdWindowCopyHitLocked95(Target, Lba, Dest)) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return TRUE;
    }
    if (RcdIsMountedCcd(Unit) && RCD_CCD_PROFILE_ENABLED95(Target))
        ++gRcdCcdProfiles[Target].Misses;
#if !RCD_RELEASE_BUILD
    gRcdDiag.WindowMisses++;
#endif
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95)
        ++gRcdCpuWorkSample95.WindowMisses;
#endif
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    count = Unit->SectorCount - Lba;
    if (count > RCD_WINDOW_BLOCKS)
        count = RCD_WINDOW_BLOCKS;
    /* DEV16: same CCD read-ahead as Win98; physical raw stride and
     * file/track boundaries are still capped by RcdWindowPrepareCue95. */
    if (RcdIsMountedCcd(Unit) && count > RCD_95_CCD_PREFETCH_BLOCKS)
        count = RCD_95_CCD_PREFETCH_BLOCKS;
    fileHandle = 0;
    stride = RCD_SECTOR_SIZE;
    payload = 0;
    offset = 0;
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95)
        trackStart = RcdCpuReadTsc();
#endif
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN)
        count = RcdWindowPrepareCue95(Unit, Lba, count,
                    &fileHandle, &offset, &stride, &payload);
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95 &&
        Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        RcdCpuAddWords(&gRcdCpuWorkSample95.TrackCyclesLo,
                         &gRcdCpuWorkSample95.TrackCyclesHi,
                         RcdCpuReadTsc() - trackStart);
        ++gRcdCpuWorkSample95.TrackLookups;
    }
#endif
    if (count < 2) {
#if !RCD_RELEASE_BUILD
        gRcdDiag.WindowFallbacks++;
#endif
#if !RCD_RELEASE_BUILD
        if (gRcdCpuWorkActive95)
            ++gRcdCpuWorkSample95.FallbackReads;
#endif
        if (RcdIsMountedCcd(Unit))

#if !RCD_RELEASE_BUILD
            RcdCcdProfileFallback(Target);
#else
    ((void)0);
#endif
        return FALSE;
    }
#if RCD_071_PERF_DIAGNOSTICS
    fillStartMs = RcdDpmGetTimeMs();
#endif

    /* Select under the same lock used by IOS cache hits.  Clear Ready
     * BEFORE releasing the lock: an IOS READ can never copy from a slot
     * while the worker is replacing its contents. */
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdReadMediaEpoch[Target] != epoch) {
        if (RCD_CCD_PROFILE_ENABLED95(Target))
            ++gRcdCcdProfiles[Target].Fallbacks;
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
#if !RCD_RELEASE_BUILD
        gRcdDiag.WindowFallbacks++;
#endif
        return FALSE;
    }
    candidate = NULL;
    chooseEmpty = 0;
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; i++) {
        slot = &gRcdReadWindows[i];
        if (!slot->Ready ||
            gRcdReadMediaEpoch[slot->Target] != slot->MediaEpoch) {
            candidate = slot;
            chooseEmpty = 1;
            break;
        }
        if (candidate == NULL || slot->LastUse < candidate->LastUse)
            candidate = slot;
    }
    if (candidate == NULL) {
        if (RCD_CCD_PROFILE_ENABLED95(Target))
            ++gRcdCcdProfiles[Target].Fallbacks;
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return FALSE;
    }
    if (candidate->ProfileTracked && candidate->Ready &&
        candidate->Target < RCD_DT_UNIT_COUNT &&
        RCD_CCD_PROFILE_ENABLED95(candidate->Target)) {
        PRCD_CCD_PROFILE profile = &gRcdCcdProfiles[candidate->Target];
        ++profile->Evictions;
        profile->EvictedUnused += candidate->Blocks -
            RcdCcdProfileCountUsed(candidate->ProfileUsedMask);
    }
    candidate->ProfileTracked = 0;
    candidate->ProfileUsedMask = 0;
#if !RCD_RELEASE_BUILD
    if (!chooseEmpty)
        gRcdDiag.WindowEvictions++;
#endif
    candidate->Ready = 0;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

    /* Nonpaged allocation and all IFSMgr calls stay OUTSIDE spinlock.
     * The existing worker is the only writer; IOS sees Ready=0 here. */
    if (candidate->Data == NULL) {
        candidate->Data = (PUCHAR)ExAllocatePool(NonPagedPool,
                                                 RCD_WINDOW_BYTES);
        if (candidate->Data == NULL) {
#if !RCD_RELEASE_BUILD
            gRcdDiag.WindowFallbacks++;
#endif
            if (RcdIsMountedCcd(Unit))

#if !RCD_RELEASE_BUILD
                RcdCcdProfileFallback(Target);
#else
    ((void)0);
#endif
            return FALSE;
        }
#if !RCD_RELEASE_BUILD
        gRcdDiag.WindowAllocated++;
#endif
    }

    status = STATUS_INVALID_DEVICE_STATE;
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        bytes = count * stride; /* <= RCD_WINDOW_BYTES, validated above */
        copied = 0;
        status = STATUS_SUCCESS;
        while (copied < bytes) {
            ULONG chunk = bytes - copied;
            if (chunk > RCD_READ_CHUNK)
                chunk = RCD_READ_CHUNK;
            actual = 0;
#if !RCD_RELEASE_BUILD
            gRcdDiag.CueIfsCalls++;
            gRcdDiag.CueIfsBatchedCalls++;
            gRcdDiag.CueIfsBytesRequested += chunk;
#endif
            if (RcdIsMountedCcd(Unit) &&
                RCD_CCD_PROFILE_ENABLED95(Target))

#if !RCD_RELEASE_BUILD
                RcdCcdProfileFileRead(Target, chunk);
#else
    ((void)0);
#endif
#if !RCD_RELEASE_BUILD
            gRcdDiag.FileReadRequested = chunk;
#endif
            fileReadOk = RcdWindowTimedFileRead95(fileHandle,
                        candidate->Data + copied, chunk,
                        offset + copied, &actual);
#if !RCD_RELEASE_BUILD
            gRcdDiag.FileReadReturn = fileReadOk;
            gRcdDiag.FileReadActual = actual;
#endif
            if (!fileReadOk || actual != chunk) {
                status = STATUS_END_OF_FILE;
                break;
            }
            copied += chunk;
        }
    } else if (Unit->MountedImageType == RCD_IMAGE_TYPE_ISO &&
               Unit->IsoRingHandle != 0) {
        bytes = count * RCD_SECTOR_SIZE;
        offset = Lba * RCD_SECTOR_SIZE;
        copied = 0;
        status = STATUS_SUCCESS;
        while (copied < bytes) {
            ULONG chunk = bytes - copied;
            if (chunk > RCD_READ_CHUNK)
                chunk = RCD_READ_CHUNK;
            actual = 0;
#if !RCD_RELEASE_BUILD
            gRcdDiag.FileReadRequested = chunk;
#endif
            fileReadOk = RcdWindowTimedFileRead95(Unit->IsoRingHandle,
                                      candidate->Data + copied,
                                      chunk, offset + copied, &actual);
#if !RCD_RELEASE_BUILD
            gRcdDiag.FileReadReturn = fileReadOk;
            gRcdDiag.FileReadActual = actual;
#endif
            if (!fileReadOk || actual != chunk) {
                status = STATUS_END_OF_FILE;
                break;
            }
            copied += chunk;
        }
    }

    /* Check the complete speculative raw window BEFORE Ready=1. A bad
     * frame later in the read-ahead range must not cause a good first
     * sector to fail; publish only the verified prefix. This also keeps
     * IOS's synchronous cache-hit path free of EDC/ECC computation. */
    if (NT_SUCCESS(status) &&
        Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        for (i = 0; i < count; ++i) {
            status = RcdCueValidateSector95(Unit, Lba + i,
                                  candidate->Data + i * stride, FALSE);
            if (!NT_SUCCESS(status))
                break;
        }
        if (i > 0 && i < count) {
            count = i;
            status = STATUS_SUCCESS;
        }
    }

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    filled = NT_SUCCESS(status) &&
             gRcdReadMediaEpoch[Target] == epoch && !gRcdWorkerStop;
    if (!filled) {
#if !RCD_RELEASE_BUILD
        gRcdDiag.WindowFillFailures++;
        gRcdDiag.WindowFallbacks++;
#endif
        if (RCD_CCD_PROFILE_ENABLED95(Target))
            ++gRcdCcdProfiles[Target].Fallbacks;
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return FALSE;
    }

    candidate->Target = Target;
    candidate->MediaEpoch = epoch;
    candidate->StartLba = Lba;
    candidate->Blocks = count;
    candidate->StorageSectorBytes = stride;
    candidate->PayloadOffset = payload;
    candidate->LastUse = ++gRcdReadWindowClock;
    candidate->Ready = 1;
    if (RcdIsMountedCcd(Unit) && RCD_CCD_PROFILE_ENABLED95(Target)) {
        PRCD_CCD_PROFILE profile = &gRcdCcdProfiles[Target];
        ++profile->Fills;
        profile->WindowBlocks += count;
        ++profile->WindowUsed; /* sector zero is returned immediately */
        candidate->ProfileTracked = 1;
        candidate->ProfileUsedMask = 1UL;
    }
#if !RCD_RELEASE_BUILD
    gRcdDiag.WindowFills++;
#endif
#if !RCD_RELEASE_BUILD
    if (gRcdCpuWorkActive95)
        ++gRcdCpuWorkSample95.WindowFills;
#endif
#if !RCD_RELEASE_BUILD
    gRcdDiag.WindowBlocksLoaded += count;
#endif
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

    /* Only the worker can start another fill, so the published source
     * remains immutable until this copy has finished. */
    RcdCpuCopy95(Dest, candidate->Data + payload, RCD_SECTOR_SIZE);
#if RCD_071_PERF_DIAGNOSTICS
    fillElapsedMs = RcdDpmGetTimeMs() - fillStartMs;
    gRcdDiag.PerfWindowSamples++;
    gRcdDiag.PerfWindowFillMs += fillElapsedMs;
    if (fillElapsedMs > gRcdDiag.PerfWindowFillMaxMs)
        gRcdDiag.PerfWindowFillMaxMs = fillElapsedMs;
#endif
    return TRUE;
}

/* Win95 DPM MDX: reuse the existing four shared 128-KiB windows.
 * Store only VALIDATED 2048-byte payloads; compressed groups, 2144-byte
 * strides and mapped medium errors are decoded via their existing reader.
 * The writer is the serialized VMM file worker; a cache hit and the
 * publication/eviction transitions use the existing IOS spinlock.
 * StarForce probe requests never call this helper.
 *
 * A read-ahead failure publishes only the verified prefix. Failure on
 * the requested sector falls back to the established MDX error path.
 * No extra resident buffers, no new IFSMgr interface. */
#define RCD_95_MDX_DPM_PREFETCH_BLOCKS 16UL
static BOOLEAN
RcdWindowReadMdxDpm95(ULONG Target, PRCD_UNIT_STATE Unit,
                      ULONG Lba, PUCHAR Dest, PRCD_MDX_READ_CONTEXT95 Io)
{
    PRCD_READ_WINDOW slot, victim;
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_MULTI_RUNTIME *multi;
    KIRQL irq;
    ULONG epoch, count, filled, i, oldest;
    BOOLEAN valid;
    int code;

    if (Target >= RCD_DT_UNIT_COUNT || Unit == NULL || Dest == NULL ||
        Io == NULL || !Unit->DpmEnabled || Lba >= Unit->SectorCount)
        return FALSE;
    if (Unit->MountedImageType != RCD_IMAGE_TYPE_MDX &&
        Unit->MountedImageType != RCD_IMAGE_TYPE_MDX_MULTI)
        return FALSE;
    if (RcdWindowCopyCachedRun95(Target, Lba, 1, Dest) != 0)
        return TRUE;

    count = Unit->SectorCount - Lba;
    if (count > RCD_95_MDX_DPM_PREFETCH_BLOCKS)
        count = RCD_95_MDX_DPM_PREFETCH_BLOCKS;

    /* Never read across a track boundary for multi-track MDX, or a
     * missing data/pregap range. The fallback keeps its exact sense data. */
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) {
        RCD_MDX_U32 trackIndex;
        multi = (RCD_MDX_MULTI_RUNTIME *)Unit->DiscMap;
        if (multi == NULL || multi->Disc == NULL ||
            RcdMdxMultiFindTrack(multi->Disc,Lba,&trackIndex)!=RCD_MDX_OK ||
            multi->Disc->Tracks[trackIndex].Audio)
            return FALSE;
        if (count > multi->Disc->Tracks[trackIndex].Image.SectorCount -
                    (Lba - multi->Disc->Tracks[trackIndex].DiscLba))
            count = multi->Disc->Tracks[trackIndex].Image.SectorCount -
                    (Lba - multi->Disc->Tracks[trackIndex].DiscLba);
    } else {
        multi = NULL;
    }
    if (count < 2)
        return FALSE;

    victim = NULL;
    oldest = 0xFFFFFFFFUL;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    epoch = gRcdReadMediaEpoch[Target];
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i) {
        slot = &gRcdReadWindows[i];
        if (!slot->Ready ||
            gRcdReadMediaEpoch[slot->Target] != slot->MediaEpoch) {
            victim = slot;
            break;
        }
        if (victim == NULL || slot->LastUse < oldest) {
            victim = slot;
            oldest = slot->LastUse;
        }
    }
    if (victim == NULL) {
        KeReleaseSpinLock(&gRcdAsyncLock,irq);
        return FALSE;
    }
    /* Keep the existing 512 KiB window budget; the buffers are shared
     * across ISO/CUE/MDS/MDX rather than allocated in addition. */
    victim->Ready = 0;
    victim->ProfileTracked = 0;
    victim->ProfileUsedMask = 0;
    KeReleaseSpinLock(&gRcdAsyncLock,irq);

    if (victim->Data == NULL) {
        victim->Data=(PUCHAR)ExAllocatePool(NonPagedPool,RCD_WINDOW_BYTES);
        if (victim->Data == NULL)
            return FALSE;
    }

    filled = 0;
    mdx = (PRCD_MDX_RUNTIME)Unit->DiscMap;
    for (i = 0; i < count; ++i) {
        PUCHAR sector = victim->Data + i * RCD_SECTOR_SIZE;
        if (multi != NULL) {
            code = RcdMultiReadData(multi,Lba+i,sector,Io);
        } else {
            code = RcdMdxReadSector(&mdx->Image,Lba+i,sector,Io,
                                   RcdMdxRingRead95,RcdMdxInflateRaw);
            if (code == RCD_MDX_OK &&
                RcdSectorErrorMdxCooked(&mdx->Image,sector))
                code = RCD_MDX_MAPPED_ERROR;
        }
        if (code != RCD_MDX_OK)
            break;
        ++filled;
    }

    KeAcquireSpinLock(&gRcdAsyncLock,&irq);
    valid = (gRcdReadMediaEpoch[Target] == epoch &&
             !gRcdWorkerStop && filled != 0);
    if (valid) {
        victim->Target=Target;
        victim->MediaEpoch=epoch;
        victim->StartLba=Lba;
        victim->Blocks=filled;
        victim->StorageSectorBytes=RCD_SECTOR_SIZE;
        victim->PayloadOffset=0;
        victim->LastUse=++gRcdReadWindowClock;
        victim->Ready=1;
        RcdCpuCopy95(Dest,victim->Data,RCD_SECTOR_SIZE);
    } else {
        victim->Ready=0;
    }
    KeReleaseSpinLock(&gRcdAsyncLock,irq);
    return valid;
}

/* Called only after a successful media transition under the existing D86
 * quiescence gate. A generation change invalidates all matching windows
 * without freeing a buffer which another target's worker may be using. */
static VOID
RcdWindowInvalidateTarget95(ULONG Target)
{
    KIRQL oldIrql;
    if (Target < RCD_DT_UNIT_COUNT) {
        KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
        if (RCD_CCD_PROFILE_ENABLED95(Target)) {
            ULONG i;
            for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i) {
                PRCD_READ_WINDOW slot = &gRcdReadWindows[i];
                if (slot->Ready && slot->ProfileTracked &&
                    slot->Target == Target &&
                    slot->MediaEpoch == gRcdReadMediaEpoch[Target]) {
                    ++gRcdCcdProfiles[Target].Evictions;
                    gRcdCcdProfiles[Target].EvictedUnused += slot->Blocks -
                        RcdCcdProfileCountUsed(slot->ProfileUsedMask);
                    slot->ProfileTracked = 0;
                }
            }
        }
        ++gRcdReadMediaEpoch[Target];
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    }
}

/* Hide every slot from IOS before freeing worker-owned buffers.  No
 * allocation/free or IFSMgr call may run with gRcdAsyncLock held. */
static VOID
RcdWindowFreeAll95(VOID)
{
    ULONG i;
    KIRQL oldIrql;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; i++)
        gRcdReadWindows[i].Ready = 0;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; i++) {
        if (gRcdReadWindows[i].Data != NULL) {
            ExFreePool(gRcdReadWindows[i].Data);
            gRcdReadWindows[i].Data = NULL;
        }
    }
}

static NTSTATUS
RcdMountDiscMap95(PVOID Buffer, ULONG InputBytes)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC dataTrack;
    PRCD_UNIT_STATE unit;
    PVOID mapCopy;
    ULONG handles[RCD_DISC_MAP_MAX_FILES];
    ULONG expected;
    ULONG target;
    ULONG i;
    ULONG imageBytes;
    ULONG subHandle;
    ULONG subBytes;
    PRCD_DISC_CCD_EXTRA ccdExtra;
    ULONG dataEnd;
    ULONG volumeSectors;
    ULONG oldIsoHandle;
    PUCHAR pvd;
    NTSTATUS status;

    if (Buffer == NULL || InputBytes < sizeof(RCD_DISC_MAP_HEADER) ||
        gRcdFileOpen == NULL || gRcdFileRead == NULL || gRcdFileClose == NULL)
        return STATUS_INVALID_DEVICE_STATE;

    hdr = (PRCD_DISC_MAP_HEADER)Buffer;
    status = RcdValidateDiscMapPacket(hdr, InputBytes, &expected, &ccdExtra);
    if (!NT_SUCCESS(status))
        return status;

    target = RcdResolveTarget(hdr->Target);
    if (target == RCD_TARGET_DEFAULT || !gRcdUnits[target].Active)
        return STATUS_NO_SUCH_DEVICE;

    files = (PRCD_DISC_FILE_DESC)((PUCHAR)Buffer + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             hdr->FileCount * sizeof(*files));

    status = RcdValidateDiscMapLayout(hdr, files, tracks, &dataTrack);
    if (!NT_SUCCESS(status))
        return status;

    RtlZeroMemory(handles, sizeof(handles));
    subHandle = 0;
    subBytes = 0;
    mapCopy = NULL;
    pvd = NULL;
    status = STATUS_SUCCESS;

    for (i = 0; i < hdr->FileCount; i++) {
        imageBytes = 0;
        handles[i] = gRcdFileOpen(files[i].Path, &imageBytes);
        if (handles[i] == 0 || imageBytes < files[i].SizeLow) {
            status = STATUS_INVALID_HANDLE;
            goto Fail;
        }
    }
    if (ccdExtra != NULL && ccdExtra->SubPath[0] != 0) {
        subHandle = gRcdFileOpen(ccdExtra->SubPath, &subBytes);
        if (subHandle == 0 || subBytes != ccdExtra->SubBytes) {
            status = STATUS_INVALID_HANDLE;
            goto Fail;
        }
    }

    pvd = (PUCHAR)ExAllocatePool(NonPagedPool, RCD_SECTOR_SIZE);
    if (pvd == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }

    status = RcdCueReadSectorFromMap95(hdr,
                                       handles,
                                       dataTrack->DiscStartLba + 16,
                                       pvd,
                                       TRUE);
    if (!NT_SUCCESS(status))
        goto Fail;

    gRcdDiag.MountStage = 31;
    gRcdDiag.MountBytesRead = RCD_SECTOR_SIZE;
    gRcdDiag.MountPvdDword0 = *((PULONG)(pvd + 0));
    gRcdDiag.MountPvdDword1 = *((PULONG)(pvd + 4));

    if (!RcdPvdPrimaryIdValid(pvd)) {
        status = STATUS_INVALID_PARAMETER;
        goto Fail;
    }

    volumeSectors = RcdPvdVolumeSectors(pvd);
    if (!RcdPvdMinimumVolumeValid(volumeSectors)) {
        status = STATUS_INVALID_PARAMETER;
        goto Fail;
    }

    for (i = 0; i < hdr->TrackCount; i++) {
        if (&tracks[i] == dataTrack) {
            dataEnd = (i + 1 < hdr->TrackCount) ?
                      tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
            if (dataEnd < dataTrack->DiscStartLba ||
                volumeSectors > dataEnd - dataTrack->DiscStartLba) {
                status = STATUS_INVALID_PARAMETER;
                goto Fail;
            }
            break;
        }
    }

    /* DEV10: on a single mapped data track, ISO9660 volume length is
     * not necessarily the physical CD length. Verify the last sector
     * before exposing the complete track through READ CAPACITY/READ(10).
     * Audio/multi-track mounts keep their established boundary. */
    if (hdr->TrackCount == 1 && dataTrack == &tracks[0] &&
        tracks[0].DiscStartLba == 0 &&
        hdr->LeadOutLba > volumeSectors &&
        NT_SUCCESS(RcdCueReadSectorFromMap95(hdr, handles,
                     hdr->LeadOutLba - 1, pvd, FALSE)))
        volumeSectors = hdr->LeadOutLba;

    mapCopy = ExAllocatePool(NonPagedPool, expected);
    if (mapCopy == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }
    RtlCopyMemory(mapCopy, Buffer, expected);
    ((PRCD_DISC_MAP_HEADER)mapCopy)->Target = target;

    unit = &gRcdUnits[target];
    oldIsoHandle = unit->IsoRingHandle;
    unit->IsoRingHandle = 0;
    if (oldIsoHandle != 0)
        (VOID)gRcdFileClose(oldIsoHandle);

    RcdCloseCueFiles95(unit);
    RcdFreeDiscMap(target);

    unit->DiscMap = mapCopy;
    unit->DiscMapBytes = expected;
    RcdDpmAttachUnit(unit, RCD_DISC_HAS_DPM(hdr->Version) ?
        (PRCD_DPM_PROFILE)RcdMdsDpmAt(
            (PRCD_DISC_MAP_HEADER)mapCopy, expected) : NULL, NULL);
    mapCopy = NULL;
    unit->CueFileCount = hdr->FileCount;
    for (i = 0; i < hdr->FileCount; i++) {
        unit->CueFileHandles[i] = handles[i];
        handles[i] = 0;
    }
    unit->CcdSubHandle = subHandle;
    unit->CcdSubBytes = subBytes;
    subHandle = 0;
    unit->MountedImageType = RCD_IMAGE_TYPE_CUE_BIN;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    /* Single data-track discs report a validated full lead-out. Mixed-mode
     * discs retain the existing data-volume boundary and audio handling. */
    unit->SectorCount = dataTrack->DiscStartLba + volumeSectors;
    unit->MediaPresent = 1;
    RcdQReset(target);
    RcdQSetMedia(target,
                 hdr->ImageType == RCD_IMAGE_TYPE_CCD,
                 RcdBusHasAnySub(unit));
    RcdWindowInvalidateTarget95(target);
    RcdAudioResetTarget(target);
    unit->UnitAttention = 0; /* D14: insertion UA is armed by RcdAnnounceMountedMedia. */
    unit->LastStatus = STATUS_SUCCESS;

    for (i = 0; i < RCD_MAX_PATH - 1 && hdr->CuePath[i] != 0; i++)
        unit->MountedPath[i] = (WCHAR)(UCHAR)hdr->CuePath[i];
    unit->MountedPath[i] = 0;

    gRcdDiag.MountStage = 39;
    gRcdDiag.MountStatus = (ULONG)STATUS_SUCCESS;
    RcdRememberUnitSense(target, 0, 0, 0);

    ExFreePool(pvd);
    return STATUS_SUCCESS;

Fail:
    if (subHandle != 0)
        (VOID)gRcdFileClose(subHandle);
    if (pvd != NULL)
        ExFreePool(pvd);
    if (mapCopy != NULL)
        ExFreePool(mapCopy);
    for (i = 0; i < hdr->FileCount; i++) {
        if (handles[i] != 0)
            (VOID)gRcdFileClose(handles[i]);
    }
    gRcdDiag.MountStatus = (ULONG)status;
    return status;
}

/* RetroCD 0.75 Win95: the user-mode decoder has already authenticated
 * AES metadata and supplied the bounded group index. The same successful
 * CUE mount admission gate protects this entire operation; existing media
 * remains mounted on any validation, file or pool-allocation failure.
 * Do not perform mount-time I/O from the PDR/IOS SCSI callback. */
static NTSTATUS
RcdMountMdx95(PVOID Buffer, ULONG InputBytes, ULONG Target)
{
    PRCD_MDX_MOUNT packet;
    PRCD_MDX_RUNTIME runtime;
    PRCD_UNIT_STATE unit;
    RCD_MDX_READ_CONTEXT95 io;
    RCD_MDX_U8 *buffers;
    RCD_MDX_U8 front[64];
    PUCHAR pvd;
    ULONG groupCount, allocationBytes, fileBytes, fileHandle;
    ULONG oldHandle, footer, volumeSectors, i;
    NTSTATUS status;
    PRCD_DPM_PROFILE dpmCopy=NULL;
    ULONG dpmOffset;
    int mdxCode;

    if (Buffer == NULL || InputBytes < RCD_MDX_MOUNT_HEAD_BYTES ||
        Target >= RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active ||
        gRcdFileOpen == NULL || gRcdFileRead == NULL ||
        gRcdFileClose == NULL)
        return STATUS_INVALID_DEVICE_STATE;

    packet = (PRCD_MDX_MOUNT)Buffer;
    if (packet->Signature != RCD_MDX_MOUNT_SIGNATURE ||
        packet->Version != RCD_MDX_MOUNT_VERSION ||
        packet->TotalBytes != InputBytes ||
        (packet->TableOffset != 0 &&
         packet->GroupCount > RCD_MDX_MOUNT_MAX_GROUPS))
        return STATUS_INVALID_PARAMETER;

    groupCount = packet->TableOffset ? packet->GroupCount : 0;
    allocationBytes = sizeof(RCD_MDX_RUNTIME) +
                      groupCount * sizeof(RCD_MDX_GROUP) +
                      (groupCount ? 2U * RCD_MDX_GROUP_BUFFER : 0);
    runtime = (PRCD_MDX_RUNTIME)ExAllocatePool(NonPagedPool,
                                               allocationBytes);
    if (runtime == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(runtime,allocationBytes);
    mdxCode = RcdMdxValidateMount(packet,InputBytes,&runtime->Image,
                      groupCount ? runtime->FirstGroup : NULL,groupCount);
    if (mdxCode != RCD_MDX_OK) {
        ExFreePool(runtime);
        return STATUS_INVALID_PARAMETER;
    }
    if (groupCount) {
        buffers = (RCD_MDX_U8 *)(runtime->FirstGroup + groupCount);
        RcdMdxSetBuffers(&runtime->Image,buffers,
                         buffers + RCD_MDX_GROUP_BUFFER);
    }

    fileBytes = 0;
    fileHandle = gRcdFileOpen(packet->AnsiPath,&fileBytes);
    if (fileHandle == 0 || fileBytes != packet->ImageBytes) {
        if (fileHandle)
            (VOID)gRcdFileClose(fileHandle);
        ExFreePool(runtime);
        return STATUS_INVALID_PARAMETER;
    }

    io.Handle = fileHandle;
    io.FileBytes = fileBytes;
    pvd = (PUCHAR)ExAllocatePool(NonPagedPool,RCD_SECTOR_SIZE);
    status = pvd != NULL ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status)) {
        if (!RcdMdxRingRead95(&io,0,front,sizeof(front)) ||
            !RcdMdxHasMagic(front) || front[16] != 2 || front[17] > 1 ||
            front[44] != 255 || front[45] != 255 ||
            front[46] != 255 || front[47] != 255 ||
            front[52] || front[53] || front[54] || front[55])
            status = STATUS_INVALID_PARAMETER;
    }
    if (NT_SUCCESS(status)) {
        footer = (ULONG)front[48] | ((ULONG)front[49] << 8) |
                 ((ULONG)front[50] << 16) | ((ULONG)front[51] << 24);
        if (!footer || footer >= packet->ImageBytes ||
            (packet->TableOffset && packet->TableOffset >= footer) ||
            (!packet->TableOffset &&
             packet->BaseOffset + packet->SectorCount *
                 packet->RawSectorBytes != footer))
            status = STATUS_INVALID_PARAMETER;
    }
    if (NT_SUCCESS(status)) {
        mdxCode = RcdMdxReadSector(&runtime->Image,16,pvd,&io,
                                   RcdMdxRingRead95,RcdMdxInflateRaw);
        if (mdxCode != RCD_MDX_OK || !RcdPvdPrimaryIdValid(pvd) || pvd[6] != 1)
            status = STATUS_INVALID_PARAMETER;
    }
    volumeSectors = 0;
    if (NT_SUCCESS(status)) {
        volumeSectors = RcdPvdVolumeSectors(pvd);
        if (!RcdPvdMinimumVolumeValid(volumeSectors) ||
            volumeSectors > runtime->Image.SectorCount)
            status = STATUS_INVALID_PARAMETER;
    }
    /* DEV10: MDX core uses its validated image length if the final
     * compressed/uncompressed sector is readable. */
    if (NT_SUCCESS(status) && runtime->Image.SectorCount > volumeSectors &&
        RcdMdxReadSector(&runtime->Image,
                         runtime->Image.SectorCount - 1,pvd,&io,
                         RcdMdxRingRead95,RcdMdxInflateRaw) == RCD_MDX_OK)
        volumeSectors = runtime->Image.SectorCount;
    if (pvd != NULL)
        ExFreePool(pvd);
    if (!NT_SUCCESS(status)) {
        (VOID)gRcdFileClose(fileHandle);
        ExFreePool(runtime);
        return status;
    }

    if (packet->Version==RCD_MDX_MOUNT_DPM_VERSION) {
        dpmOffset=RcdMdxMountDpmOffset(packet);
        dpmCopy=RcdDpmProfileCopy((const UCHAR *)packet+dpmOffset,
                    InputBytes-dpmOffset,packet->SectorCount);
        if (!dpmCopy) {
            (VOID)gRcdFileClose(fileHandle);
            ExFreePool(runtime);
            return STATUS_INVALID_PARAMETER;
        }
    }
    unit = &gRcdUnits[Target];
    oldHandle = unit->IsoRingHandle;
    unit->IsoRingHandle = 0;
    if (oldHandle)
        (VOID)gRcdFileClose(oldHandle);
    RcdCloseCueFiles95(unit);
    RcdFreeDiscMap(Target);
    unit->DiscMap = runtime;
    unit->DiscMapBytes = 0; /* not a CUE DiscMap v1 */
    RcdDpmAttachUnit(unit, dpmCopy, dpmCopy);
    unit->IsoRingHandle = fileHandle;
    unit->MountedImageType = RCD_IMAGE_TYPE_MDX;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->SectorCount = volumeSectors;
    unit->MediaPresent = 1;
    RcdQReset(Target);
    RcdQSetMedia(Target,0,RcdBusHasAnySub(unit));
    unit->UnitAttention = 0;
    unit->LastStatus = STATUS_SUCCESS;
    for (i = 0; i < RCD_MAX_PATH-1 && packet->WidePath[i]; ++i)
        unit->MountedPath[i] = (WCHAR)packet->WidePath[i];
    unit->MountedPath[i] = 0;
    RcdWindowInvalidateTarget95(Target);
    RcdAudioResetTarget(Target);
    RcdRememberUnitSense(Target,0,0,0);
    return STATUS_SUCCESS;
}

/* Win95 v3: decode on the existing R0 IFSMgr bridge. Never hold a pointer
 * to the user-supplied packet after this function returns. */
static NTSTATUS
RcdMountMdxMulti95(PVOID Buffer,ULONG InputBytes,ULONG Target)
{
    PRCD_MDX_MULTI_MOUNT packet;
    RCD_MDX_MULTI_RUNTIME *runtime;
    PRCD_UNIT_STATE unit;
    RCD_MDX_READ_CONTEXT95 io;
    RCD_MDX_U8 header[64];
    PUCHAR pvd;
    ULONG fileHandle,fileBytes,footer,volumeSectors,oldHandle,i;
    NTSTATUS status;
    PRCD_DPM_PROFILE dpmCopy=NULL;
    const RCD_MDX_U8 *dpmSuffix;
    RCD_MDX_U32 dpmBytes;
    if (!Buffer || InputBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES ||
        Target>=RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active ||
        !gRcdFileOpen || !gRcdFileRead || !gRcdFileClose)
        return STATUS_INVALID_PARAMETER;
    packet=(PRCD_MDX_MULTI_MOUNT)Buffer;
    runtime=RcdMultiNewRuntime(packet,InputBytes,RcdMdxRingRead95);
    if (!runtime) return STATUS_INVALID_PARAMETER;
    fileBytes=0;
    fileHandle=gRcdFileOpen(packet->AnsiPath,&fileBytes);
    if (!fileHandle || fileBytes!=packet->ImageBytes) {
        if (fileHandle) (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return STATUS_INVALID_PARAMETER;
    }
    io.Handle=fileHandle;
    io.FileBytes=fileBytes;
    pvd=(PUCHAR)ExAllocatePool(NonPagedPool,RCD_SECTOR_SIZE);
    status=pvd ? STATUS_SUCCESS:STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status) &&
        (!RcdMdxRingRead95(&io,0,header,sizeof(header)) ||
         !RcdMdxHasMagic(header) || header[16]!=2 || header[17]>1 ||
         header[44]!=255 || header[45]!=255 ||
         header[46]!=255 || header[47]!=255 ||
         header[52] || header[53] || header[54] || header[55]))
        status=STATUS_INVALID_PARAMETER;
    if (NT_SUCCESS(status)) {
        footer=(ULONG)header[48] | ((ULONG)header[49]<<8) |
               ((ULONG)header[50]<<16) | ((ULONG)header[51]<<24);
        if (footer!=packet->FooterOffset)
            status=STATUS_INVALID_PARAMETER;
        else if(runtime->AudioMap.Disc){
            if(RcdMultiCheckAudio(runtime,&io)!=RCD_MDX_OK)
                status=STATUS_INVALID_PARAMETER;
        }else if(RcdMultiReadData(runtime,16,pvd,&io)!=RCD_MDX_OK ||
            pvd[0]!=1 || pvd[1]!='C' || pvd[2]!='D' ||
            pvd[3]!='0' || pvd[4]!='0' || pvd[5]!='1' || pvd[6]!=1)
            status=STATUS_INVALID_PARAMETER;
    }
    volumeSectors=0;
    if (NT_SUCCESS(status) && runtime->AudioMap.Disc)
        volumeSectors=runtime->Disc->LeadOutLba; /* present audio media */
    else if (NT_SUCCESS(status)) {
        volumeSectors=*((PULONG)(pvd+80));
        if (volumeSectors<17 ||
            volumeSectors>runtime->Disc->Tracks[0].Image.SectorCount)
            status=STATUS_INVALID_PARAMETER;
    }
    /* DEV10: extend only contiguous, entirely data-only multi-track MDX.
     * Retain the established CD-DA and pregap boundaries otherwise. */
    if (NT_SUCCESS(status) && !runtime->AudioMap.Disc) {
        ULONG dataEnd=0;
        for (i=0;i<runtime->Disc->TrackCount;++i) {
            const RCD_MDX_MULTI_TRACK *track=&runtime->Disc->Tracks[i];
            if (track->Audio || track->DiscLba!=dataEnd) break;
            dataEnd+=track->Image.SectorCount;
        }
        if (i==runtime->Disc->TrackCount &&
            dataEnd==runtime->Disc->LeadOutLba &&
            dataEnd>volumeSectors &&
            RcdMultiReadData(runtime,dataEnd-1,pvd,&io)==RCD_MDX_OK)
            volumeSectors=dataEnd;
    }
    if (pvd) ExFreePool(pvd);
    if (!NT_SUCCESS(status)) {
        (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return status;
    }
    dpmSuffix=RcdMdxMultiDpmSuffix(packet,InputBytes,&dpmBytes);
    if (RCD_MDX_MULTI_HAS_DPM(packet->Version)) {
        dpmCopy=RcdDpmProfileCopy(dpmSuffix,dpmBytes,packet->LeadOutLba);
        if (!dpmCopy) {
            (VOID)gRcdFileClose(fileHandle);
            RcdMultiFreeRuntime(runtime);
            return STATUS_INVALID_PARAMETER;
        }
    }
    unit=&gRcdUnits[Target];
    oldHandle=unit->IsoRingHandle;
    unit->IsoRingHandle=0;
    if (oldHandle) (VOID)gRcdFileClose(oldHandle);
    RcdCloseCueFiles95(unit);
    RcdFreeDiscMap(Target);
    unit->DiscMap=runtime;
    unit->DiscMapBytes=0;
    RcdDpmAttachUnit(unit, dpmCopy, dpmCopy);
    unit->IsoRingHandle=fileHandle;
    unit->MountedImageType=RCD_IMAGE_TYPE_MDX_MULTI;
    unit->ReadBlockBytes=RCD_SECTOR_SIZE;
    unit->SectorCount=volumeSectors;
    unit->MediaPresent=1;
    RcdQReset(Target);
    RcdQSetMedia(Target,0,RcdBusHasAnySub(unit));
    unit->UnitAttention=0;
    unit->LastStatus=STATUS_SUCCESS;
    for (i=0;i<RCD_MAX_PATH-1 && packet->WidePath[i];++i)
        unit->MountedPath[i]=(WCHAR)packet->WidePath[i];
    unit->MountedPath[i]=0;
    RcdWindowInvalidateTarget95(Target);
    RcdAudioResetTarget(Target);
    RcdRememberUnitSense(Target,0,0,0);
    return STATUS_SUCCESS;
}

#include "..\GENERAL\BUS_DISC_FREE.H"

#include "..\GENERAL\BUS_DISC_MAP_DIAG.H"

/* A Win95 media eject is committed only after IOS accepts removal.
 * Files stay open across the IOS callback, and pending READ completion
 * is drained without holding the single VMM worker. */
static NTSTATUS
RcdUnmountTarget(ULONG Target)
{
    PRCD_WORK_ITEM item;
    NTSTATUS status;
    ULONG hadMedia;

    if (Target >= RCD_DT_UNIT_COUNT)
        return STATUS_INVALID_PARAMETER;
    if (!RcdBeginMediaQuiesce95(Target))
        return STATUS_DEVICE_BUSY;

    if (!RcdWaitMediaDrain95(Target)) {
        RcdEndMediaUpdate(Target);
        return STATUS_DEVICE_BUSY;
    }

    item = NULL;
    if (gRcdWorkerStarted) {
        item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                              sizeof(RCD_WORK_ITEM));
        if (item == NULL) {
            RcdEndMediaUpdate(Target);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        RtlZeroMemory(item, sizeof(*item));
        item->Type = RcdWorkUnmount;
        item->Target = Target;
    }

    hadMedia = gRcdUnits[Target].MediaPresent;
    if (hadMedia) {
        /* Win95 IOS may decline the media-removed notification even when
         * RCDBUS and the child drive are fully operational. The old Win95
         * UNMOUNT treated the notification as best-effort; rejecting -u
         * here made Win32 report ERROR_NOT_READY (21) and left the image
         * mounted. Quiesce/drain already protects the old backing. */
        (VOID)RcdNotifyMediaChange(Target, 0);
    }

    RcdAudioResetTarget(Target);
    if (!gRcdWorkerStarted) {
        if (gRcdUnits[Target].IsoRingHandle != 0 && gRcdFileClose != NULL) {
            (VOID)gRcdFileClose(gRcdUnits[Target].IsoRingHandle);
            gRcdUnits[Target].IsoRingHandle = 0;
        }
        RcdCloseCueFiles95(&gRcdUnits[Target]);
        gRcdUnits[Target].MountedImageType = 0;
        gRcdUnits[Target].MediaPresent = 0;
        gRcdUnits[Target].SectorCount = 0;
        gRcdUnits[Target].MountedPath[0] = 0;
        RcdFreeDiscMap(Target);
        RcdWindowInvalidateTarget95(Target);
        gRcdUnits[Target].UnitAttention = 0;
        RcdRememberUnitSense(Target, 0x02, 0x3A, 0x00);
        status = STATUS_SUCCESS;
    } else {
        status = RcdSubmitControlWork(item);
        gRcdBusContext.LastBackendStatus = status;
        ExFreePool(item);
    }

    if (NT_SUCCESS(status))
        gRcdPreventRemoval[Target] = 0;
    RcdEndMediaUpdate(Target);
    return status;
}

/* Win95 UNMOUNT already notifies IOS before closing the image.
 * Shared REMOVE must not emit a duplicate removal event. */
#define RCD_UNIT_SAFE_MEDIA_CHANGE95 1
#include "..\GENERAL\BUS_UNITS.H"
#undef RCD_UNIT_SAFE_MEDIA_CHANGE95


static NTSTATUS
RcdStartCompletion(
    PDEVICE_OBJECT DeviceObject,
    PIRP Irp,
    PVOID Context
    )
{
    PKEVENT eventObject;

    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);

    eventObject = (PKEVENT)Context;
    KeSetEvent(eventObject, IO_NO_INCREMENT, FALSE);

    /* Exact DT helper behavior: hold the IRP so the FDO can finish and
       complete START_DEVICE itself after the lower stack has completed. */
    return STATUS_MORE_PROCESSING_REQUIRED;
}


static NTSTATUS
RcdForwardStartSynchronously(
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp
    )
{
    KEVENT eventObject;
    NTSTATUS status;
    NTSTATUS waitStatus;

    KeInitializeEvent(&eventObject, NotificationEvent, FALSE);

    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp,
                           RcdStartCompletion,
                           &eventObject,
                           TRUE,
                           TRUE,
                           TRUE);

    status = IoCallDriver(Ext->LowerDeviceObject, Irp);

    RcdTraceRegDword(L"TraceStartLowerStatus", (ULONG)status);

    if (status == STATUS_PENDING) {
        waitStatus = KeWaitForSingleObject(&eventObject,
                                           Executive,
                                           KernelMode,
                                           FALSE,
                                           NULL);
        if (!NT_SUCCESS(waitStatus)) {
            return waitStatus;
        }
        status = Irp->IoStatus.Status;
    }

    RcdTraceRegDword(L"TraceStartFinalStatus", (ULONG)status);
    return status;
}



static VOID
RcdArmWin95NtKernReenumeration(PDEVICE_OBJECT PhysicalDeviceObject)
{
    PUCHAR ntkernContext;
    ULONG devnode;
    ULONG oldFlag;

    if (PhysicalDeviceObject == NULL) {
        RcdTraceRegDword(L"TraceReenumContext", 0);
        RcdTraceRegDword(L"TraceReenumDevNode", 0);
        RcdTraceRegDword(L"TraceReenumFlagOld", 0xFFFFFFFFUL);
        RcdTraceRegDword(L"TraceReenumFlagNew", 0xFFFFFFFFUL);
        return;
    }

    /*
     * Win95 NTKERN(01)+8080, recovered live from DAEMON Tools 3.47:
     *   context = *(PDO + 0xB0)
     *   devnode = *(context + 0x1C)
     *   *(BYTE *)(context + 0x20) = 1
     *   CONFIGMG_Reenumerate_DevNode(devnode, 0)
     *
     * This probe performs only the internal flag write.  Reenum.exe then
     * performs the ConfigMgr call from user mode so the two halves can be
     * validated without statically importing IoInvalidateDeviceRelations.
     */
    ntkernContext = *(PUCHAR *)((PUCHAR)PhysicalDeviceObject + 0xB0);
    RcdTraceRegDword(L"TraceReenumContext", (ULONG)ntkernContext);

    if (ntkernContext == NULL) {
        RcdTraceRegDword(L"TraceReenumDevNode", 0);
        RcdTraceRegDword(L"TraceReenumFlagOld", 0xFFFFFFFEUL);
        RcdTraceRegDword(L"TraceReenumFlagNew", 0xFFFFFFFEUL);
        return;
    }

    devnode = *(PULONG)(ntkernContext + 0x1C);
    oldFlag = (ULONG)*(PUCHAR)(ntkernContext + 0x20);
    RcdTraceRegDword(L"TraceReenumDevNode", devnode);
    RcdTraceRegDword(L"TraceReenumFlagOld", oldFlag);

    *(volatile UCHAR *)(ntkernContext + 0x20) = 1;
    RcdTraceRegDword(L"TraceReenumFlagNew",
                     (ULONG)*(PUCHAR)(ntkernContext + 0x20));
}

static NTSTATUS
RcdFdoPnp(
    PDEVICE_OBJECT DeviceObject,
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp,
    PIO_STACK_LOCATION IrpSp
    )
{
    NTSTATUS status;

    /* Win95 PnP trace: do not change RCD_DIAG_STATE layout. */
    gRcdDiag.LastAep++;            /* FdoPnpCount */
    gRcdDiag.AepCount = IrpSp->MinorFunction; /* LastFdoPnpMinor */
    RcdTraceRegDword(L"TraceFdoPnp", gRcdDiag.LastAep);
    RcdTraceRegDword(L"TraceLastFdoMinor", gRcdDiag.AepCount);

    switch (IrpSp->MinorFunction) {

    case IRP_MN_START_DEVICE:
        /*
         * DT 3.47 does not merely pass START_DEVICE through.  It copies the
         * stack location, installs a completion routine, calls the lower PDO,
         * waits if STATUS_PENDING, updates its FDO state, then completes the
         * original START IRP itself.
         */
        RcdTraceRegDword(L"TraceStartEnter", 1);
        status = RcdForwardStartSynchronously(Ext, Irp);
        if (NT_SUCCESS(status)) {
            Ext->Started = TRUE;
            RcdTraceRegDword(L"TraceFdoStarted", 1);
            RcdArmWin95NtKernReenumeration(Ext->PhysicalDeviceObject);
        } else {
            Ext->Started = FALSE;
            RcdTraceRegDword(L"TraceFdoStarted", 0);
        }

        Irp->IoStatus.Status = status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return status;

    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (IrpSp->Parameters.QueryDeviceRelations.Type == BusRelations) {
            gRcdDiag.ChildDevNode++; /* BusRelationsCount */
            RcdTraceRegDword(L"TraceBusRelations", gRcdDiag.ChildDevNode);
            status = RcdBuildBusRelations(Ext, Irp);
            if (!NT_SUCCESS(status)) {
                return RcdComplete(Irp, status, 0);
            }

            /*
             * DT 3.47 publishes its DEVICE_RELATIONS and then forwards the
             * same IRP to the lower PDO (IoSkipCurrentIrpStackLocation +
             * IoCallDriver), rather than completing BusRelations in the FDO.
             */
            gRcdDiag.ParentDevNode++; /* BusRelationsReturned */
            RcdTraceRegDword(L"TraceBusReturned", gRcdDiag.ParentDevNode);
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(Ext->LowerDeviceObject, Irp);
        }
        break;

    case IRP_MN_REMOVE_DEVICE:
        IoCopyCurrentIrpStackLocationToNext(Irp);
        status = IoCallDriver(Ext->LowerDeviceObject, Irp);

        IoDetachDevice(Ext->LowerDeviceObject);

        if (gRcdBusContext.FunctionalDeviceObject == DeviceObject) {
            gRcdBusContext.FunctionalDeviceObject = NULL;
        }

        /*
         * 0.5a8d: PnP removal must release every driver-owned object/resource
         * that can keep RCDBUS.SYS resident.  Previously the named control
         * device was deleted only from DriverUnload.  That creates a deadlock:
         * the image cannot unload while \Device\RetroCDDiag still exists, but
         * DriverUnload is where we tried to delete that very device.
         *
         * Do the last-instance/global teardown here, while processing the
         * parent's IRP_MN_REMOVE_DEVICE.  RcdUnload repeats these operations
         * defensively; every helper below is idempotent.
         */
        gRcdAdapterPresent = FALSE;
        gRcdMediaNotify = NULL;
#if !RCD_RELEASE_BUILD
        gRcdPdrTraceSnapshot = NULL;
#endif
        gRcdGetDriveLetter = NULL;
        gRcdDiag.DriverLoaded = 0;

        RcdDeleteControlDevice();
        RcdStopWorker();

        if (gRcdRegistryKey != NULL) {
            ZwClose(gRcdRegistryKey);
            gRcdRegistryKey = NULL;
        }

#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: remove parent FDO=%08lX child=%08lX (global teardown done)\n",
                 (ULONG)DeviceObject,
                 (ULONG)Ext->ChildPdo);
#else
((void)0);
#endif

        IoDeleteDevice(DeviceObject);
        return status;

    default:
        break;
    }

    IoCopyCurrentIrpStackLocationToNext(Irp);
    return IoCallDriver(Ext->LowerDeviceObject, Irp);
}


static NTSTATUS
RcdPdoPnp(
    PDEVICE_OBJECT DeviceObject,
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp,
    PIO_STACK_LOCATION IrpSp
    )
{
    PDEVICE_CAPABILITIES caps;
    PDEVICE_RELATIONS relations;
    PRCD_DEVICE_EXTENSION parentExt;
    ULONG i;

    /* Win95 PnP trace: fixed ABI, existing diagnostic DWORDs only. */
    gRcdDiag.PrivateDword++;       /* PdoPnpCount */
    gRcdDiag.FastIo = IrpSp->MinorFunction; /* LastPdoPnpMinor */
    RcdTraceRegDword(L"TracePdoPnp", gRcdDiag.PrivateDword);
    RcdTraceRegDword(L"TraceLastPdoMinor", gRcdDiag.FastIo);

    switch (IrpSp->MinorFunction) {

    case IRP_MN_START_DEVICE:
        Ext->Started = TRUE;
        gRcdDiag.ChildStarted = 1;
        RcdTraceRegDword(L"TraceChildStarted", 1);
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: child START_DEVICE %08lX\n", (ULONG)DeviceObject);
#else
((void)0);
#endif
        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    case IRP_MN_SURPRISE_REMOVAL:
        Ext->Present = FALSE;
        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    case IRP_MN_REMOVE_DEVICE:
        Ext->Present = FALSE;
        Ext->Started = FALSE;

        parentExt = NULL;
        if (Ext->ParentFdo != NULL) {
            parentExt = (PRCD_DEVICE_EXTENSION)Ext->ParentFdo->DeviceExtension;
        }

        if (parentExt != NULL &&
            parentExt->Signature == RCD_BUS_SIGNATURE &&
            parentExt->Kind == RCD_KIND_FDO &&
            parentExt->ChildPdo == DeviceObject) {
            parentExt->ChildPdo = NULL;
        }

        KeSetEvent(&gRcdChildRemovedEvent, IO_NO_INCREMENT, FALSE);
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: child REMOVE_DEVICE %08lX\n", (ULONG)DeviceObject);
#else
((void)0);
#endif
        RcdComplete(Irp, STATUS_SUCCESS, 0);
        IoDeleteDevice(DeviceObject);
        return STATUS_SUCCESS;

    case IRP_MN_QUERY_ID:
        gRcdDiag.BridgeContext++;  /* PdoQueryIdCount */
        RcdTraceRegDword(L"TraceQueryId", gRcdDiag.BridgeContext);
        switch (IrpSp->Parameters.QueryId.IdType) {
        case BusQueryDeviceID:
#if !RCD_RELEASE_BUILD
            DbgPrint("RCDBUS: child QUERY_ID DeviceID\n");
#else
((void)0);
#endif
            return RcdReturnAllocated(Irp, gRcdDeviceId, sizeof(gRcdDeviceId));

        case BusQueryHardwareIDs:
#if !RCD_RELEASE_BUILD
            DbgPrint("RCDBUS: child QUERY_ID HardwareIDs\n");
#else
((void)0);
#endif
            return RcdReturnAllocated(Irp, gRcdHardwareIds, sizeof(gRcdHardwareIds));

        case BusQueryCompatibleIDs:
            return RcdReturnAllocated(Irp, gRcdCompatibleIds, sizeof(gRcdCompatibleIds));

        case BusQueryInstanceID:
            return RcdReturnAllocated(Irp, gRcdInstanceId, sizeof(gRcdInstanceId));

        default:
            return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
        }

    case IRP_MN_QUERY_DEVICE_TEXT:
        if (IrpSp->Parameters.QueryDeviceText.DeviceTextType ==
            DeviceTextDescription) {
            return RcdReturnAllocated(Irp, gRcdDescription, sizeof(gRcdDescription));
        }

        if (IrpSp->Parameters.QueryDeviceText.DeviceTextType ==
            DeviceTextLocationInformation) {
            return RcdReturnAllocated(Irp, gRcdLocation, sizeof(gRcdLocation));
        }

        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);

    case IRP_MN_QUERY_CAPABILITIES:
        gRcdDiag.Ddb++;            /* PdoQueryCapsCount */
        RcdTraceRegDword(L"TraceQueryCaps", gRcdDiag.Ddb);
        caps = IrpSp->Parameters.DeviceCapabilities.Capabilities;
        if (caps == NULL || caps->Version != 1 ||
            caps->Size < sizeof(DEVICE_CAPABILITIES)) {
            return RcdComplete(Irp, STATUS_UNSUCCESSFUL, 0);
        }

        caps->Removable = FALSE;
        caps->UniqueID = TRUE;
        /* The IOS Bridge is an internal virtual child. Request quiet
         * PnP installation when Windows can select its RcdPrt.inf.
         * This flag alone does not guarantee driver binding or prevent
         * every system dialog; keep the installer/wizard fallback. */
        caps->SilentInstall = TRUE;
        caps->RawDeviceOK = FALSE;
        caps->SurpriseRemovalOK = TRUE;
        caps->Address = 0;
        caps->UINumber = 0;

        for (i = 0; i < PowerSystemMaximum; i++) {
            caps->DeviceState[i] = PowerDeviceD3;
        }
        caps->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        caps->SystemWake = PowerSystemUnspecified;
        caps->DeviceWake = PowerDeviceUnspecified;
        caps->D1Latency = 0;
        caps->D2Latency = 0;
        caps->D3Latency = 0;

        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    case IRP_MN_QUERY_RESOURCES:
    case IRP_MN_QUERY_RESOURCE_REQUIREMENTS:
        /* The bridge probe consumes no hardware resources. */
        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (IrpSp->Parameters.QueryDeviceRelations.Type ==
            TargetDeviceRelation) {

            relations = (PDEVICE_RELATIONS)
                ExAllocatePool(PagedPool, sizeof(DEVICE_RELATIONS));

            if (relations == NULL) {
                return RcdComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
            }

            relations->Count = 1;
            relations->Objects[0] = DeviceObject;
            ObReferenceObject(DeviceObject);

            return RcdComplete(Irp, STATUS_SUCCESS, (ULONG)relations);
        }
        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);

    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        return RcdComplete(Irp, STATUS_SUCCESS, 0);

    default:
        /* PDOs have no lower driver to pass an unsupported PnP IRP to. */
        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
    }
}


static NTSTATUS
RcdDispatch(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PRCD_DEVICE_EXTENSION ext;
    PIO_STACK_LOCATION irpSp;

    ext = (PRCD_DEVICE_EXTENSION)DeviceObject->DeviceExtension;

    if (ext == NULL || ext->Signature != RCD_BUS_SIGNATURE) {
        return RcdComplete(Irp, STATUS_INVALID_DEVICE_STATE, 0);
    }

    irpSp = IoGetCurrentIrpStackLocation(Irp);

    if (ext->Kind == RCD_KIND_CONTROL) {
        if (irpSp->MajorFunction == IRP_MJ_CREATE ||
            irpSp->MajorFunction == IRP_MJ_CLOSE) {
            if (irpSp->MajorFunction == IRP_MJ_CLOSE) {
                KIRQL irq;
                KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
                if (gRcdAudioOwner == irpSp->FileObject) {
                    ULONG target;
                    gRcdAudioOwner = NULL;
                    for (target=0;target<RCD_DT_UNIT_COUNT;target++) {
                        gRcdAudioMailbox[target].AudioStatus = RCD_AUDIO_ST_IDLE;
                        ++gRcdAudioMailbox[target].Sequence;
                        gRcdAudioMailbox[target].Command = RCD_AUDIO_CMD_STOP;
                    }
                }
                KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
            }
            return RcdComplete(Irp, STATUS_SUCCESS, 0);
        }

        if (irpSp->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
            ULONG code;

            code = irpSp->Parameters.DeviceIoControl.IoControlCode;

            if (code == IOCTL_RCD_AUDIO_STATUS) {
                RCD_AUDIO_MESSAGE input;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(input) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(input))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                input=*(PRCD_AUDIO_MESSAGE)Irp->AssociatedIrp.SystemBuffer;
                if (input.Version!=RCD_AUDIO_BRIDGE_VERSION ||
                    input.Target>=RCD_DT_UNIT_COUNT)
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                RcdAudioSnapshot(input.Target,(PRCD_AUDIO_MESSAGE)Irp->AssociatedIrp.SystemBuffer);
                return RcdComplete(Irp, STATUS_SUCCESS, sizeof(input));
            }
            if (code == IOCTL_RCD_AUDIO_REGISTER) {
                KIRQL irq;
                BOOLEAN ok;
                KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
                ok = (gRcdAudioOwner == NULL || gRcdAudioOwner == irpSp->FileObject);
                if (ok) gRcdAudioOwner = irpSp->FileObject;
                KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
                return RcdComplete(Irp, ok ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL, 0);
            }
            if (code == IOCTL_RCD_AUDIO_POLL) {
                RCD_AUDIO_MESSAGE input;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(input) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(input))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                input = *(PRCD_AUDIO_MESSAGE)Irp->AssociatedIrp.SystemBuffer;
                if (gRcdAudioOwner != irpSp->FileObject ||
                    input.Version != RCD_AUDIO_BRIDGE_VERSION ||
                    input.Target >= RCD_DT_UNIT_COUNT)
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                RcdAudioSnapshot(input.Target, (PRCD_AUDIO_MESSAGE)Irp->AssociatedIrp.SystemBuffer);
                return RcdComplete(Irp, STATUS_SUCCESS, sizeof(input));
            }
            if (code == IOCTL_RCD_AUDIO_REPORT) {
                RCD_AUDIO_MESSAGE input;
                KIRQL irq;
                PRCD_AUDIO_MESSAGE m;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(input))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                input = *(PRCD_AUDIO_MESSAGE)Irp->AssociatedIrp.SystemBuffer;
                if (gRcdAudioOwner != irpSp->FileObject ||
                    input.Version != RCD_AUDIO_BRIDGE_VERSION ||
                    input.Target >= RCD_DT_UNIT_COUNT)
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                KeAcquireSpinLock(&gRcdAudioCtlLock, &irq);
                m = &gRcdAudioMailbox[input.Target];
                RcdAudioMessageReport(m,&input);
                KeReleaseSpinLock(&gRcdAudioCtlLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
            }

#if !RCD_RELEASE_BUILD
            if (code == IOCTL_RCD_PDR_LOG) {
                ULONG copied;
                PRCD_PDR_TRACE_SNAPSHOT snapshot;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_PDR_TRACE_LOG))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                snapshot = gRcdPdrTraceSnapshot;
                if (snapshot == NULL || !gRcdAdapterPresent)
                    return RcdComplete(Irp, STATUS_DEVICE_NOT_READY, 0);
                copied = snapshot(Irp->AssociatedIrp.SystemBuffer,
                                  sizeof(RCD_PDR_TRACE_LOG), 0);
                if (copied != sizeof(RCD_PDR_TRACE_LOG))
                    return RcdComplete(Irp, STATUS_UNSUCCESSFUL, 0);
                return RcdComplete(Irp, STATUS_SUCCESS, copied);
            }
            if (code == IOCTL_RCD_PDR_CLEAR) {
                PRCD_PDR_TRACE_SNAPSHOT snapshot;
                snapshot = gRcdPdrTraceSnapshot;
                if (snapshot == NULL || !gRcdAdapterPresent)
                    return RcdComplete(Irp, STATUS_DEVICE_NOT_READY, 0);
                if (snapshot(NULL, 0, 1) != 1)
                    return RcdComplete(Irp, STATUS_UNSUCCESSFUL, 0);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
            }

            /* DEV26: same CPUCLEAR/CPUSTATUS IOCTL ABI as Win98, with a
             * Win95-specific VMM worker profile.  No clock instruction is
             * executed until a Pentium TSC has been verified at CLEAR. */
            if (code == IOCTL_RCD_CPU_STATUS ||
                code == IOCTL_RCD_CPU_CLEAR ||
                code == IOCTL_RCD_CPU_STOP) {
                PRCD_CPU_PROFILE request;
                PRCD_CPU_PROFILE profile;
                ULONG target;
                KIRQL irq;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_CPU_PROFILE))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                if (code == IOCTL_RCD_CPU_STATUS &&
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_CPU_PROFILE))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                request = (PRCD_CPU_PROFILE)Irp->AssociatedIrp.SystemBuffer;
                target = request->Target;
                if (request->Version != RCD_CPU_PROFILE_VERSION ||
                    target >= RCD_DT_UNIT_COUNT ||
                    !gRcdUnits[target].Active)
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                if (code == IOCTL_RCD_CPU_CLEAR) {
                    if (!RcdCpuIsProfiledMap(&gRcdUnits[target]))
                        return RcdComplete(Irp, STATUS_DEVICE_NOT_READY, 0);
                    if (!RcdCpuHasTsc())
                        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
                }
                KeAcquireSpinLock(&gRcdAsyncLock, &irq);
                profile = &gRcdCpuProfiles95[target];
                if (code == IOCTL_RCD_CPU_CLEAR) {
                    RtlZeroMemory(profile, sizeof(*profile));
                    profile->Version = RCD_CPU_PROFILE_VERSION;
                    profile->Target = target;
                    profile->TscSupported = 1;
                    profile->Enabled = 1;
                    profile->ImageType = ((PRCD_DISC_MAP_HEADER)
                        gRcdUnits[target].DiscMap)->ImageType;
                } else if (code == IOCTL_RCD_CPU_STOP) {
                    profile->Enabled = 0;
                } else {
                    RCD_CPU_PROFILE result = *profile;
                    result.Version = RCD_CPU_PROFILE_VERSION;
                    result.Target = target;
                    *request = result;
                }
                KeReleaseSpinLock(&gRcdAsyncLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS,
                    code == IOCTL_RCD_CPU_STATUS ?
                    sizeof(RCD_CPU_PROFILE) : 0);
            }

            /* D10 diagnostic IOCTLs: do not depend on the PDR trace bridge. */
            if (code == IOCTL_RCD_CCD_PERF_STATUS ||
                code == IOCTL_RCD_CCD_PERF_CLEAR ||
                code == IOCTL_RCD_CCD_PERF_STOP) {
                PRCD_CCD_PROFILE request;
                PRCD_CCD_PROFILE profile;
                KIRQL irq;
                ULONG target;
                ULONG i;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_CCD_PROFILE))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                if (code == IOCTL_RCD_CCD_PERF_STATUS &&
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_CCD_PROFILE))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                request = (PRCD_CCD_PROFILE)Irp->AssociatedIrp.SystemBuffer;
                target = request->Target;
                if (request->Version != RCD_CCD_PROFILE_VERSION ||
                    target >= RCD_DT_UNIT_COUNT ||
                    !gRcdUnits[target].Active)
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                if (code == IOCTL_RCD_CCD_PERF_CLEAR &&
                    !RcdIsMountedCcd(&gRcdUnits[target]))
                    return RcdComplete(Irp, STATUS_DEVICE_NOT_READY, 0);
                KeAcquireSpinLock(&gRcdAsyncLock, &irq);
                profile = &gRcdCcdProfiles[target];
                if (code == IOCTL_RCD_CCD_PERF_CLEAR) {
                    RtlZeroMemory(profile, sizeof(*profile));
                    profile->Version = RCD_CCD_PROFILE_VERSION;
                    profile->Target = target;
                    profile->Enabled = 1;
                    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i)
                        if (gRcdReadWindows[i].Target == target)
                            gRcdReadWindows[i].ProfileTracked = 0;
                } else if (code == IOCTL_RCD_CCD_PERF_STOP) {
                    profile->ResidentUnused = 0;
                    for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i) {
                        PRCD_READ_WINDOW slot = &gRcdReadWindows[i];
                        if (slot->Ready && slot->ProfileTracked &&
                            slot->Target == target &&
                            slot->MediaEpoch == gRcdReadMediaEpoch[target])
                            profile->ResidentUnused += slot->Blocks -
                                RcdCcdProfileCountUsed(slot->ProfileUsedMask);
                        if (slot->Target == target)
                            slot->ProfileTracked = 0;
                    }
                    profile->Enabled = 0;
                } else {
                    RCD_CCD_PROFILE result = *profile;
                    result.Version = RCD_CCD_PROFILE_VERSION;
                    result.Target = target;
                    result.CcdMounted =
                        RcdIsMountedCcd(&gRcdUnits[target]) ? 1 : 0;
                    if (result.Enabled) {
                        result.ResidentUnused = 0;
                        for (i = 0; i < RCD_WINDOW_SLOT_COUNT; ++i) {
                            PRCD_READ_WINDOW slot = &gRcdReadWindows[i];
                            if (slot->Ready && slot->ProfileTracked &&
                                slot->Target == target &&
                                slot->MediaEpoch == gRcdReadMediaEpoch[target])
                                result.ResidentUnused += slot->Blocks -
                                    RcdCcdProfileCountUsed(slot->ProfileUsedMask);
                        }
                    }
                    *request = result;
                }
                KeReleaseSpinLock(&gRcdAsyncLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS,
                    code == IOCTL_RCD_CCD_PERF_STATUS ?
                    sizeof(RCD_CCD_PROFILE) : 0);
            }
            if (code == IOCTL_RCD_Q_STATUS) {
                PRCD_Q_STATUS query;
                ULONG target;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength <
                         sizeof(RCD_Q_STATUS) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                         sizeof(RCD_Q_STATUS))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                query = (PRCD_Q_STATUS)Irp->AssociatedIrp.SystemBuffer;
                target = query->Target;
                if (target >= RCD_DT_UNIT_COUNT || !gRcdUnits[target].Active)
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);
                RcdQSnapshot(target, query);
                return RcdComplete(Irp, STATUS_SUCCESS, sizeof(*query));
            }
            if (code == IOCTL_RCD_Q_CLEAR) {
                PRCD_Q_STATUS request;
                ULONG target;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength <
                         sizeof(RCD_Q_STATUS))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                request = (PRCD_Q_STATUS)Irp->AssociatedIrp.SystemBuffer;
                target = request->Target;
                if (target >= RCD_DT_UNIT_COUNT || !gRcdUnits[target].Active)
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);
                RcdQReset(target);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
            }
            if (code == IOCTL_RCD_SUB_TRACE_LOG) {
                KIRQL oldIrql;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                         sizeof(RCD_SUB_TRACE_LOG))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                KeAcquireSpinLock(&gRcdSubTraceLock, &oldIrql);
                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer,
                              &gRcdSubTrace, sizeof(gRcdSubTrace));
                KeReleaseSpinLock(&gRcdSubTraceLock, oldIrql);
                return RcdComplete(Irp, STATUS_SUCCESS, sizeof(RCD_SUB_TRACE_LOG));
            }
            if (code == IOCTL_RCD_SUB_TRACE_CLEAR) {
                KIRQL oldIrql;
                KeAcquireSpinLock(&gRcdSubTraceLock, &oldIrql);
                RtlZeroMemory(&gRcdSubTrace, sizeof(gRcdSubTrace));
                gRcdSubTrace.Version = RCD_SUB_TRACE_VERSION;
                gRcdSubLastLba = 0;
                gRcdSubLastSequence = 0;
                gRcdSubLastCommand = 0;
                gRcdSubLastAudioStatus = 0;
                gRcdSubLastStatus = 0xFF;
                gRcdSubLastTrack = 0xFF;
                gRcdSubLastRequestKind = 0xFF;
                KeReleaseSpinLock(&gRcdSubTraceLock, oldIrql);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
            }

            if (code == IOCTL_RCD_AUDIO_LOG) {
                KIRQL oldIrql;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                         sizeof(RCD_AUDIO_CDB_LOG))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);

                KeAcquireSpinLock(&gRcdAudioLogLock, &oldIrql);
                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer,
                              &gRcdAudioLog,
                              sizeof(gRcdAudioLog));
                KeReleaseSpinLock(&gRcdAudioLogLock, oldIrql);
                return RcdComplete(Irp, STATUS_SUCCESS,
                                   sizeof(RCD_AUDIO_CDB_LOG));
            }

            if (code == IOCTL_RCD_AUDIO_CLEAR) {
                KIRQL oldIrql;
                KeAcquireSpinLock(&gRcdAudioLogLock, &oldIrql);
                RtlZeroMemory(&gRcdAudioLog, sizeof(gRcdAudioLog));
                gRcdAudioLog.Version = RCD_AUDIO_LOG_VERSION;
                KeReleaseSpinLock(&gRcdAudioLogLock, oldIrql);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
            }

#endif /* no diagnostic IOCTL in retail */
            if (code == IOCTL_RCD_GET_DIAG) {
                if (irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_DIAG_STATE) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }

                gRcdDiag.PingCount = gRcdBusContext.PingCount;
                gRcdDiag.SnapshotCount = gRcdBusContext.SrbValidCount;
                gRcdDiag.RequestedVersion = gRcdBusContext.SeenOpcodeMask;
                gRcdDiag.ParentStatus = gRcdBusContext.LastIrql;
                gRcdDiag.ParentProblem = (ULONG)gRcdBusContext.LastBackendStatus;
                gRcdDiag.LastIspResult = gRcdBusContext.LastSrb;

                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer,
                              &gRcdDiag,
                              sizeof(gRcdDiag));
                return RcdComplete(Irp,
                                   STATUS_SUCCESS,
                                   sizeof(RCD_DIAG_STATE));
            }

            if (code == IOCTL_RCD_MOUNT_ISO) {
                PRCD_MOUNT_REQUEST request;
                NTSTATUS status;
                ULONG target;
                ULONG wasPresent;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_MOUNT_REQUEST) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }

                request = (PRCD_MOUNT_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(request->Target);
                if (target == RCD_TARGET_DEFAULT) {
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);
                }

                request->Path[RCD_MAX_PATH - 1] = 0;
                if (request->Path[0] == 0) {
                    return RcdComplete(Irp, STATUS_INVALID_PARAMETER, 0);
                }

                if (!RcdBeginMediaUpdate(target))
                    return RcdComplete(Irp, STATUS_DEVICE_BUSY, 0);
                wasPresent = gRcdUnits[target].MediaPresent;
                status = RcdStartWorker();
                if (NT_SUCCESS(status))
                    status = RcdMountUserFile(request, target);
                RcdEndMediaUpdate(target);
                gRcdBusContext.LastBackendStatus = status;

                if (NT_SUCCESS(status)) {
                    RcdAnnounceMountedMedia(target, wasPresent);
                }
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_MOUNT_DISC_MAP) {
                NTSTATUS status;
                ULONG inputBytes;
                ULONG target;
                ULONG wasPresent;
                PRCD_DISC_MAP_HEADER hdr;

                inputBytes = irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    inputBytes < sizeof(RCD_DISC_MAP_HEADER))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);

                hdr = (PRCD_DISC_MAP_HEADER)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(hdr->Target);
                if (target == RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);

                gRcdDiag.MountStage = 30;
                if (!RcdBeginMediaUpdate(target))
                    return RcdComplete(Irp, STATUS_DEVICE_BUSY, 0);
                wasPresent = gRcdUnits[target].MediaPresent;
                status = RcdStartWorker();
                if (NT_SUCCESS(status))
                    status = RcdMountDiscMap95(Irp->AssociatedIrp.SystemBuffer,
                                               inputBytes);
                RcdEndMediaUpdate(target);
                gRcdBusContext.LastBackendStatus = status;
                if (NT_SUCCESS(status)) {
                    RcdAnnounceMountedMedia(target, wasPresent);
                }
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_MOUNT_MDX) {
                PRCD_MDX_MOUNT packet;
                NTSTATUS status;
                ULONG inputBytes;
                ULONG target;
                ULONG wasPresent;

                inputBytes = irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    inputBytes < RCD_MDX_MOUNT_HEAD_BYTES)
                    return RcdComplete(Irp,STATUS_BUFFER_TOO_SMALL,0);
                packet = (PRCD_MDX_MOUNT)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(packet->Target);
                if (target == RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp,STATUS_NO_SUCH_DEVICE,0);
                if (!RcdBeginMediaUpdate(target))
                    return RcdComplete(Irp,STATUS_DEVICE_BUSY,0);
                wasPresent = gRcdUnits[target].MediaPresent;
                status = RcdStartWorker();
                if (NT_SUCCESS(status))
                    status = RcdMountMdx95(packet,inputBytes,target);
                RcdEndMediaUpdate(target);
                gRcdBusContext.LastBackendStatus = status;
                if (NT_SUCCESS(status))
                    RcdAnnounceMountedMedia(target,wasPresent);
                return RcdComplete(Irp,status,0);
            }

            if (code == IOCTL_RCD_MOUNT_MDX_MULTI) {
                PRCD_MDX_MULTI_MOUNT packet;
                NTSTATUS status;
                ULONG inputBytes,target,wasPresent;
                inputBytes=irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (!Irp->AssociatedIrp.SystemBuffer ||
                    inputBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES)
                    return RcdComplete(Irp,STATUS_BUFFER_TOO_SMALL,0);
                packet=(PRCD_MDX_MULTI_MOUNT)Irp->AssociatedIrp.SystemBuffer;
                target=RcdResolveTarget(packet->Target);
                if (target==RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp,STATUS_NO_SUCH_DEVICE,0);
                if (!RcdBeginMediaUpdate(target))
                    return RcdComplete(Irp,STATUS_DEVICE_BUSY,0);
                wasPresent = gRcdUnits[target].MediaPresent;
                status=RcdStartWorker();
                if (NT_SUCCESS(status))
                    status=RcdMountMdxMulti95(packet,inputBytes,target);
                RcdEndMediaUpdate(target);
                gRcdBusContext.LastBackendStatus=status;
                if (NT_SUCCESS(status))
                    RcdAnnounceMountedMedia(target,wasPresent);
                return RcdComplete(Irp,status,0);
            }

            if (code == IOCTL_RCD_GET_DISC_MAP) {
                PRCD_DISC_MAP_QUERY query;
                PRCD_DISC_MAP_DIAG diag;
                NTSTATUS status;
                ULONG target;

                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    irpSp->Parameters.DeviceIoControl.InputBufferLength < sizeof(RCD_DISC_MAP_QUERY) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength < sizeof(RCD_DISC_MAP_DIAG))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);

                query = (PRCD_DISC_MAP_QUERY)Irp->AssociatedIrp.SystemBuffer;
                target = query->Target;
                diag = (PRCD_DISC_MAP_DIAG)Irp->AssociatedIrp.SystemBuffer;
                status = RcdGetDiscMapDiag(target, diag);
                return RcdComplete(Irp,
                                   status,
                                   NT_SUCCESS(status) ? sizeof(RCD_DISC_MAP_DIAG) : 0);
            }

            if (code == IOCTL_RCD_UNMOUNT) {
                PRCD_DRIVE_REQUEST request;
                NTSTATUS status;
                ULONG target;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_DRIVE_REQUEST) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }

                request = (PRCD_DRIVE_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(request->Target);
                if (target == RCD_TARGET_DEFAULT) {
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);
                }

                status = RcdUnmountTarget(target);
                gRcdBusContext.LastBackendStatus = status;
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_DRIVE_ADD) {
                PRCD_DRIVE_REQUEST request;
                NTSTATUS status;
                ULONG target;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_DRIVE_REQUEST) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }
                request = (PRCD_DRIVE_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                status = RcdAddUnit(request->Letter, &target);
                request->Target = target;
                gRcdBusContext.LastBackendStatus = status;
                return RcdComplete(Irp, status,
                                   NT_SUCCESS(status) ? sizeof(RCD_DRIVE_REQUEST) : 0);
            }

            if (code == IOCTL_RCD_DRIVE_REMOVE) {
                PRCD_DRIVE_REQUEST request;
                NTSTATUS status;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_DRIVE_REQUEST) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }
                request = (PRCD_DRIVE_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                status = RcdRemoveUnit(request->Target);
                gRcdBusContext.LastBackendStatus = status;
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_PREPARE_UNINSTALL) {
                NTSTATUS status;

                status = RcdPrepareUninstall();
                gRcdBusContext.LastBackendStatus = status;
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_REFRESH_FINISH) {
                NTSTATUS status;

                status = RcdFinishAdapterRefresh();
                gRcdBusContext.LastBackendStatus = status;
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_UNIT_TABLE) {
                PRCD_UNIT_TABLE table;
                PRCD_UNIT_INFO info;
                ULONG i;
                ULONG j;

                RcdSyncCurrentLetters();

                if (irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_UNIT_TABLE) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }

                table = (PRCD_UNIT_TABLE)Irp->AssociatedIrp.SystemBuffer;
                RtlZeroMemory(table, sizeof(*table));
                table->Version = RCD_DIAG_VERSION;
                table->ActiveUnits = gRcdActiveUnitCount;

                for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
                    info = &table->Units[i];
                    info->Target = i;
                    info->Active = gRcdUnits[i].Active;
                    info->DesiredLetter = gRcdUnits[i].DesiredLetter;
                    info->ActualLetter = RcdGetActualLetter(i);
                    info->Present = gRcdUnits[i].MediaPresent;
                    info->SectorCount = gRcdUnits[i].SectorCount;
                    info->ReadCount = gRcdUnits[i].ReadCount;
                    info->LastLba = gRcdUnits[i].LastLba;
                    info->LastBlocks = gRcdUnits[i].LastBlocks;
                    info->LastStatus = gRcdUnits[i].LastStatus;
                    info->LastOpcode = gRcdUnits[i].LastOpcode;
                    info->LastIrql = gRcdUnits[i].LastIrql;
                    for (j = 0; j < RCD_MAX_PATH - 1; j++) {
                        info->Path[j] = gRcdUnits[i].MountedPath[j];
                        if (gRcdUnits[i].MountedPath[j] == 0) break;
                    }
                    info->Path[RCD_MAX_PATH - 1] = 0;
                }

                return RcdComplete(Irp, STATUS_SUCCESS, sizeof(RCD_UNIT_TABLE));
            }

            return RcdComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        }

        return RcdComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }

    if (ext->Kind == RCD_KIND_PDO) {
        if (irpSp->MajorFunction == IRP_MJ_PNP) {
            return RcdPdoPnp(DeviceObject, ext, Irp, irpSp);
        }

        if (irpSp->MajorFunction == IRP_MJ_POWER) {
            /* Win95 load probe: no PoStartNextPowerIrp import. */
            return RcdComplete(Irp, STATUS_SUCCESS, 0);
        }

        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
    }

    if (ext->Kind != RCD_KIND_FDO || ext->LowerDeviceObject == NULL) {
        return RcdComplete(Irp, STATUS_INVALID_DEVICE_STATE, 0);
    }

    if (irpSp->MajorFunction == IRP_MJ_POWER) {
        /* Win95 load probe: forward through IoCallDriver, no Po* imports. */
        IoCopyCurrentIrpStackLocationToNext(Irp);
        return IoCallDriver(ext->LowerDeviceObject, Irp);
    }

    if (irpSp->MajorFunction == IRP_MJ_PNP) {
        return RcdFdoPnp(DeviceObject, ext, Irp, irpSp);
    }

    IoCopyCurrentIrpStackLocationToNext(Irp);
    return IoCallDriver(ext->LowerDeviceObject, Irp);
}


static VOID
RcdUnload(PDRIVER_OBJECT DriverObject)
{
    ULONG i;
    UNREFERENCED_PARAMETER(DriverObject);
    /* Stop the file workers before the defensive fallback cleanup. */
    RcdDeleteControlDevice();
    RcdStopWorker();
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdUnits[i].IsoRingHandle != 0 && gRcdFileClose != NULL) {
            (VOID)gRcdFileClose(gRcdUnits[i].IsoRingHandle);
            gRcdUnits[i].IsoRingHandle = 0;
        }
        RcdCloseCueFiles95(&gRcdUnits[i]);
        RcdFreeDiscMap(i);
    }
    if (gRcdRegistryKey != NULL) {
        ZwClose(gRcdRegistryKey);
        gRcdRegistryKey = NULL;
    }
#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 Unload\n");
#else
((void)0);
#endif
}

/* The 98DDK Win95 checked build must not import CRT memcpy/memset.
 * Existing RcdMemCopy uses 386/486-safe REP MOVSD; only MDX's RLE fill
 * needs a local byte-valued memset. Keep substitutions scoped to the
 * MDX implementation at the end of this one-object SOURCES build. */
static void *RcdMdxMemSet95(void *Destination, int Value, size_t Bytes)
{
    unsigned char *p = (unsigned char *)Destination;
    size_t i;
    for (i = 0; i < Bytes; ++i)
        p[i] = (unsigned char)Value;
    return Destination;
}

#define memcpy RcdMemCopy
#define memset RcdMdxMemSet95
#include "..\FORMATS\MDX\IMAGE.C"
#include "..\FORMATS\MDX\MOUNT_PACKET.C"
#include "..\FORMATS\MDX\INFLATE.C"
#include "..\FORMATS\MDX\MULTITRACK.C"
#include "..\FORMATS\MDX\MULTITRACK_MOUNT.C"
#include "..\FORMATS\MDX\MULTITRACK_RUNTIME.C"
#include "..\THIRD_PARTY\PUFF.C"
#undef memset
#undef memcpy
