/*
 * RetroCD Win98/ME WDM virtual CD-ROM backend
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
#define RCD_GD3_BUS98 1
#include "..\\GENERAL\\BUS_SHARED_CONSTANTS.H"
#include <wdm.h>
#include <string.h>
#include "..\RCDDISC.H"
#include "..\GENERAL\DPM_PROFILE.H"
#include "..\FORMATS\MDS\DPM_MAP.H"
#include "..\FORMATS\CCD\FULL_TOC.H"
#include "..\FORMATS\CCD\MODE_SENSE_2A.H"
#if !RCD_RELEASE_BUILD
#include "..\DIAG\READ_TRACE.H"
#endif
#include "..\SECTOR\SUBCHANNEL.H"
#include "..\FORMATS\NRG\TRACK_BYTE_OFFSETS.H"
#include "..\GENERAL\BUS_DISC_MAP_VALIDATE.H"
#include "..\GENERAL\BUS_PVD_VALIDATE.H"
#if !RCD_RELEASE_BUILD
#include "..\DIAG\PDR_TRACE.H"
#endif
#include "..\FORMATS\MDX\MOUNT_PACKET.H"
#include "..\FORMATS\MDX\INFLATE.H"
#include "..\FORMATS\MDX\MULTITRACK_RUNTIME.H"
#include "..\SECTOR\READ_CD_MSF.H"




#include "..\GENERAL\RCD_CONTROL_CODES.H"




#define RCD_R0_PAGE_BYTES       4096UL
/* 0.71a Win98: four bounded, nonpaged 64-sector read-ahead windows.
 * The existing deferred IOS path is unchanged; each IFS read remains
 * strictly 4K-aligned, as validated by the D68 page-I/O test. */
#define RCD_98_WINDOW_COUNT     4UL
#define RCD_98_WINDOW_BLOCKS    64UL
/* DEV16 controlled A/B: DEV15 cooked reads check EDC only. Allow twice
 * the previous CCD read-ahead while retaining its bounded window and
 * valid-prefix publishing contract. Restore 16UL for a control build. */
#define RCD_98_CCD_PREFETCH_BLOCKS 32UL
/* Compressed MDX groups contain at most 16 cooked data sectors. Prefetch
 * only one small group, keeping first-read latency bounded on a 486. */
#define RCD_98_MDX_PREFETCH_BLOCKS 16UL
/* D27: Win98 CUE READ uses the Win95-tested PDR/IFSMgr callbacks.
 * ISO stays on the existing ZwReadFile system-worker path. */
/* D26: cap a single raw BIN read at 16 * 2352 = 37,632 bytes. */
#define RCD_CUE_RAW_MAX_FRAME   2448UL


#ifndef THREAD_ALL_ACCESS
#define THREAD_ALL_ACCESS       0x001F03FFUL
#endif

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
/* D27: exact callback ABI exposed by the unchanged RCDPRT.PDR (+10/+14/+18).
 * R0_OPENCREATFILE returns a global, NOT a Zw handle; never ZwClose it. */
typedef ULONG (NTAPI *PRCD_FILE_OPEN)(PCSTR Path, PULONG SizeOut);
typedef ULONG (NTAPI *PRCD_FILE_READ)(ULONG Handle, PVOID Buffer,
                                     ULONG Length, ULONG Offset,
                                     PULONG BytesRead);
typedef ULONG (NTAPI *PRCD_FILE_CLOSE)(ULONG Handle);
/* D34: original DT PDR callbacks (+28 reset, +2C notify) take the same
 * two-argument BusContext/SRB calling convention (stdcall / ret 8). */
typedef VOID (NTAPI *PRCD_PDR_ASYNC_COUNT)(PVOID Context, PVOID Srb);
/* Optional historical diagnostic callback; matched PDR publishes zero. */
#if !RCD_RELEASE_BUILD
typedef ULONG (NTAPI *PRCD_PDR_TRACE_SNAPSHOT)(PVOID Buffer, ULONG Capacity, ULONG Clear);
#endif
typedef ULONG (NTAPI *PRCD_GET_TARGET_CONFIG)(ULONG Target);
typedef ULONG (NTAPI *PRCD_REMOVE_TARGET)(ULONG Target, ULONG Letter, ULONG Start);

typedef struct _RCD_DT_INTERFACE {
    ULONG InFlags;              /* +00, PDR supplies 1 */
    ULONG UnitCount;            /* +04, PDR supplies 8 */
    PVOID PdrCallback08;        /* +08 */
    PVOID PdrCallback0C;        /* +0C */
    PVOID PdrCallback10;        /* +10 */
    PVOID Reserved14;           /* +14 */
    PVOID Reserved18;           /* +18 */
    PVOID ScsiDispatch;         /* +1C backend SCSI dispatcher */
    PVOID Callback20;           /* +20 DT-style Bus completion check */
    PVOID Callback24;           /* +24 RetroCD drive-letter extension */
    PVOID Reserved28;           /* +28 PDR reset completion counter */
    PVOID Reserved2C;           /* +2C PDR notify completion readiness */
    PVOID Reserved30;           /* +30 Bus IOS-completion ACK extension */
    PVOID Callback34;           /* +34 reserved in matched PDR */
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
} RCD_MOUNT_REQUEST, *PRCD_MOUNT_REQUEST;

#include "..\GENERAL\RCD_UNIT_ABI.H"

typedef struct _RCD_UNIT_STATE {
    volatile ULONG Active;
    ULONG DesiredLetter;
    HANDLE IsoHandle;
    /* D68 Win98: global IFSMgr handle for the data path.  IsoHandle is
     * retained for mount-time validation and existing control semantics. */
    ULONG IsoR0Handle;
    ULONG IsoR0Size;
    volatile ULONG MediaPresent;
    volatile ULONG SectorCount;
    /* Legacy MODE SELECT block descriptor: per-unit logical READ(10/12)
     * transfer length; never alters the backing image's sector geometry. */
    volatile ULONG ReadBlockBytes;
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
    ULONG SenseInformationLba;
    BOOLEAN SenseInformationValid;
    WCHAR MountedPath[RCD_MAX_PATH];
    ULONG MountedImageType;
    ULONG CueFileCount;
    HANDLE CueFileHandles[RCD_DISC_MAP_MAX_FILES];
    /* D27: independent global IFSMgr handles for CUE filesystem READ only. */
    ULONG CueR0Handles[RCD_DISC_MAP_MAX_FILES];
    ULONG CcdSubHandle;  /* optional global IFSMgr .sub handle */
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

/* Allocation is owned by Unit->DiscMap, just like the CUE descriptor.
 * For uncompressed MDX only the image header is allocated. Compressed
 * images append indexed groups and two 32-KiB buffers in one allocation.
 * All fields are initialized at MOUNT and accessed under the unit file gate. */
#include "..\GENERAL\BUS_MDX_RUNTIME.H"

#include "..\GENERAL\BUS_PERSIST_CONFIG.H"

typedef enum _RCD_WORK_TYPE {
    RcdWorkMount = 1,
    RcdWorkUnmount = 2,
    RcdWorkRead = 3,
    RcdWorkMountDisc = 4,
    RcdWorkScsiEject = 5,
    RcdWorkAsyncImageRead = 6,
    RcdWorkAsyncScsiResume = 7,
    RcdWorkStop = 8,
    RcdWorkMountMdx = 9,
    RcdWorkMountMdxMulti = 10
} RCD_WORK_TYPE;

/* DT347's shutdown request is a tiny stack-owned item in the SAME work
 * queue.  Link and Type deliberately match the first fields of
 * RCD_WORK_ITEM; the worker never reads any other field or frees it. */
#include "..\GENERAL\BUS_STOP_ITEM.H"

/* Worker-private page: R0_MM_READ_WRITE and R0_NO_CACHE read only into a
 * 4K-aligned bounce buffer.  A single cache spans CUE payload boundaries. */
typedef struct _RCD_R0_PAGE_CACHE {
    PUCHAR Allocation;
    PUCHAR Page;
    /* DEV2: one worker-private raw frame, allocated only for cooked reads
     * backed by actual 2352/2448-byte CD sectors. Never shared across IOS. */
    PUCHAR RawFrame;
    ULONG FileHandle;
    ULONG PageOffset;
    ULONG ValidBytes;
    BOOLEAN HasPage;
    /* DEV17: only the deferred CCD worker requests page-I/O statistics. */
    BOOLEAN ProfileCcd;
    ULONG ProfileTarget;
    /* DEV18: optional 32-KiB CCD cooked transport, independent from the
     * unchanged D68 4-KiB page and raw-sector integrity scratch. */
    PUCHAR CcdBatchAllocation;
    PUCHAR CcdBatchPage;
    ULONG CcdBatchHandle;
    ULONG CcdBatchOffset;
    ULONG CcdBatchValidBytes;
    BOOLEAN CcdBatchHasPage;
    BOOLEAN CcdBatchAllowed;
    BOOLEAN CcdBatchDisabled;
    /* DEV20: common Win98 cooked-file batch. Legacy CcdBatch* field names
     * remain private to the work item for a minimal DEV19-compatible diff. */
    ULONG CcdBatchReadBytes;
    BOOLEAN CcdPlanActive;
    ULONG CcdPlanLastLba;
    PRCD_DISC_TRACK_DESC CcdPlanTrack;
    ULONG CcdPlanEndByte;
    /* DEV18 CPU BASELINE: worker-private accumulators, no per-page locks. */
    BOOLEAN CpuProfileActive;
    ULONG CpuFileCalls;
    ULONG CpuDecodedFrames;
    ULONGLONG CpuFileCycles;
    /* DEV24: worker-private only. Published once per completed work item;
     * never add a lock or global counter update to a sector read. */
    ULONG CpuEdcCalls;
    ULONGLONG CpuEdcCycles;
    ULONG CpuCopyCalls;
    ULONG CpuCopyBytes;
    ULONGLONG CpuCopyCycles;
    ULONG CpuTrackLookups;
    ULONGLONG CpuTrackCycles;
    ULONG CpuWindowHits;
    ULONG CpuWindowMisses;
    ULONG CpuWindowFills;
    ULONG CpuBatchHits;
    ULONG CpuBatchFills;
    ULONG CpuBatchReadBytes;
    ULONG CpuFallbackReads;
} RCD_R0_PAGE_CACHE, *PRCD_R0_PAGE_CACHE;

typedef struct _RCD_MDX_READ_CONTEXT {
    ULONG Handle;
    ULONG FileBytes;
    PRCD_R0_PAGE_CACHE PageCache;
} RCD_MDX_READ_CONTEXT, *PRCD_MDX_READ_CONTEXT;

/* Each slot is published only after the deferred worker has filled it.
 * A short spinlock protects hits and slot selection; file I/O, allocation
 * and media replacement are never performed with that spinlock held. */
typedef struct _RCD_98_READ_WINDOW {
    PUCHAR Allocation; /* pool pointer; Data may be 4-KiB aligned inside */
    PUCHAR Data;
    ULONG CapacityBlocks;
    ULONG Target;
    ULONG StartLba;
    ULONG Blocks;
    ULONG LastUse;
    BOOLEAN Ready;
    BOOLEAN Filling;
    BOOLEAN ProfileTracked;
    ULONG ProfileUsedMask; /* 32 CCD sectors maximum; index 0 is used on fill. */
} RCD_98_READ_WINDOW, *PRCD_98_READ_WINDOW;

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
    WCHAR Path[RCD_MAX_PATH];
    PVOID DiscMapBuffer;
    ULONG DiscMapBytes;
    /* D33: owned, nonpaged buffer; Worker must not touch the pending SRB. */
    PUCHAR AsyncBuffer;
    ULONG AsyncBytes;
    ULONG ReadBlockBytes; /* captured for worker before SCSI dispatch returns */
    volatile LONG AsyncReady;
    struct _RCD_WORK_ITEM *AsyncOwner;
    UCHAR AsyncSubQuery; /* only the loader uses the optional .sub path */
    ULONG FailureLba; /* actual failed sector, not the CDB starting LBA */
    BOOLEAN FailureLbaValid;
    ULONG TraceSequence; /* DEV25 diagnostic ID, never an SRB/IOP pointer */
    ULONG DpmBeginMs; /* timestamp for DPM-timed reads */
    BOOLEAN DpmTimingRead; /* per-read decision recorded before cache gate */
    BOOLEAN MountReplace, MountReady, MountAbort;
    KEVENT MountReadyEvent, MountCommitEvent;
} RCD_WORK_ITEM, *PRCD_WORK_ITEM;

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
} RCD_DIAG_STATE, *PRCD_DIAG_STATE;

#include "..\GENERAL\BUS_DEVICE_EXTENSION.H"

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
/* dev5 diagnostic probe is off by default; no SRB/IOP survives callback. */
static KSPIN_LOCK gRcdScsiProbeLock;
static RCD_SCSI_PROBE gRcdScsiProbe;
/* DEV25 read-only SCSI sequence trace; armed with the existing SCICLEAR. */
static KSPIN_LOCK gRcdReadTraceLock;
static RCD_READ_TRACE gRcdReadTrace;
/* D10 independent sampled READ SUB-CHANNEL ring and filter state. */
static KSPIN_LOCK gRcdSubTraceLock;
static RCD_SUB_TRACE_LOG gRcdSubTrace;
static ULONG gRcdSubLastLba;
static ULONG gRcdSubLastSequence;
static ULONG gRcdSubLastCommand;
static ULONG gRcdSubLastAudioStatus;
static UCHAR gRcdSubLastStatus;
static UCHAR gRcdSubLastTrack;
static UCHAR gRcdSubLastRequestKind;
#endif /* diagnostic rings excluded from release */

static RCD_DIAG_STATE gRcdDiag;
static PRCD_MEDIA_NOTIFY gRcdMediaNotify;
#if !RCD_RELEASE_BUILD
static PRCD_PDR_TRACE_SNAPSHOT gRcdPdrTraceSnapshot;
#endif
static PRCD_GET_DRIVE_LETTER gRcdGetDriveLetter;
static PRCD_REMOVE_TARGET gRcdRemoveTarget;
static PRCD_REMOVE_TARGET gRcdAddTarget; /* identical stdcall mailbox ABI */
static volatile LONG gRcdAddPollBusy;
static ULONG gRcdAddToken;
static ULONG gRcdAddResult;
static ULONG gRcdAddUnitIndex;
/* One control transaction, not one I/O request: unrelated drives keep
 * servicing SCSI reads. The PDR owns its Appy-time mailbox. */
static volatile LONG gRcdRemovePollBusy;
static ULONG gRcdRemoveToken;
static ULONG gRcdRemoveResult;
static ULONG gRcdRemoveUnitIndex;
static PRCD_FILE_OPEN gRcdFileOpen;
static PRCD_FILE_READ gRcdFileRead;
static PRCD_FILE_CLOSE gRcdFileClose;
static PRCD_PDR_ASYNC_COUNT gRcdAsyncNotify;
static PRCD_PDR_ASYNC_COUNT gRcdAsyncReset;
/* A single IOS IOP per target is active. Worker and finalizer share this
 * slot only under gRcdAsyncLock; unmount runs after queued READ work. */
static KSPIN_LOCK gRcdAsyncLock;
static PRCD_WORK_ITEM gRcdAsyncPending[RCD_DT_UNIT_COUNT];
static KSPIN_LOCK gRcd98WindowLock;
static RCD_98_READ_WINDOW gRcd98Windows[RCD_98_WINDOW_COUNT];
/* Window lock also serializes profile counters and IOCTL snapshots. */
static RCD_CCD_PROFILE gRcdCcdProfiles[RCD_DT_UNIT_COUNT];
static RCD_CPU_PROFILE gRcdCpuProfiles[RCD_DT_UNIT_COUNT];
static ULONG gRcd98WindowClock;
/* Busy until PDR has finished IOS's completion callback and queue drain. */
static ULONG gRcdIosCompletionInFlight;
/* Per-target media transaction fence.  Protected by gRcdAsyncLock. */
static BOOLEAN gRcdMediaQuiescing[RCD_DT_UNIT_COUNT];
static ULONG gRcdScsiActive[RCD_DT_UNIT_COUNT];
/* Auto-reset event serializes CUE READ against mount/unmount changes. */
static KEVENT gRcdCueGate;
static PDEVICE_OBJECT gRcdControlDevice;
static BOOLEAN gRcdControlLinkCreated;
static volatile BOOLEAN gRcdAdapterPresent;
static volatile ULONG gRcdActiveUnitCount;
static HANDLE gRcdRegistryKey;

/* Per-target ISO/media state. Only the worker thread owns image handles. */
static RCD_UNIT_STATE gRcdUnits[RCD_DT_UNIT_COUNT];
static VOID RcdAudioResetTarget(ULONG Target);
#include "..\DIAG\SUBCHANNEL_Q_DIAG.H"

/* Win98 DDK declares Interlocked* with PLONG (without volatile).
 * Cast only at the atomic API boundary; keep state fields volatile and
 * keep Interlocked* as the sole access for atomic state transitions. */
/* D73 / DT347 Bus+1C7DC,+118D0,+118F0: each virtual unit has its own
 * waitable file-I/O gate.  Keep it outside RCD_UNIT_STATE because ADD
 * deliberately zeroes/reinitializes that state without restarting BUS.
 * Busy and Waiters mirror DT's interlocked busy bit and wait count; the
 * auto-reset event mirrors its per-unit KeWait/KeSet wakeup.  Never hold
 * a spinlock while waiting here, and never hold this gate over IOS notify. */
typedef struct _RCD_UNIT_FILE_GATE {
    volatile LONG Busy;
    volatile LONG Waiters;
    KEVENT Available;
} RCD_UNIT_FILE_GATE, *PRCD_UNIT_FILE_GATE;
static RCD_UNIT_FILE_GATE gRcdUnitFileGate[RCD_DT_UNIT_COUNT];
/* Serialize media changes globally: four simultaneous replacements must
 * not park all four VMM workers at the prepare/commit barrier. */
static volatile LONG gRcdMediaControlBusy;
/* MMC PREVENT/ALLOW is an advisory software tray lock. Explicit -u/-r
 * remains available to the user, like the physical drive eject button.
 * Reset when a disc is successfully removed or replaced. */
static volatile LONG gRcdPreventRemoval[RCD_DT_UNIT_COUNT];

/* SCSI PREVENT/ALLOW is a short control-state update, not a wait. Using
 * the same media transaction ownership as -m/-u ensures SCSI eject
 * admission cannot race against PREVENT or disc replacement. */
static BOOLEAN
RcdScsiSetPreventRemoval98(ULONG Target, BOOLEAN Prevent)
{
    if (Target >= RCD_DT_UNIT_COUNT)
        return FALSE;
    if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0)
        return FALSE;
    InterlockedExchange((PLONG)&gRcdPreventRemoval[Target], Prevent ? 1 : 0);
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
    return TRUE;
}

static VOID
RcdUnitFileAcquire(ULONG Target)
{
    PRCD_UNIT_FILE_GATE gate = &gRcdUnitFileGate[Target];

    for (;;) {
        if (InterlockedExchange((PLONG)&gate->Busy, 1) == 0)
            return;
        InterlockedIncrement((PLONG)&gate->Waiters);
        /* Recheck *after* publishing the waiter: an unlock between the
         * first failed XCHG and increment must never lose its wakeup. */
        if (InterlockedExchange((PLONG)&gate->Busy, 1) == 0) {
            InterlockedDecrement((PLONG)&gate->Waiters);
            return;
        }
        (VOID)KeWaitForSingleObject(&gate->Available, Executive,
                                    KernelMode, FALSE, NULL);
        InterlockedDecrement((PLONG)&gate->Waiters);
    }
}

static VOID
RcdUnitFileRelease(ULONG Target)
{
    PRCD_UNIT_FILE_GATE gate = &gRcdUnitFileGate[Target];

    InterlockedExchange((PLONG)&gate->Busy, 0);
    if (gate->Waiters != 0)
        KeSetEvent(&gate->Available, IO_NO_INCREMENT, FALSE);
}

/* D75 stage 4: four Win98 VMM workers take tasks from the SAME FIFO and
 * semaphore, as in DT347.  Each has its own VMM TCB slot and scratch;
 * backing-file reads remain protected by the D73 per-unit gate. */
#define RCD_VMM_WORKER_COUNT 4
static LIST_ENTRY gRcdWorkQueue;
static KSPIN_LOCK gRcdWorkLock;
static ULONG gRcdVmmSemaphore;
static volatile ULONG gRcdVmmThreadHandle[RCD_VMM_WORKER_COUNT];
static ULONG gRcdVmmWorkersCreated;
static volatile LONG gRcdVmmWorkersLive;
static volatile BOOLEAN gRcdWorkerStop;
static volatile BOOLEAN gRcdWorkerStarted;

/* IDs returned by the child PDO. */
static WCHAR gRcdDeviceId[] = L"*RCDPRT&0&0&0";
static WCHAR gRcdHardwareIds[] =
    L"*RCDPRT&0&0&0\0"
    L"GEN_SCSIADAPTER\0";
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
static VOID RcdQueueResumeWork(PRCD_WORK_ITEM Item);
static NTSTATUS RcdSubmitControlWork(PRCD_WORK_ITEM Item);
static VOID NTAPI RcdAsyncCheck(PVOID Context, ULONG Target);
static VOID NTAPI RcdAsyncAck(PVOID Context);
static NTSTATUS RcdWorkerAsyncImageRead(PRCD_WORK_ITEM Item);
/* Diagnostics are compile-time-only in 0.82.  Declare the functions
 * only in debug builds.  Release no-op macros MUST precede the first
 * asynchronous completion callsite (RcdAsyncCheck); placing them down at
 * the definitions makes MSVC see unresolved static function references. */
#if !RCD_RELEASE_BUILD
static VOID RcdScsiProbeFailure(PVOID Srb, ULONG Target, NTSTATUS Status,
                                BOOLEAN Async, const UCHAR *Params,
                                ULONG ParamLength);
static VOID RcdScsiProbeAsyncMediumError(ULONG Lba);
static ULONG RcdReadTraceStartSrb(PVOID Srb, ULONG Target,
                                 const UCHAR *Params, ULONG ParamLength);
static VOID RcdReadTraceFinishSrb(ULONG Sequence, PVOID Srb, ULONG Target,
                                  NTSTATUS Status, ULONG FailureLba,
                                  BOOLEAN Async);
#else
#define RcdScsiProbeCommand(Opcode,Target,Cdb,CdbLength) ((void)0)
#define RcdScsiProbeBadEdc(Lba) ((void)0)
#define RcdScsiProbeIntegrity(Raw,Result) ((void)0)
#define RcdScsiProbeMapHit() ((void)0)
#define RcdScsiProbeLegacyBatch() ((void)0)
#define RcdScsiProbeAsyncMediumError(Lba) ((void)0)
#define RcdScsiProbeReadModeSelect(Srb,Snapshot) 0UL
#define RcdScsiProbeFailure(Srb,Target,Status,Async,Snapshot,Length) ((void)0)
#define RcdReadTraceStartSrb(Srb,Target,Snapshot,Length) 0UL
#define RcdReadTraceFinishSrb(Sequence,Srb,Target,Status,FailureLba,Async) ((void)0)
#endif
static BOOLEAN RcdWindowTrySyncRead98(PVOID Srb, ULONG Target,
                                    ULONG Lba, ULONG Blocks);
static NTSTATUS RcdWindowReadSector98(PRCD_UNIT_STATE Unit, ULONG Target,
                                    ULONG Lba, PUCHAR Dest,
                                    PRCD_R0_PAGE_CACHE PageCache,
                                    BOOLEAN DpmTimingRead);
static VOID RcdWindowInvalidateTarget98(ULONG Target);
static VOID RcdWindowFreeAll98(VOID);
static NTSTATUS RcdReadR0Aligned(ULONG Handle, ULONG FileSize,
                                 ULONG Offset, PUCHAR Dest, ULONG Length,
                                 PRCD_R0_PAGE_CACHE Cache);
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
static NTSTATUS RcdUnmountTarget(ULONG Target);
static VOID RcdFreeDiscMap(ULONG Target);
static VOID RcdCloseCueFiles98(PRCD_UNIT_STATE Unit);
static NTSTATUS RcdCueReadSectorR098(PRCD_UNIT_STATE Unit, ULONG Lba,
                                    PUCHAR Dest, PRCD_R0_PAGE_CACHE Cache);
static BOOLEAN RcdRawBlockAvailable(PRCD_UNIT_STATE Unit);
static NTSTATUS RcdRawReadSectorR098(PRCD_UNIT_STATE Unit, ULONG Lba,
                                     PUCHAR Dest, PRCD_R0_PAGE_CACHE Cache);
static NTSTATUS RcdCueReadBlocks98(PRCD_UNIT_STATE Unit, ULONG Lba,
                                   ULONG Blocks, PUCHAR Dest, PUCHAR *Scratch);
static NTSTATUS RcdWorkerMountDisc(PRCD_WORK_ITEM Item);
static NTSTATUS RcdWorkerMountMdx(PRCD_WORK_ITEM Item);
static NTSTATUS RcdWorkerMountMdxMulti(PRCD_WORK_ITEM Item);
static int RcdMdxRingRead98(void *opaque, RCD_MDX_U32 position,
                            RCD_MDX_U8 *buffer, RCD_MDX_U32 bytes);
static NTSTATUS RcdGetDiscMapDiag(ULONG Target, PRCD_DISC_MAP_DIAG Diag);
static ULONG RcdNotifyMediaChange(ULONG Target, ULONG Present);
static VOID RcdAnnounceMountedMedia(ULONG Target);
static NTSTATUS RcdSubmitMountWork98(PRCD_WORK_ITEM Item, ULONG WasPresent);
static ULONG RcdResolveTarget(ULONG Target);
static ULONG NTAPI RcdGetDesiredLetter(ULONG Target);
static NTSTATUS RcdOpenConfigKey(PUNICODE_STRING RegistryPath);
static NTSTATUS RcdLoadPersistentConfig(VOID);
static NTSTATUS RcdSavePersistentConfig(VOID);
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


#include "..\\GENERAL\\BUS_LOAD_PERSIST.H"


#include "..\GENERAL\BUS_PERSIST.H"

#include "..\GENERAL\BUS_SENSE_FORMAT.H"

#include "..\GENERAL\BUS_SENSE.H"

/* DEV22: DT 3.47 returns the format-2 Full TOC payload for a CCD
 * READ TOC format-0 CDB when the control byte has bit 7 set. DEV21
 * compared both control-byte states at two allocation lengths and
 * confirmed that only control bit 7 selects the 11-byte descriptors.
 * The CCD mount parser guarantees one session; build all addresses
 * from the mounted track map, without any game- or LBA-specific data. */
/* DEV23: CCD/NRG/CUE maps share the CUE_BIN streaming backend. The
 * unit's MountedImageType is CUE_BIN, while the actual parser format
 * lives in DiscMap->ImageType. Never test MountedImageType against CCD. */
#include "..\GENERAL\BUS_IS_CCD.H"

/* A mapped CUE, NRG or CCD shares the CUE_BIN streaming backend. MDS
 * protected-sector maps are deliberately excluded from this experiment. */
#if !RCD_RELEASE_BUILD
#include "../GENERAL/BUS_CPU_PROFILE.H"
#endif

#include "..\GENERAL\BUS_TOC.H"

/* Win98 VMM service calls recovered from the original DT347 Bus.
 * The 32-bit service selector is stored immediately AFTER int 20h,
 * in little endian: device 0001h, service ordinal in the low word.
 * These wrappers do not need the Win95-only VMM.H declarations and
 * are deliberately not linked into the separate Win95 driver. */
static ULONG
RcdVmmCreateSemaphore(VOID)
{
    ULONG semaphore = 0;
    __asm {
        xor ecx, ecx
        int 20h
        _emit 025h
        _emit 000h
        _emit 001h
        _emit 000h
        jc RcdSemCreateFailed
        mov semaphore, eax
RcdSemCreateFailed:
    }
    return semaphore;
}

static VOID
RcdVmmDestroySemaphore(ULONG Semaphore)
{
    __asm {
        mov eax, Semaphore
        int 20h
        _emit 026h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

static VOID
RcdVmmWaitSemaphore(ULONG Semaphore)
{
    /* Original DT: BLOCK_SVC_INTS | BLOCK_ENABLE_INTS |
     * BLOCK_THREAD_IDLE (01h | 04h | 10h). */
    __asm {
        mov eax, Semaphore
        mov ecx, 015h
        int 20h
        _emit 027h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

static VOID
RcdVmmSignalSemaphore(ULONG Semaphore)
{
    __asm {
        mov eax, Semaphore
        int 20h
        _emit 028h
        _emit 000h
        _emit 001h
        _emit 000h
    }
}

/* DT347 Bus+26065: VMM supplies the TCB-slot pointer in EDX; the worker
 * takes exactly that one stdcall argument, clears the slot and returns its
 * previous TCB handle in EAX.  The thunk passes EAX directly in EDI to
 * VMMTerminateThread (not NTKERN PsTerminateSystemThread).
 * Naked function deliberately has no compiler-generated epilogue.
 * Its definition precedes all references: MSVC 4.x gives C2375 for a
 * separate non-naked prototype and C2488 for a naked prototype. */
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
RcdVmmThreadShouldNotReturn:
        jmp RcdVmmThreadShouldNotReturn
    }
}

/* Win98 4.10+ version chosen by original DT via PsGetVersion.minor >= 10.
 * VMMCreateThreadEx takes nine stack DWORDs, rightmost first, and passes
 * refData in EDX to the VMM callback.  Its result is a VMM TCB handle.
 * This is the Win98-only Bus; no fallback to 0x105 is needed here. */
static ULONG
RcdVmmCreateThread(PVOID Slot)
{
    ULONG threadHandle = 0;
    __asm {
        mov eax, Slot
        push eax                    /* refData: address of TCB slot */
        push OFFSET RcdVmmThreadEntry /* InitCallback */
        xor eax, eax
        push eax                    /* ThreadType */
        push eax                    /* ES */
        push eax                    /* DS */
        push eax                    /* client EIP */
        push eax                    /* client CS */
        push eax                    /* client ESP */
        push eax                    /* client SS */
        int 20h
        _emit 0B4h
        _emit 001h
        _emit 001h
        _emit 000h
        add esp, 36
        mov threadHandle, eax
    }
    return threadHandle;
}

static VOID
RcdVmmBoostThread(ULONG ThreadHandle)
{
    __asm {
        mov edi, ThreadHandle
        mov eax, 010h            /* LOW_PRI_DEVICE_BOOST */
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

    KeAcquireSpinLock(&gRcdWorkLock, &oldIrql);
    InsertTailList(&gRcdWorkQueue, &Item->Link);
    KeReleaseSpinLock(&gRcdWorkLock, oldIrql);
    RcdVmmSignalSemaphore(gRcdVmmSemaphore);
}

/* D70: DT347 inserts both data-load and SCSI-resume tasks into the SAME
 * FIFO tail.  D68 promoted every resume to the queue head,
 * allowing its IOS callback to run while older file-loads were still
 * queued.  Since that callback runs on our only worker stack, an IOS
 * callback which waits for an older backing load could starve that load.
 *
 * D68 also has a necessary teardown invariant: source handles cannot be
 * closed between a completed data-load and its held IOP's IOS callback.
 * DT handles this with per-unit in-flight refs.  With our serialized
 * worker, insert the resume before an already queued SAME-target media
 * replacement/removal; otherwise preserve strict FIFO tail ordering.
 * This is one scheduler change, not a new IOS or filesystem backend. */
static VOID
RcdQueueResumeWork(PRCD_WORK_ITEM Item)
{
    KIRQL oldIrql;
    PLIST_ENTRY link;
    PRCD_WORK_ITEM queued;

    KeAcquireSpinLock(&gRcdWorkLock, &oldIrql);
    for (link = gRcdWorkQueue.Flink;
         link != &gRcdWorkQueue;
         link = link->Flink) {
        queued = CONTAINING_RECORD(link, RCD_WORK_ITEM, Link);
        if (queued->Target == Item->Target &&
            (queued->Type == RcdWorkMount ||
             queued->Type == RcdWorkMountDisc ||
             queued->Type == RcdWorkMountMdx ||
             queued->Type == RcdWorkUnmount ||
             queued->Type == RcdWorkScsiEject)) {
            /* InsertTailList with 'link' as the anchor inserts immediately
             * before that queued task; no work item is removed or lost. */
            InsertTailList(link, &Item->Link);
            break;
        }
    }
    if (link == &gRcdWorkQueue)
        InsertTailList(&gRcdWorkQueue, &Item->Link);
    KeReleaseSpinLock(&gRcdWorkLock, oldIrql);
    RcdVmmSignalSemaphore(gRcdVmmSemaphore);
}

#include "..\GENERAL\BUS_CONTROL_WORK.H"

/* An open application file does not block ejection. Only unfinished
 * driver-owned SCSI/IOS requests are drained; do not wait inside IOS
 * and do not hold a file gate or spinlock during that drain. */
static BOOLEAN
RcdBeginMediaQuiesce98(ULONG Target)
{
    KIRQL irq;
    BOOLEAN began;
    if (Target >= RCD_DT_UNIT_COUNT) return FALSE;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    began = !gRcdMediaQuiescing[Target];
    if (began) gRcdMediaQuiescing[Target] = TRUE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
    return began;
}

static VOID
RcdEndMediaQuiesce98(ULONG Target)
{
    KIRQL irq;
    if (Target >= RCD_DT_UNIT_COUNT) return;
    KeAcquireSpinLock(&gRcdAsyncLock, &irq);
    gRcdMediaQuiescing[Target] = FALSE;
    KeReleaseSpinLock(&gRcdAsyncLock, irq);
}

static BOOLEAN
RcdWaitMediaDrain98(ULONG Target)
{
    KIRQL irq;
    LARGE_INTEGER delay;
    ULONG i;
    BOOLEAN idle;
    /* No delay when idle; a stalled IOS request produces BUSY rather
     * than tearing down backing that IOS still owns. */
    delay.QuadPart = -100000; /* 10ms */
    for (i = 0; i < 250; ++i) {
        KeAcquireSpinLock(&gRcdAsyncLock, &irq);
        idle = gRcdScsiActive[Target] == 0 &&
               gRcdAsyncPending[Target] == NULL &&
               gRcdIosCompletionInFlight == 0;
        KeReleaseSpinLock(&gRcdAsyncLock, irq);
        if (idle) return TRUE;
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    return FALSE;
}

static BOOLEAN
RcdBuildNtPath(PWCHAR Target, ULONG TargetChars, PWCHAR DosPath)
{
    static WCHAR Prefix[] = L"\\DosDevices\\";
    ULONG i;
    ULONG j;

    i = 0;
    while (Prefix[i] != 0) {
        if (i + 1 >= TargetChars) return FALSE;
        Target[i] = Prefix[i];
        i++;
    }

    j = 0;
    while (DosPath[j] != 0) {
        if (i + 1 >= TargetChars) return FALSE;
        Target[i++] = DosPath[j++];
    }
    Target[i] = 0;
    return TRUE;
}

/* Prepared image, old backing still live: notify the control thread to
 * send IOS removal BEFORE the per-unit file gate is taken for commit.
 * A failed IOS removal cancels the swap without losing the old image. */
static BOOLEAN RcdMountStageWorker98(PRCD_WORK_ITEM Item)
{
    if (!Item->MountReplace) return TRUE;
    Item->MountReady = TRUE;
    KeSetEvent(&Item->MountReadyEvent, IO_NO_INCREMENT, FALSE);
    (VOID)KeWaitForSingleObject(&Item->MountCommitEvent, Executive,
                                 KernelMode, FALSE, NULL);
    return Item->MountAbort ? FALSE : TRUE;
}

/*
 * The system worker owns the image handle.  This is deliberate: a handle
 * opened by RETROCD.EXE must not be kept in the caller process handle table.
 * Mount/unmount/read all execute on this worker.
 *
 * Unlike 0.44a, READ work is waited synchronously by RcdScsiDispatch.
 * No IOP is stored in the work item and no PDR callback is invoked here.
 */
static NTSTATUS
RcdWorkerMount(PRCD_WORK_ITEM Item)
{
    WCHAR ntPath[RCD_MAX_PATH + 16];
    UNICODE_STRING name;
    UNICODE_STRING dosName;
    ANSI_STRING ansiName;
    CHAR dosAnsiPath[RCD_MAX_PATH * 2];
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE handle;
    NTSTATUS status;
    LARGE_INTEGER offset;
    PUCHAR pvd;
    ULONG sectors;
    ULONG r0Handle;
    ULONG r0Size;
    ULONG i;
    PRCD_UNIT_STATE unit;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active) {
        return STATUS_NO_SUCH_DEVICE;
    }

    unit = &gRcdUnits[Item->Target];
    handle = NULL;
    pvd = NULL;

    if (!RcdBuildNtPath(ntPath,
                        sizeof(ntPath) / sizeof(ntPath[0]),
                        Item->Path)) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlInitUnicodeString(&name, ntPath);
    InitializeObjectAttributes(&oa,
                               &name,
                               OBJ_CASE_INSENSITIVE,
                               NULL,
                               NULL);

    status = ZwCreateFile(&handle,
                          GENERIC_READ | SYNCHRONIZE,
                          &oa,
                          &iosb,
                          NULL,
                          FILE_ATTRIBUTE_NORMAL,
                          FILE_SHARE_READ,
                          FILE_OPEN,
                          FILE_NON_DIRECTORY_FILE |
                          FILE_SYNCHRONOUS_IO_NONALERT,
                          NULL,
                          0);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    pvd = (PUCHAR)ExAllocatePool(NonPagedPool, RCD_SECTOR_SIZE);
    if (pvd == NULL) {
        ZwClose(handle);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    offset.QuadPart = (LONGLONG)16 * RCD_SECTOR_SIZE;
    status = ZwReadFile(handle,
                        NULL,
                        NULL,
                        NULL,
                        &iosb,
                        pvd,
                        RCD_SECTOR_SIZE,
                        &offset,
                        NULL);

    if (!NT_SUCCESS(status) ||
        iosb.Information != RCD_SECTOR_SIZE ||
        !RcdPvdPrimaryIdValid(pvd)) {

        ExFreePool(pvd);
        ZwClose(handle);
        return STATUS_INVALID_PARAMETER;
    }

    sectors = RcdPvdVolumeSectors(pvd);
    ExFreePool(pvd);

    if (!RcdPvdMinimumVolumeValid(sectors)) {
        ZwClose(handle);
        return STATUS_INVALID_PARAMETER;
    }

    /* D68: keep existing Zw mount-time PVD validation.  Open an independent
     * global IFSMgr handle for streaming only.  RTL performs the system ANSI
     * code-page conversion, including non-ASCII Win9x filenames. */
    if (gRcdFileOpen == NULL || gRcdFileRead == NULL ||
        gRcdFileClose == NULL) {
        ZwClose(handle);
        return STATUS_INVALID_DEVICE_STATE;
    }
    RtlInitUnicodeString(&dosName, Item->Path);
    ansiName.Length = 0;
    ansiName.MaximumLength = (USHORT)sizeof(dosAnsiPath);
    ansiName.Buffer = dosAnsiPath;
    status = RtlUnicodeStringToAnsiString(&ansiName, &dosName, FALSE);
    if (!NT_SUCCESS(status) || ansiName.Length >= sizeof(dosAnsiPath)) {
        ZwClose(handle);
        return NT_SUCCESS(status) ? STATUS_INVALID_PARAMETER : status;
    }
    dosAnsiPath[ansiName.Length] = 0;
    r0Size = 0;
    r0Handle = gRcdFileOpen(dosAnsiPath, &r0Size);
    if (r0Handle == 0) {
        ZwClose(handle);
        return STATUS_INVALID_PARAMETER;
    }
    if (!RcdIsoPvdExtent(sectors, r0Size, &sectors)) {
        (VOID)gRcdFileClose(r0Handle);
        ZwClose(handle);
        return STATUS_INVALID_PARAMETER;
    }

    if (!RcdMountStageWorker98(Item)) {
        (VOID)gRcdFileClose(r0Handle);
        ZwClose(handle);
        return STATUS_DEVICE_NOT_READY;
    }

    /* A future second worker must not READ old backing handles while
     * MOUNT replaces this unit's media.  Same lock as its data READ. */
    RcdUnitFileAcquire(Item->Target);
    RcdWindowInvalidateTarget98(Item->Target);
    (VOID)KeWaitForSingleObject(&gRcdCueGate, Executive, KernelMode,
                                 FALSE, NULL);
    if (unit->IsoHandle != NULL) {
        ZwClose(unit->IsoHandle);
    }
    if (unit->IsoR0Handle != 0)
        (VOID)gRcdFileClose(unit->IsoR0Handle);
    RcdCloseCueFiles98(unit);
    /* Direct CUE/CCD/MDX -> ISO replacement: old map metadata otherwise
     * stays in nonpaged memory until a later explicit UNMOUNT. */
    RcdFreeDiscMap(Item->Target);

    unit->IsoHandle = handle;
    unit->IsoR0Handle = r0Handle;
    unit->IsoR0Size = r0Size;
    unit->MountedImageType = RCD_IMAGE_TYPE_ISO;
    unit->SectorCount = sectors;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;

    for (i = 0; i < RCD_MAX_PATH - 1 && Item->Path[i] != 0; i++) {
        unit->MountedPath[i] = Item->Path[i];
    }
    unit->MountedPath[i] = 0;

    RcdAudioResetTarget(Item->Target);
    unit->MediaPresent = 1;
    unit->UnitAttention = 0; /* D14: insertion UA is armed by RcdAnnounceMountedMedia. */
    unit->LastStatus = STATUS_SUCCESS;
    RcdRememberUnitSense(Item->Target, 0, 0, 0);
    KeSetEvent(&gRcdCueGate, IO_NO_INCREMENT, FALSE);
    RcdUnitFileRelease(Item->Target);

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 target=%lu ISO mounted sectors=%lu\n",
             Item->Target, sectors);
#else
((void)0);
#endif
    return STATUS_SUCCESS;
}

static NTSTATUS
RcdWorkerUnmount(PRCD_WORK_ITEM Item)
{
    PRCD_UNIT_STATE unit;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT) {
        return STATUS_INVALID_PARAMETER;
    }

    /* Two-phase UNMOUNT: worker waits here before closing old backing.
     * The control thread drains accepted IOS requests and notifies IOS. */
    if (Item->MountReplace && !RcdMountStageWorker98(Item))
        return STATUS_DEVICE_BUSY;

    unit = &gRcdUnits[Item->Target];
    RcdUnitFileAcquire(Item->Target);
    RcdWindowInvalidateTarget98(Item->Target);
    (VOID)KeWaitForSingleObject(&gRcdCueGate, Executive, KernelMode,
                                 FALSE, NULL);
    if (unit->IsoHandle != NULL) {
        ZwClose(unit->IsoHandle);
        unit->IsoHandle = NULL;
    }
    if (unit->IsoR0Handle != 0 && gRcdFileClose != NULL)
        (VOID)gRcdFileClose(unit->IsoR0Handle);
    unit->IsoR0Handle = 0;
    unit->IsoR0Size = 0;
    RcdCloseCueFiles98(unit);

    unit->MountedImageType = 0;
    unit->MediaPresent = 0;
    unit->SectorCount = 0;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->MountedPath[0] = 0;
    RcdFreeDiscMap(Item->Target);
    unit->UnitAttention = 0;
    unit->LastStatus = STATUS_SUCCESS;
    RcdRememberUnitSense(Item->Target, 0x02, 0x3A, 0x00);
    KeSetEvent(&gRcdCueGate, IO_NO_INCREMENT, FALSE);
    RcdUnitFileRelease(Item->Target);

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: 0.70 target=%lu ISO unmounted\n", Item->Target);
#else
((void)0);
#endif
    return STATUS_SUCCESS;
}

static NTSTATUS
RcdWorkerRead(PRCD_WORK_ITEM Item, PUCHAR *CueScratch)
{
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER offset;
    PUCHAR dest;
    ULONG totalBytes;
    ULONG done;
    ULONG chunk;
    NTSTATUS status;
    PRCD_UNIT_STATE unit;

    if (Item == NULL || Item->Srb == NULL ||
        Item->Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active) {
        return STATUS_INVALID_PARAMETER;
    }

    unit = &gRcdUnits[Item->Target];

    /* Legacy data path: protect its media/handle snapshot as well.  The
     * normal ISO/CUE IOS path uses RcdWorkerAsyncImageRead instead. */
    RcdUnitFileAcquire(Item->Target);

    if (!unit->MediaPresent) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x02, 0x3A, 0x00);
        RcdUnitFileRelease(Item->Target);
        return STATUS_DEVICE_NOT_READY;
    }

    if (Item->Blocks == 0) {
        RcdScsiSuccess(Item->Srb, 0);
        RcdUnitFileRelease(Item->Target);
        return STATUS_SUCCESS;
    }

    if (!RcdScsiRangeFits(Item->Lba, Item->Blocks, unit->SectorCount) ||
        Item->Blocks > (0xFFFFFFFFUL / RCD_SECTOR_SIZE)) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x21, 0x00);
        RcdUnitFileRelease(Item->Target);
        return STATUS_INVALID_PARAMETER;
    }

    totalBytes = Item->Blocks * RCD_SECTOR_SIZE;
    dest = (PUCHAR)RcdSrbDataBuffer(Item->Srb);

    if (dest == NULL || RcdSrbDataLength(Item->Srb) < totalBytes) {
        RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x24, 0x00);
        RcdUnitFileRelease(Item->Target);
        return STATUS_INVALID_PARAMETER;
    }

    if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        /* D26: batch contiguous BIN frames.  Only this system worker owns
         * the cached scratch allocation, so no additional locks are needed.
         * All track/file boundaries and payload offsets are preserved. */
        status = RcdCueReadBlocks98(unit, Item->Lba, Item->Blocks,
                                    dest, CueScratch);
        if (!NT_SUCCESS(status)) {
            if (status == STATUS_NOT_SUPPORTED)
                RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x64, 0x00);
            else if (status == STATUS_INVALID_PARAMETER)
                RcdScsiCheckUnit(Item->Srb, Item->Target, 0x05, 0x21, 0x00);
            else
                RcdScsiCheckUnit(Item->Srb, Item->Target, 0x03, 0x11, 0x00);
            unit->LastStatus = status;
            RcdUnitFileRelease(Item->Target);
            return status;
        }
    } else {
        if (unit->IsoHandle == NULL) {
            RcdScsiCheckUnit(Item->Srb, Item->Target, 0x02, 0x3A, 0x00);
            RcdUnitFileRelease(Item->Target);
            return STATUS_DEVICE_NOT_READY;
        }

        done = 0;
        status = STATUS_SUCCESS;
        while (done < totalBytes) {
            chunk = totalBytes - done;
            if (chunk > RCD_READ_CHUNK)
                chunk = RCD_READ_CHUNK;

            offset.QuadPart =
                ((LONGLONG)Item->Lba * RCD_SECTOR_SIZE) + done;

            status = ZwReadFile(unit->IsoHandle,
                                NULL,
                                NULL,
                                NULL,
                                &iosb,
                                dest + done,
                                chunk,
                                &offset,
                                NULL);
            if (!NT_SUCCESS(status) || iosb.Information != chunk)
                break;
            done += chunk;
        }

        if (!NT_SUCCESS(status) || done != totalBytes) {
            RcdScsiCheckUnit(Item->Srb, Item->Target, 0x03, 0x11, 0x00);
            if (NT_SUCCESS(status))
                status = STATUS_UNSUCCESSFUL;
            unit->LastStatus = status;
            RcdUnitFileRelease(Item->Target);
            return status;
        }
    }

    RcdScsiSuccess(Item->Srb, totalBytes);
    unit->ReadCount++;
    unit->LastLba = Item->Lba;
    unit->LastBlocks = Item->Blocks;
    unit->LastStatus = STATUS_SUCCESS;
    RcdUnitFileRelease(Item->Target);
    return STATUS_SUCCESS;
}

/* Each read is a full aligned page.  Logical ISO and CUE payload offsets
 * are extracted from the worker's private bounce buffer. */
/* DEV17: opt-in physical 4-KiB IFSMgr page-read counter. This hook is
 * compiled out of the standalone RCD_PAGE_IO.H native tests, and changes
 * neither the underlying read nor its error handling. */
#if RCD_RELEASE_BUILD
#define RCD_CCD_PROFILE_ENABLED98(Target) 0
#else
#define RCD_CCD_PROFILE_ENABLED98(Target) gRcdCcdProfiles[(Target)].Enabled
#endif

#include "../GENERAL/BUS_PROFILE_COUNT.H"
#define RCD_CCD_PROFILE_WINDOW PRCD_98_READ_WINDOW
#define RCD_CCD_PROFILE_LOCK gRcd98WindowLock
#define RCD_CCD_PROFILE_ENABLED(Target) RCD_CCD_PROFILE_ENABLED98(Target)
#include "../GENERAL/BUS_CCD_PROFILE.H"
#undef RCD_CCD_PROFILE_ENABLED
#undef RCD_CCD_PROFILE_LOCK
#undef RCD_CCD_PROFILE_WINDOW

#if RCD_RELEASE_BUILD
#define RcdCcdProfileFallback(Target) ((void)0)
#define RcdCcdProfileHitLocked(Target,Slot,Lba) ((void)0)
#endif

#if !RCD_RELEASE_BUILD
static ULONG
RcdCpuCcdFileRead98(PRCD_R0_PAGE_CACHE Cache, ULONG Handle,
                    PVOID Buffer, ULONG Bytes, ULONG Offset, PULONG Got)
{
    ULONG result;
    ULONGLONG start;
    if (!Cache->CpuProfileActive)
        return gRcdFileRead(Handle, Buffer, Bytes, Offset, Got);
    start = RcdCpuReadTsc();
    result = gRcdFileRead(Handle, Buffer, Bytes, Offset, Got);
    Cache->CpuFileCycles += RcdCpuReadTsc() - start;
    ++Cache->CpuFileCalls;
    return result;
}

/* DEV24: copies are timed only after explicit CPUCLEAR. All other paths
 * make the same single RtlCopyMemory call as DEV23. */
static VOID
RcdCpuCopy98(PRCD_R0_PAGE_CACHE Cache, PVOID Dest,
             const VOID *Source, ULONG Bytes)
{
    ULONGLONG start;
    if (Cache == NULL || !Cache->CpuProfileActive) {
        RtlCopyMemory(Dest, Source, Bytes);
        return;
    }
    start = RcdCpuReadTsc();
    RtlCopyMemory(Dest, Source, Bytes);
    Cache->CpuCopyCycles += RcdCpuReadTsc() - start;
    ++Cache->CpuCopyCalls;
    Cache->CpuCopyBytes += Bytes;
}

#else
#define RcdCpuCcdFileRead98(Cache,Handle,Buffer,Bytes,Offset,Got) \
    gRcdFileRead((Handle),(Buffer),(Bytes),(Offset),(Got))
#define RcdCpuCopy98(Cache,Dest,Source,Bytes) \
    RtlCopyMemory((Dest),(Source),(Bytes))
#endif
#if RCD_RELEASE_BUILD
#define RCD_PAGE_IO_PROFILE(Cache,Bytes) ((void)0)
#else
#define RCD_PAGE_IO_PROFILE(Cache,Bytes) \
    do { if ((Cache)->ProfileCcd) \
        RcdCcdProfileFileRead((Cache)->ProfileTarget, (Bytes)); } while (0)
#endif
#include "PAGE_IO.H"
#define RCD_CCD_FILE_READ98(Cache,Handle,Buffer,Bytes,Offset,Got) \
    RcdCpuCcdFileRead98((Cache),(Handle),(Buffer),(Bytes),(Offset),(Got))
#define RCD_CCD_COPY98(Cache,Dest,Source,Bytes) \
    RcdCpuCopy98((Cache),(Dest),(Source),(Bytes))
#if RCD_RELEASE_BUILD
#define RCD_CCD_CPU_FALLBACK98(Cache) ((void)0)
#define RCD_CCD_CPU_FILL98(Cache,Got) ((void)0)
#define RCD_CCD_CPU_HIT98(Cache) ((void)0)
#else
#define RCD_CCD_CPU_FALLBACK98(Cache) \
    do { if ((Cache)->CpuProfileActive) ++(Cache)->CpuFallbackReads; } while (0)
#define RCD_CCD_CPU_FILL98(Cache,Got) \
    do { if ((Cache)->CpuProfileActive) { ++(Cache)->CpuBatchFills; \
        (Cache)->CpuBatchReadBytes += (Got); } } while (0)
#define RCD_CCD_CPU_HIT98(Cache) \
    do { if ((Cache)->CpuProfileActive) ++(Cache)->CpuBatchHits; } while (0)
#endif
#include "CCD_BATCH_IO.H"
#include "ISO_DIRECT_IO.H"
/* DEV25: keep sector validation/SCSI error decisions unchanged; only
 * replace the Win98 EDC arithmetic with a four-byte-at-a-time CRC.
 * BUS95 includes the same header without this define. */
#define RCD_FAST_EDC_SLICE4
#include "..\SECTOR\CD_INTEGRITY.H"
#include "../SECTOR/XA_HEADER.H"
#undef RCD_FAST_EDC_SLICE4
#include "..\SECTOR\SECTOR_ERROR.H"

/* 0.71a: page transport is unchanged (still one aligned 4-KiB R0 read).
 * An upper read-ahead window holds decoded 2048-byte sectors for later IOS
 * requests. The per-unit file gate already serializes readers against media
 * replacement, including all four VMM workers. Windows themselves are shared
 * by all workers to avoid four redundant prefetched copies of one track. */
static NTSTATUS
RcdWindowPageReady98(PRCD_R0_PAGE_CACHE Cache)
{
    if (Cache->Page != NULL)
        return STATUS_SUCCESS;
    Cache->Allocation = (PUCHAR)ExAllocatePool(
        NonPagedPool, RCD_R0_PAGE_BYTES * 2 - 1);
    if (Cache->Allocation == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    Cache->Page = (PUCHAR)(((ULONG)Cache->Allocation +
        RCD_R0_PAGE_BYTES - 1UL) & ~(RCD_R0_PAGE_BYTES - 1UL));
    return STATUS_SUCCESS;
}

/* All MDX reads go through the existing 4-KiB-aligned global IFSMgr
 * transport, on the deferred Win98 worker only. No Zw file call from IOS. */
static int
RcdMdxRingRead98(void *opaque, RCD_MDX_U32 position,
                 RCD_MDX_U8 *buffer, RCD_MDX_U32 bytes)
{
    PRCD_MDX_READ_CONTEXT ctx = (PRCD_MDX_READ_CONTEXT)opaque;
    NTSTATUS status;
    if (ctx == NULL || ctx->PageCache == NULL)
        return 0;
    status = RcdReadR0Aligned(ctx->Handle, ctx->FileBytes,
                              position, buffer, bytes, ctx->PageCache);
    return NT_SUCCESS(status) ? 1 : 0;
}

/* Optional 2144 MDX extent callback. Reuse the existing aligned 32-KiB
 * transport without enabling it for other MDX paths or workers.
 * The caller's page cache and file gate are already worker-private. */
static int
RcdMdxRingReadStride2144Batch98(void *opaque, RCD_MDX_U32 position,
                                RCD_MDX_U8 *buffer, RCD_MDX_U32 bytes)
{
    PRCD_MDX_READ_CONTEXT ctx = (PRCD_MDX_READ_CONTEXT)opaque;
    NTSTATUS status;
    BOOLEAN saved;
    if (!ctx || !ctx->PageCache || !ctx->PageCache->Page ||
        !buffer || bytes == 0 || position > ctx->FileBytes ||
        bytes > ctx->FileBytes - position)
        return 0;
    saved = ctx->PageCache->CcdBatchAllowed;
    ctx->PageCache->CcdBatchAllowed = TRUE;
    status = RcdReadR0CcdBatched98(ctx->Handle,ctx->FileBytes,
                 position,buffer,bytes,position+bytes,ctx->PageCache);
    ctx->PageCache->CcdBatchAllowed = saved;
    return NT_SUCCESS(status) ? 1 : 0;
}

static NTSTATUS
RcdWindowReadSector98(PRCD_UNIT_STATE Unit, ULONG Target,
                      ULONG Lba, PUCHAR Dest,
                      PRCD_R0_PAGE_CACHE PageCache,
                      BOOLEAN DpmTimingRead)
{
    PRCD_98_READ_WINDOW slot;
    PRCD_98_READ_WINDOW victim;
    KIRQL oldIrql;
    NTSTATUS status;
    ULONG i;
    ULONG count;
    ULONG filled;
    ULONG victimStamp;
    ULONG isoPlannedEnd;
    ULONG windowStartLba;
    ULONGLONG isoEnd64;
    BOOLEAN ccdWindow;
    BOOLEAN isoWindow;
    PRCD_CCD_PROFILE profile;
    PRCD_MDX_RUNTIME mdx;
    RCD_MDX_READ_CONTEXT mdxIo;
    int mdxResult;

    if (Unit == NULL || Dest == NULL || PageCache == NULL ||
        Target >= RCD_DT_UNIT_COUNT || Lba >= Unit->SectorCount)
        return STATUS_INVALID_PARAMETER;

    if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX &&
        (!Unit->DpmEnabled || DpmTimingRead)) {
        /* Preserve the original single-sector read for StarForce probes
         * and ordinary (non-DPM) MDX. Never prefetch during DPM timing.
         * Fast, non-probe MDX may cache decoded logical sectors below. */
        mdx = (PRCD_MDX_RUNTIME)Unit->DiscMap;
        if (!mdx || Unit->IsoR0Handle == 0)
            return STATUS_DEVICE_NOT_READY;
        status = RcdWindowPageReady98(PageCache);
        if (!NT_SUCCESS(status))
            return status;
        mdxIo.Handle = Unit->IsoR0Handle;
        mdxIo.FileBytes = Unit->IsoR0Size;
        mdxIo.PageCache = PageCache;
        mdxResult = RcdMdxReadSector(&mdx->Image,Lba,Dest,&mdxIo,
                                     RcdMdxRingRead98,RcdMdxInflateRaw);
        if (mdxResult != RCD_MDX_OK)
            return STATUS_UNSUCCESSFUL;
        /* DEV31: this converted 2048+96 layout has no raw EDC. For the
         * experimental 55h signature, use the existing async medium-error
         * completion with a valid failing LBA. Do not alter other layouts. */
        if (RcdSectorErrorMdxCooked(&mdx->Image,Dest))
            return STATUS_UNSUCCESSFUL;
        return STATUS_SUCCESS;
    }
    victim = NULL;
    victimStamp = 0xFFFFFFFFUL;
    KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
        slot = &gRcd98Windows[i];
        if (slot->Ready && slot->Target == Target &&
            Lba >= slot->StartLba &&
            Lba - slot->StartLba < slot->Blocks) {
            /* The 2-KiB copy is protected against concurrent eviction.
             * Both buffers are nonpaged; no file access occurs at DPC. */
            RcdCpuCopy98(PageCache, Dest, slot->Data +
                (Lba - slot->StartLba) * RCD_SECTOR_SIZE,
                RCD_SECTOR_SIZE);
#if !RCD_RELEASE_BUILD
            if (PageCache->CpuProfileActive)
                ++PageCache->CpuWindowHits;
#endif
            RcdCcdProfileHitLocked(Target, slot, Lba);
            slot->LastUse = ++gRcd98WindowClock;
            KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
            return STATUS_SUCCESS;
        }
        if (!slot->Filling &&
            (!slot->Ready || victim == NULL ||
             (victim->Ready && slot->LastUse < victimStamp))) {
            victim = slot;
            victimStamp = slot->LastUse;
            if (!slot->Ready)
                victimStamp = 0;
        }
    }
#if !RCD_RELEASE_BUILD
    if (PageCache->CpuProfileActive)
        ++PageCache->CpuWindowMisses;
#endif
    if (RcdIsMountedCcd(Unit) && RCD_CCD_PROFILE_ENABLED98(Target))
        ++gRcdCcdProfiles[Target].Misses;
    if (victim != NULL) {
        /* Reserve before dropping the lock: other targets must not use
         * the same buffer until this worker publishes a complete prefix. */
        if (victim->ProfileTracked && victim->Ready &&
            victim->Target < RCD_DT_UNIT_COUNT) {
            profile = &gRcdCcdProfiles[victim->Target];
            if (profile->Enabled) {
                ++profile->Evictions;
                profile->EvictedUnused += victim->Blocks -
                    RcdCcdProfileCountUsed(victim->ProfileUsedMask);
            }
        }
        victim->ProfileTracked = FALSE;
        victim->ProfileUsedMask = 0;
        victim->Ready = FALSE;
        victim->Filling = TRUE;
    }
    KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);

    /* ISO may fill an aligned cache window directly from IFSMgr.
     * That path does not use PageCache->Page, so allocate the bounce
     * page only if a fallback becomes necessary.  Other formats keep
     * their existing allocation and failure order. */
    if (Unit->MountedImageType != RCD_IMAGE_TYPE_ISO) {
        status = RcdWindowPageReady98(PageCache);
        if (!NT_SUCCESS(status))
            goto ReleaseVictim;
    }
    if (victim == NULL)
        goto Uncached;
    /* DEV22: direct ISO reads need a 4-KiB-aligned file offset.  An
     * odd 2048-byte LBA starts one sector earlier in the read-ahead
     * window; the requested sector is copied from its true offset. */
    isoWindow = (Unit->MountedImageType == RCD_IMAGE_TYPE_ISO);
    windowStartLba = isoWindow ? (Lba & ~1UL) : Lba;
    count = Unit->SectorCount - windowStartLba;
    if (count > RCD_98_WINDOW_BLOCKS)
        count = RCD_98_WINDOW_BLOCKS;
    if ((Unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI ||
         (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX && Unit->DpmEnabled)) &&
        count > RCD_98_MDX_PREFETCH_BLOCKS)
        count = RCD_98_MDX_PREFETCH_BLOCKS;
    ccdWindow = FALSE;
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
        Unit->DiscMap != NULL &&
        Unit->DiscMapBytes >= sizeof(RCD_DISC_MAP_HEADER) &&
        ((PRCD_DISC_MAP_HEADER)Unit->DiscMap)->Signature ==
            RCD_DISC_MAP_SIGNATURE &&
        ((PRCD_DISC_MAP_HEADER)Unit->DiscMap)->ImageType ==
            RCD_IMAGE_TYPE_CCD) {
        ccdWindow = TRUE;
        if (count > RCD_98_CCD_PREFETCH_BLOCKS)
            count = RCD_98_CCD_PREFETCH_BLOCKS;
    }
    /* Reservation via Filling=TRUE makes this slot exclusive. Allocate
     * only the needed size outside the spinlock: CCD uses at most 64 KiB
     * per slot, while ISO/regular CUE may still use all 64 sectors. */
    if (victim->Data == NULL || victim->CapacityBlocks < count ||
        (isoWindow && ((ULONG)victim->Data & (RCD_R0_PAGE_BYTES - 1UL))) ||
        (ccdWindow &&
         victim->CapacityBlocks > RCD_98_CCD_PREFETCH_BLOCKS)) {
        PUCHAR replacement = (PUCHAR)ExAllocatePool(
            NonPagedPool, count * RCD_SECTOR_SIZE +
                (isoWindow ? RCD_R0_PAGE_BYTES - 1UL : 0UL));
        if (replacement != NULL) {
            if (victim->Allocation != NULL)
                ExFreePool(victim->Allocation);
            victim->Allocation = replacement;
            victim->Data = isoWindow ? (PUCHAR)
                (((ULONG)replacement + RCD_R0_PAGE_BYTES - 1UL) &
                ~(RCD_R0_PAGE_BYTES - 1UL)) : replacement;
            victim->CapacityBlocks = count;
        } else if (victim->Data != NULL && victim->CapacityBlocks != 0) {
            /* Reuse a smaller existing window if growing is impossible. */
            if (count > victim->CapacityBlocks)
                count = victim->CapacityBlocks;
        } else {
            /* Low memory must never turn a valid READ into a failed SCSI
             * command merely because an optional cache cannot allocate. */
            KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
            victim->Filling = FALSE;
            victim->Ready = FALSE;
            KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
            goto Uncached;
        }
    }
    filled = 0;
    status = STATUS_SUCCESS;
    /* The sector-window boundary is valid for ALL mapped, uncompressed
     * images (CUE/BIN, NRG, CCD and MDS), not just CCD. */
    PageCache->CcdPlanActive =
        (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
         PageCache->CcdBatchAllowed);
    PageCache->CcdPlanLastLba = (count != 0) ?
        (windowStartLba + count - 1UL) : Lba;
    PageCache->CcdPlanTrack = NULL;
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_ISO) {
        isoEnd64 = ((ULONGLONG)windowStartLba + (ULONGLONG)count) *
                   (ULONGLONG)RCD_SECTOR_SIZE;
        isoPlannedEnd = isoEnd64 <= (ULONGLONG)Unit->IsoR0Size ?
                        (ULONG)isoEnd64 : Unit->IsoR0Size;
        /* Read directly into the window only for a whole number of
         * 4-KiB pages.  Odd-sized EOF windows keep DEV20's reader. */
        if (PageCache->CcdBatchAllowed &&
            !PageCache->CcdBatchDisabled &&
            (count & 1UL) == 0 &&
            ((ULONG)victim->Data & (RCD_R0_PAGE_BYTES - 1UL)) == 0 &&
            isoEnd64 <= (ULONGLONG)Unit->IsoR0Size &&
            NT_SUCCESS(RcdReadR0IsoDirect98(Unit->IsoR0Handle,
                        Unit->IsoR0Size,
                        windowStartLba * RCD_SECTOR_SIZE,
                        victim->Data, count * RCD_SECTOR_SIZE,
                        PageCache))) {
            filled = count;
        }
        /* Keep partial-page EOF and failed speculative reads from
         * invalidating the first sector which the caller requested. */
        if (filled == 0) {
            status = RcdWindowPageReady98(PageCache);
            if (!NT_SUCCESS(status))
                goto ReleaseVictim;
            for (i = 0; i < count; ++i) {
                if (PageCache->CcdBatchAllowed)
                    status = RcdReadR0CcdBatched98(Unit->IsoR0Handle,
                               Unit->IsoR0Size,
                               (windowStartLba + i) * RCD_SECTOR_SIZE,
                               victim->Data + i * RCD_SECTOR_SIZE,
                               RCD_SECTOR_SIZE, isoPlannedEnd, PageCache);
                else
                    status = RcdReadR0Aligned(Unit->IsoR0Handle,
                               Unit->IsoR0Size,
                               (windowStartLba + i) * RCD_SECTOR_SIZE,
                               victim->Data + i * RCD_SECTOR_SIZE,
                               RCD_SECTOR_SIZE, PageCache);
                if (!NT_SUCCESS(status))
                    break;
                ++filled;
            }
        }
    } else if (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        /* The validated CUE map handles file/track changes and +16/+24
         * payload offsets. Never assume a fixed BIN stride. */
        for (i = 0; i < count; ++i) {
            status = RcdCueReadSectorR098(Unit, Lba + i,
                         victim->Data + i * RCD_SECTOR_SIZE, PageCache);
            if (!NT_SUCCESS(status))
                break;
            ++filled;
        }
    } else if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX) {
        /* Only DPM MDX streaming reaches this path. Populate a bounded
         * decoded-sector window, not a raw byte window: 2144-byte strides
         * and compressed MDX groups cannot be assumed contiguous.
         * Never publish a deliberately unreadable 55h-marked sector. */
        mdx=(PRCD_MDX_RUNTIME)Unit->DiscMap;
        if (!mdx || Unit->IsoR0Handle==0) {
            status=STATUS_DEVICE_NOT_READY;
        } else {
            mdxIo.Handle=Unit->IsoR0Handle;
            mdxIo.FileBytes=Unit->IsoR0Size;
            mdxIo.PageCache=PageCache;
            for (i=0;i<count;++i) {
                PUCHAR sector=victim->Data+i*RCD_SECTOR_SIZE;
                mdxResult=RcdMdxReadSector(&mdx->Image,Lba+i,sector,
                             &mdxIo,RcdMdxRingRead98,RcdMdxInflateRaw);
                if (mdxResult!=RCD_MDX_OK ||
                    RcdSectorErrorMdxCooked(&mdx->Image,sector)) {
                    status=STATUS_UNSUCCESSFUL;
                    break;
                }
                ++filled;
            }
        }
    } else if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) {
        RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)Unit->DiscMap;
        if (!rt || Unit->IsoR0Handle==0) {
            status=STATUS_DEVICE_NOT_READY;
        } else {
            mdxIo.Handle=Unit->IsoR0Handle;
            mdxIo.FileBytes=Unit->IsoR0Size;
            mdxIo.PageCache=PageCache;
            for (i=0;i<count;++i) {
                mdxResult=RcdMultiReadData(rt,Lba+i,
                       victim->Data+i*RCD_SECTOR_SIZE,&mdxIo);
                if (mdxResult!=RCD_MDX_OK) {
                    status=STATUS_UNSUCCESSFUL;
                    break;
                }
                ++filled;
            }
        }
    } else {
        status = STATUS_DEVICE_NOT_READY;
    }

    PageCache->CcdPlanActive = FALSE;

    KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
    if (filled > Lba - windowStartLba) {
#if !RCD_RELEASE_BUILD
        if (PageCache->CpuProfileActive)
            ++PageCache->CpuWindowFills;
#endif
        victim->Target = Target;
        victim->StartLba = windowStartLba;
        victim->Blocks = filled;
        victim->LastUse = ++gRcd98WindowClock;
        victim->Ready = TRUE;
        if (ccdWindow && RCD_CCD_PROFILE_ENABLED98(Target)) {
            profile = &gRcdCcdProfiles[Target];
            ++profile->Fills;
            profile->WindowBlocks += filled;
            ++profile->WindowUsed; /* first sector returned immediately */
            victim->ProfileTracked = TRUE;
            victim->ProfileUsedMask = 1UL;
        }
        /* Publish and take the first sector before another worker can
         * evict this slot for a different target. */
        RcdCpuCopy98(PageCache, Dest, victim->Data +
            (Lba - windowStartLba) * RCD_SECTOR_SIZE, RCD_SECTOR_SIZE);
    }
    victim->Filling = FALSE;
    KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
    /* On an odd ISO LBA, a partially filled window may contain only the
     * preceding sector. Never report success for an unfilled request. */
    /* A protected MDX can have a deliberately unreadable sector *before*
     * the requested one in the same speculative window. Retry only the
     * actual requested LBA, avoiding a false read error for valid data. */
    if ((isoWindow || Unit->MountedImageType==RCD_IMAGE_TYPE_MDX ||
         Unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI) &&
        filled <= Lba - windowStartLba)
        goto Uncached;
    return filled > Lba - windowStartLba ? STATUS_SUCCESS : status;

Uncached:
    /* Cache contention or memory pressure: preserve the D68 page path.
     * ISO can reach here after a direct attempt without a bounce page. */
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_ISO) {
        status = RcdWindowPageReady98(PageCache);
        if (!NT_SUCCESS(status))
            return status;
    }
    if (RcdIsMountedCcd(Unit))
        RcdCcdProfileFallback(Target);
    PageCache->CcdPlanActive =
        (Unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
         PageCache->CcdBatchAllowed);
    PageCache->CcdPlanLastLba = Lba;
    PageCache->CcdPlanTrack = NULL;
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_ISO) {
        if (PageCache->CcdBatchAllowed) {
            isoEnd64 = ((ULONGLONG)Lba + 1UL) *
                       (ULONGLONG)RCD_SECTOR_SIZE;
            isoPlannedEnd = isoEnd64 <= (ULONGLONG)Unit->IsoR0Size ?
                            (ULONG)isoEnd64 : Unit->IsoR0Size;
            return RcdReadR0CcdBatched98(Unit->IsoR0Handle,
                     Unit->IsoR0Size, Lba * RCD_SECTOR_SIZE, Dest,
                     RCD_SECTOR_SIZE, isoPlannedEnd, PageCache);
        }
        return RcdReadR0Aligned(Unit->IsoR0Handle, Unit->IsoR0Size,
                     Lba * RCD_SECTOR_SIZE, Dest, RCD_SECTOR_SIZE,
                     PageCache);
    }
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX) {
        mdx=(PRCD_MDX_RUNTIME)Unit->DiscMap;
        if (!mdx || !Unit->IsoR0Handle) return STATUS_DEVICE_NOT_READY;
        mdxIo.Handle=Unit->IsoR0Handle;
        mdxIo.FileBytes=Unit->IsoR0Size;
        mdxIo.PageCache=PageCache;
        mdxResult=RcdMdxReadSector(&mdx->Image,Lba,Dest,&mdxIo,
                                    RcdMdxRingRead98,RcdMdxInflateRaw);
        if (mdxResult!=RCD_MDX_OK ||
            RcdSectorErrorMdxCooked(&mdx->Image,Dest))
            return STATUS_UNSUCCESSFUL;
        return STATUS_SUCCESS;
    }
    if (Unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) {
        RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)Unit->DiscMap;
        if (!rt || !Unit->IsoR0Handle) return STATUS_DEVICE_NOT_READY;
        mdxIo.Handle=Unit->IsoR0Handle;
        mdxIo.FileBytes=Unit->IsoR0Size;
        mdxIo.PageCache=PageCache;
        mdxResult=RcdMultiReadData(rt,Lba,Dest,&mdxIo);
        return mdxResult==RCD_MDX_OK ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    }
    return RcdCueReadSectorR098(Unit, Lba, Dest, PageCache);

ReleaseVictim:
    if (victim != NULL) {
        KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
        victim->Filling = FALSE;
        victim->Ready = FALSE;
        KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
    }
    if (RcdIsMountedCcd(Unit))
        RcdCcdProfileFallback(Target);
    return status;
}

#include "ISO_WINDOW_COPY.H"

/* Mount/unmount owns the target's file gate. All cache hits copy under
 * gRcd98WindowLock, so detaching an idle slot under that same lock is safe.
 * Free outside the lock to return nonpaged RAM on UNMOUNT/replacement.
 * A slot already reserved by another worker must NOT be detached: it may
 * still carry this target's old tag while its new owner is filling it. */
static VOID
RcdWindowInvalidateTarget98(ULONG Target)
{
    KIRQL oldIrql;
    ULONG i;
    ULONG freeCount;
    PUCHAR toFree[RCD_98_WINDOW_COUNT];

    freeCount = 0;
    KeAcquireSpinLock(&gRcd98WindowLock, &oldIrql);
    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
        if (gRcd98Windows[i].Target == Target) {
            if (gRcd98Windows[i].ProfileTracked &&
                gRcd98Windows[i].Ready &&
                RCD_CCD_PROFILE_ENABLED98(Target)) {
                ++gRcdCcdProfiles[Target].Evictions;
                gRcdCcdProfiles[Target].EvictedUnused +=
                    gRcd98Windows[i].Blocks -
                    RcdCcdProfileCountUsed(
                        gRcd98Windows[i].ProfileUsedMask);
            }
            gRcd98Windows[i].ProfileTracked = FALSE;
            gRcd98Windows[i].Ready = FALSE;
            if (!gRcd98Windows[i].Filling &&
                gRcd98Windows[i].Data != NULL) {
                toFree[freeCount++] = gRcd98Windows[i].Allocation;
                gRcd98Windows[i].Allocation = NULL;
                gRcd98Windows[i].Data = NULL;
                gRcd98Windows[i].CapacityBlocks = 0;
                gRcd98Windows[i].Blocks = 0;
            }
        }
    }
    KeReleaseSpinLock(&gRcd98WindowLock, oldIrql);
    for (i = 0; i < freeCount; ++i)
        ExFreePool(toFree[i]);
}

/* Only after all VMM workers have exited and no cache reader can remain. */
static VOID
RcdWindowFreeAll98(VOID)
{
    ULONG i;
    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
        if (gRcd98Windows[i].Allocation != NULL)
            ExFreePool(gRcd98Windows[i].Allocation);
    }
    RtlZeroMemory(gRcd98Windows, sizeof(gRcd98Windows));
    gRcd98WindowClock = 0;
}

/* D68: ISO and CUE READ(10/12) have ONE deferred data-load path.
 * It neither dereferences an SRB nor waits inside the active IOS call-down.
 * Mount, unmount and all file-handle teardown remain serialized by the
 * existing worker queue.  Win95 is deliberately unchanged. */
#include "..\GENERAL\BUS_SUB_SOURCE.H"
#define RCD_SUB_BUS98 1
#include "..\GENERAL\BUS_SUB_READ.H"
#undef RCD_SUB_BUS98

static NTSTATUS
RcdWorkerAsyncImageRead(PRCD_WORK_ITEM Item)
{
    PRCD_UNIT_STATE unit;
    RCD_R0_PAGE_CACHE pageCache;
    UCHAR sub96[96];
    int qResult;
    ULONG i;
    NTSTATUS status;
    ULONGLONG cpuStart = 0;
    ULONGLONG cpuElapsed;
    ULONGLONG maxElapsed;
    KIRQL cpuIrq;
    PRCD_CPU_PROFILE cpuProfile;
    PUCHAR mdxRawScratch;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT ||
        Item->AsyncBuffer == NULL || Item->AsyncBytes == 0)
        return STATUS_INVALID_PARAMETER;

    unit = &gRcdUnits[Item->Target];
    if (!unit->Active || !unit->MediaPresent)
        return STATUS_DEVICE_NOT_READY;

    RtlZeroMemory(&pageCache, sizeof(pageCache));
    mdxRawScratch = NULL;

    /* DT347 keeps the unit gate for the backing-file READ only.  Do not
     * carry it into the later SCSI-resume/PDR IOS completion task. */
    RcdUnitFileAcquire(Item->Target);
    if (!unit->Active || !unit->MediaPresent) {
        RcdUnitFileRelease(Item->Target);
        return STATUS_DEVICE_NOT_READY;
    }

    if (Item->AsyncSubQuery) {
        qResult=RCD_SUB_Q_OTHER;
        status=Item->AsyncBytes==16?
            RcdBusReadSub(unit,Item->Lba,sub96,&pageCache):
            STATUS_INVALID_PARAMETER;
        if(NT_SUCCESS(status))
            qResult=RcdSubQApplyEx(Item->AsyncBuffer,sub96,Item->Lba,
                                  Item->Blocks!=0);
        RcdQRecordSub(Item->Target,Item->Lba,status,qResult,Item->AsyncBuffer);
        RcdUnitFileRelease(Item->Target);
        if(pageCache.Allocation!=NULL)ExFreePool(pageCache.Allocation);
        return status;
    }

    /* The default/off path has no per-page lock or counter updates. */
#if !RCD_RELEASE_BUILD
    pageCache.ProfileCcd =
        RcdIsMountedCcd(unit) && RCD_CCD_PROFILE_ENABLED98(Item->Target);
#else
    pageCache.ProfileCcd = FALSE;
#endif
    pageCache.ProfileTarget = Item->Target;
    /* DEV20: cooked ISO or mapped CUE/BIN/NRG/CCD/MDS may share the
     * same worker-private aligned IFSMgr blocks. Raw SCSI, CD-DA,
     * compressed MDX and Win95 must remain on their existing paths. */
    pageCache.CcdBatchAllowed =
        (Item->ReadBlockBytes == RCD_SECTOR_SIZE &&
         ((unit->MountedImageType == RCD_IMAGE_TYPE_ISO &&
           unit->IsoR0Handle != 0) ||
          unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN));
    /* DEV24: time only mapped CUE/BIN, NRG and CCD cooked reads.
     * Exclude protected MDS, ISO, raw SCSI, CD-DA, MDX and Win95.
     * File callbacks are timed separately by RCD_CCD_FILE_READ98. */
#if !RCD_RELEASE_BUILD
    pageCache.CpuProfileActive =
        (pageCache.CcdBatchAllowed && RcdCpuIsProfiledMap(unit) &&
         gRcdCpuProfiles[Item->Target].Enabled &&
         gRcdCpuProfiles[Item->Target].TscSupported);
    if (pageCache.CpuProfileActive)
        cpuStart = RcdCpuReadTsc();
#endif
    status = STATUS_SUCCESS;
    if (Item->ReadBlockBytes == 2352UL &&
        unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        for (i = 0; i < Item->Blocks; ++i) {
            status = RcdRawReadSectorR098(unit, Item->Lba + i,
                           Item->AsyncBuffer + i * 2352UL, &pageCache);
            if (!NT_SUCCESS(status)) {
                if (Item->AsyncOwner != NULL) {
                    Item->AsyncOwner->FailureLba = Item->Lba + i;
                    Item->AsyncOwner->FailureLbaValid = TRUE;
                }
                break;
            }
        }
    } else if (Item->ReadBlockBytes == RCD_SECTOR_SIZE &&
       ((unit->MountedImageType == RCD_IMAGE_TYPE_ISO &&
         unit->IsoR0Handle != 0) ||
        unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN ||
        unit->MountedImageType == RCD_IMAGE_TYPE_MDX ||
        unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI)) {
        for (i = 0; i < Item->Blocks; ) {
            /* DPM only affects selected probe reads. Ordinary MDS/MDF
             * transfers may copy already validated contiguous sectors
             * from the published window, exactly like ISO. This avoids
             * repeating 2-KiB copies and window-lock operations for each
             * block of a filesystem READ. The copied prefix never crosses
             * an unreadable sector or an unpublished window boundary. */
            if (unit->MountedImageType == RCD_IMAGE_TYPE_ISO ||
                (unit->MountedImageType == RCD_IMAGE_TYPE_MDX &&
                 unit->DpmEnabled && !Item->DpmTimingRead) ||
                (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
                 unit->DpmEnabled && !Item->DpmTimingRead) ||
                (unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI &&
                 unit->DpmEnabled && !Item->DpmTimingRead)) {
                ULONG copied = RcdWindowCopyCachedIso98(
                    Item->Target, Item->Lba + i, Item->Blocks - i,
                    Item->AsyncBuffer + i * RCD_SECTOR_SIZE);
                if (copied != 0) {
                    i += copied;
                    continue;
                }
            }
            /* Uncompressed MODE1/2048 MDX: combine only the remaining
             * sectors of this same READ. Never prefetch DPM probes,
             * compressed groups or protected physical-stride layouts.
             * Any batch I/O failure falls back to the original sector
             * reader so the old failing LBA / sense semantics survive. */
            if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX &&
                !unit->DpmEnabled && !Item->DpmTimingRead &&
                Item->Blocks - i >= 2 &&
                unit->DiscMap != NULL && unit->IsoR0Handle != 0) {
                PRCD_MDX_RUNTIME mdx = (PRCD_MDX_RUNTIME)unit->DiscMap;
                if (mdx->Image.TableOffset == 0 &&
                    mdx->Image.RawSectorBytes == RCD_SECTOR_SIZE &&
                    mdx->Image.PayloadOffset == 0) {
                    RCD_MDX_READ_CONTEXT mdxIo;
                    ULONG batch = Item->Blocks - i;
                    ULONG j;
                    int mdxCode;
                    if (batch > RCD_MDX_FLAT_BATCH_SECTORS)
                        batch = RCD_MDX_FLAT_BATCH_SECTORS;
                    status = RcdWindowPageReady98(&pageCache);
                    if (NT_SUCCESS(status)) {
                        mdxIo.Handle = unit->IsoR0Handle;
                        mdxIo.FileBytes = unit->IsoR0Size;
                        mdxIo.PageCache = &pageCache;
                        mdxCode = RcdMdxReadFlatBlocks(&mdx->Image,
                                  Item->Lba + i, batch,
                                  Item->AsyncBuffer + i * RCD_SECTOR_SIZE,
                                  &mdxIo, RcdMdxRingRead98);
                        if (mdxCode == RCD_MDX_OK) {
                            for (j = 0; j < batch; ++j) {
                                if (RcdSectorErrorMdxCooked(&mdx->Image,
                                    Item->AsyncBuffer +
                                    (i+j)*RCD_SECTOR_SIZE)) {
                                    status = STATUS_UNSUCCESSFUL;
                                    if (Item->AsyncOwner != NULL) {
                                        Item->AsyncOwner->FailureLba =
                                            Item->Lba+i+j;
                                        Item->AsyncOwner->FailureLbaValid=TRUE;
                                    }
                                    break;
                                }
                            }
                            if (!NT_SUCCESS(status))
                                break;
                            i += batch;
                            continue;
                        }
                    }
                }
            }
            /* Bounded 2144-byte MODE1 MDX batches, only for non-DPM
             * streaming reads. Keep raw SCSI and all protection timing
             * behavior untouched. On a batch transport error, retry
             * through RcdWindowReadSector98 to preserve failing LBA. */
            if (unit->MountedImageType == RCD_IMAGE_TYPE_MDX &&
                !unit->DpmEnabled && !Item->DpmTimingRead &&
                Item->Blocks - i >= 2 && unit->DiscMap != NULL &&
                unit->IsoR0Handle != 0) {
                PRCD_MDX_RUNTIME mdx = (PRCD_MDX_RUNTIME)unit->DiscMap;
                if (mdx->Image.TableOffset == 0 &&
                    mdx->Image.RawSectorBytes == 2144UL &&
                    mdx->Image.SectorBytes == RCD_SECTOR_SIZE &&
                    mdx->Image.PayloadOffset == 0) {
                    ULONG batch = Item->Blocks-i;
                    ULONG j;
                    int mdxCode;
                    RCD_MDX_READ_CONTEXT mdxIo;
                    if (batch > RCD_MDX_STRIDE2144_BATCH_SECTORS)
                        batch = RCD_MDX_STRIDE2144_BATCH_SECTORS;
                    if (mdxRawScratch == NULL)
                        mdxRawScratch = (PUCHAR)ExAllocatePool(NonPagedPool,
                                      RCD_MDX_STRIDE2144_SCRATCH_BYTES);
                    if (mdxRawScratch != NULL) {
                        status = RcdWindowPageReady98(&pageCache);
                        if (NT_SUCCESS(status)) {
                            mdxIo.Handle = unit->IsoR0Handle;
                            mdxIo.FileBytes = unit->IsoR0Size;
                            mdxIo.PageCache = &pageCache;
                            mdxCode = RcdMdxReadStride2144Blocks(
                                &mdx->Image,Item->Lba+i,batch,
                                Item->AsyncBuffer+i*RCD_SECTOR_SIZE,
                                mdxRawScratch,
                                RCD_MDX_STRIDE2144_SCRATCH_BYTES,
                                &mdxIo,RcdMdxRingReadStride2144Batch98);
                            if (mdxCode == RCD_MDX_OK) {
                                for (j = 0; j < batch; ++j) {
                                    if (RcdSectorErrorMdxCooked(&mdx->Image,
                                        Item->AsyncBuffer+
                                        (i+j)*RCD_SECTOR_SIZE)) {
                                        status = STATUS_UNSUCCESSFUL;
                                        if (Item->AsyncOwner != NULL) {
                                            Item->AsyncOwner->FailureLba =
                                                Item->Lba+i+j;
                                            Item->AsyncOwner->
                                                FailureLbaValid = TRUE;
                                        }
                                        break;
                                    }
                                }
                                if (!NT_SUCCESS(status))
                                    break;
                                i += batch;
                                continue;
                            }
                        }
                    }
                }
            }
            status = RcdWindowReadSector98(unit, Item->Target,
                         Item->Lba + i,
                         Item->AsyncBuffer + i * RCD_SECTOR_SIZE,
                         &pageCache, Item->DpmTimingRead);
            if (!NT_SUCCESS(status)) {
                /* A speculative read-ahead failure is not reported here:
                 * this is the block actually requested by READ(10/12).
                 * The loader has no SRB; publish the failed block through
                 * the existing owner before setting AsyncReady. */
                if (Item->AsyncOwner != NULL &&
                    (status == STATUS_UNSUCCESSFUL ||
                     status == STATUS_END_OF_FILE)) {
                    Item->AsyncOwner->FailureLba = Item->Lba + i;
                    Item->AsyncOwner->FailureLbaValid = TRUE;
                }
                break;
            }
            ++i;
        }
    } else {
        status = STATUS_DEVICE_NOT_READY;
    }

#if !RCD_RELEASE_BUILD
    if (pageCache.CpuProfileActive) {
        cpuElapsed = RcdCpuReadTsc() - cpuStart;
        KeAcquireSpinLock(&gRcd98WindowLock, &cpuIrq);
        cpuProfile = &gRcdCpuProfiles[Item->Target];
        if (cpuProfile->Enabled) {
            ++cpuProfile->WorkItems;
            cpuProfile->RequestedSectors += Item->Blocks;
            cpuProfile->DecodedFrames += pageCache.CpuDecodedFrames;
            cpuProfile->FileCalls += pageCache.CpuFileCalls;
            cpuProfile->EdcCalls += pageCache.CpuEdcCalls;
            cpuProfile->CopyCalls += pageCache.CpuCopyCalls;
            cpuProfile->CopyBytes += pageCache.CpuCopyBytes;
            cpuProfile->TrackLookups += pageCache.CpuTrackLookups;
            cpuProfile->WindowHits += pageCache.CpuWindowHits;
            cpuProfile->WindowMisses += pageCache.CpuWindowMisses;
            cpuProfile->WindowFills += pageCache.CpuWindowFills;
            cpuProfile->BatchHits += pageCache.CpuBatchHits;
            cpuProfile->BatchFills += pageCache.CpuBatchFills;
            cpuProfile->BatchReadBytes += pageCache.CpuBatchReadBytes;
            cpuProfile->FallbackReads += pageCache.CpuFallbackReads;
            RcdCpuAddWords(&cpuProfile->TotalCyclesLo,
                             &cpuProfile->TotalCyclesHi, cpuElapsed);
            RcdCpuAddWords(&cpuProfile->FileCyclesLo,
                             &cpuProfile->FileCyclesHi,
                             pageCache.CpuFileCycles);
            RcdCpuAddWords(&cpuProfile->EdcCyclesLo,
                             &cpuProfile->EdcCyclesHi,
                             pageCache.CpuEdcCycles);
            RcdCpuAddWords(&cpuProfile->CopyCyclesLo,
                             &cpuProfile->CopyCyclesHi,
                             pageCache.CpuCopyCycles);
            RcdCpuAddWords(&cpuProfile->TrackCyclesLo,
                             &cpuProfile->TrackCyclesHi,
                             pageCache.CpuTrackCycles);
            maxElapsed = (((ULONGLONG)cpuProfile->MaxWorkCyclesHi) << 32) |
                         cpuProfile->MaxWorkCyclesLo;
            if (cpuElapsed > maxElapsed) {
                cpuProfile->MaxWorkCyclesLo = (ULONG)cpuElapsed;
                cpuProfile->MaxWorkCyclesHi = (ULONG)(cpuElapsed >> 32);
            }
        }
        KeReleaseSpinLock(&gRcd98WindowLock, cpuIrq);
    }
#endif
    RcdUnitFileRelease(Item->Target);
    if (mdxRawScratch != NULL)
        ExFreePool(mdxRawScratch);
    if (pageCache.Allocation != NULL)
        ExFreePool(pageCache.Allocation);
    if (pageCache.CcdBatchAllocation != NULL)
        ExFreePool(pageCache.CcdBatchAllocation);
    if (pageCache.RawFrame != NULL)
        ExFreePool(pageCache.RawFrame);
    return status;
}

/* D68: called for ISO and CUE READ(10/12), before Bus returns AL=1.
 * IOS owns SRB/IOP until the locked PDR finalizer calls IOS callback. */
static NTSTATUS
RcdQueueAsyncImageRead(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks,
                       ULONG BlockBytes, BOOLEAN DpmTimingRead)
{
    PRCD_WORK_ITEM item;
    PRCD_WORK_ITEM readTask;
    PRCD_UNIT_STATE unit;
    KIRQL oldIrql;
    ULONG bytes;

    unit = &gRcdUnits[Target];
    if (Blocks == 0) {
        RcdScsiSuccess(Srb, 0);
        return STATUS_SUCCESS;
    }
    if (!unit->MediaPresent ||
        (unit->MountedImageType == RCD_IMAGE_TYPE_ISO &&
         unit->IsoR0Handle == 0) ||
        (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
         (unit->DiscMap == NULL || unit->CueFileCount == 0)) ||
        ((unit->MountedImageType == RCD_IMAGE_TYPE_MDX ||
          unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) &&
         (unit->DiscMap == NULL || unit->IsoR0Handle == 0))) {
        RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
        return STATUS_DEVICE_NOT_READY;
    }
    if (!RcdScsiRangeFits(Lba, Blocks, unit->SectorCount) ||
        (BlockBytes != RCD_SECTOR_SIZE && BlockBytes != 2352UL) ||
        (BlockBytes == 2352UL && !RcdRawBlockAvailable(unit)) ||
        Blocks > (0xFFFFFFFFUL / BlockBytes)) {
        RcdScsiCheckUnit(Srb, Target, 0x05, 0x21, 0);
        return STATUS_INVALID_PARAMETER;
    }
    bytes = Blocks * BlockBytes;
    if (RcdSrbDataBuffer(Srb) == NULL ||
        RcdSrbDataLength(Srb) < bytes) {
        RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
        return STATUS_INVALID_PARAMETER;
    }
    if (!gRcdWorkerStarted || gRcdWorkerStop ||
        gRcdAsyncNotify == NULL || gRcdAsyncReset == NULL ||
        KeGetCurrentIrql() > APC_LEVEL) {
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_INVALID_DEVICE_STATE;
    }

    item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*item));
    if (item == NULL) {
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(item, sizeof(*item));
    item->AsyncBuffer = (PUCHAR)ExAllocatePool(NonPagedPool, bytes);
    if (item->AsyncBuffer == NULL) {
        ExFreePool(item);
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    item->Type = RcdWorkAsyncScsiResume;
    item->Target = Target;
    item->Srb = Srb; /* identity token only: Worker never dereferences it */
    item->Lba = Lba;
    item->Blocks = Blocks;
    item->AsyncBytes = bytes;
    item->ReadBlockBytes = BlockBytes;
    /* Independent load request, without any IOS/SRB reference, as in DT's
     * read-data task.  Only the subsequent resume task holds the SRB. */
    readTask = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool, sizeof(*readTask));
    if (readTask == NULL) {
        ExFreePool(item->AsyncBuffer);
        ExFreePool(item);
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(readTask, sizeof(*readTask));
    readTask->Type = RcdWorkAsyncImageRead;
    readTask->Target = Target;
    readTask->Lba = Lba;
    readTask->Blocks = Blocks;
    readTask->AsyncBytes = bytes;
    readTask->ReadBlockBytes = BlockBytes;
    readTask->AsyncBuffer = item->AsyncBuffer; /* borrowed; owner frees */
    readTask->AsyncOwner = item;

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdMediaQuiescing[Target] ||
        gRcdAsyncPending[Target] != NULL) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        ExFreePool(item->AsyncBuffer);
        ExFreePool(item);
        ExFreePool(readTask);
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0);
        return STATUS_DEVICE_BUSY;
    }
    gRcdAsyncPending[Target] = item;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
    readTask->DpmTimingRead = DpmTimingRead;
    if (DpmTimingRead)
        readTask->DpmBeginMs = RcdDpmGetTimeMs();
    RcdQueueWork(readTask);
    return STATUS_PENDING;
}

/* READ SUB-CHANNEL has its own 16-byte response, but uses the *same*
 * validated VMM load -> resume -> PDR+20 completion path as READ(10).
 * The loader never touches the IOS-owned SRB. */
#define RCD_ASYNC_SUB_BUS98 1
#include "..\GENERAL\BUS_ASYNC_SUB_POSITION.H"
#undef RCD_ASYNC_SUB_BUS98

/* DT Bus+14D80 shape: PDR calls this at +20 with (Context, Target), after
 * first incrementing SRB+48 to 2.  If data is not ready, leave the count
 * unchanged: the PDR decrements 2->1 and waits for a subsequent notify.
 * When ready, clear request ownership, fill the SRB and signal PDR+28,
 * which sets SRB+48=1 before PDR's decrement permits IOS completion. */
#define RCD_ASYNC_DONE_BUS98 1
#include "..\GENERAL\BUS_ASYNC_COMPLETE.H"
#undef RCD_ASYNC_DONE_BUS98

/* PDR invokes this only after completing IOS's callback; no SRB/IOP pointer
 * is used because IOS may have freed both during the callback. */
static VOID NTAPI
RcdAsyncAck(PVOID Context)
{
    KIRQL oldIrql;

    if (Context != &gRcdBusContext)
        return;
    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdIosCompletionInFlight != 0)
        gRcdIosCompletionInFlight--;
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
}

/* 0.71b Win98 A/B: a ready 2-KiB sector can complete directly with AL=0.
 * No IFSMgr call, pool allocation or VMM queue operation is made on the
 * IOS/PDR call-down stack. The D68 deferred path remains the ONLY miss path.
 *
 * Lock order is gRcdAsyncLock -> gRcd98WindowLock. Writers never acquire
 * gRcdAsyncLock while holding the window lock. A hit is copied and its SRB
 * status finalized before either lock is dropped, so the file cannot be
 * replaced and another IOS request cannot take ownership mid-completion. */
static BOOLEAN
RcdWindowTrySyncRead98(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks)
{
    PRCD_UNIT_STATE unit;
    PRCD_98_READ_WINDOW slot;
    PUCHAR dest;
    KIRQL asyncIrql;
    KIRQL windowIrql;
    ULONG i;
    BOOLEAN hit;

    if (Srb == NULL || Target >= RCD_DT_UNIT_COUNT || Blocks != 1)
        return FALSE;
    dest = (PUCHAR)RcdSrbDataBuffer(Srb);
    if (dest == NULL || RcdSrbDataLength(Srb) < RCD_SECTOR_SIZE)
        return FALSE;
    unit = &gRcdUnits[Target];
    hit = FALSE;

    KeAcquireSpinLock(&gRcdAsyncLock, &asyncIrql);
    if (!gRcdMediaQuiescing[Target] &&
        gRcdAsyncPending[Target] == NULL &&
        gRcdIosCompletionInFlight == 0 &&
        gRcdWorkerStarted && !gRcdWorkerStop &&
        unit->Active && unit->MediaPresent &&
        (unit->MountedImageType == RCD_IMAGE_TYPE_ISO ||
         unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN ||
         (unit->MountedImageType == RCD_IMAGE_TYPE_MDX &&
          unit->DpmEnabled) ||
         unit->MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI) &&
        Lba < unit->SectorCount) {
        KeAcquireSpinLock(&gRcd98WindowLock, &windowIrql);
        for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
            slot = &gRcd98Windows[i];
            if (slot->Ready && !slot->Filling && slot->Data != NULL &&
                slot->Target == Target && Lba >= slot->StartLba &&
                Lba - slot->StartLba < slot->Blocks) {
                RtlCopyMemory(dest, slot->Data +
                    (Lba - slot->StartLba) * RCD_SECTOR_SIZE,
                    RCD_SECTOR_SIZE);
                RcdScsiSuccess(Srb, RCD_SECTOR_SIZE);
                if (slot->ProfileTracked &&
                    RCD_CCD_PROFILE_ENABLED98(Target)) {
                    RcdCcdProfileHitLocked(Target, slot, Lba);
                    ++gRcdCcdProfiles[Target].SyncHits;
                }
                slot->LastUse = ++gRcd98WindowClock;
                hit = TRUE;
                break;
            }
        }
        KeReleaseSpinLock(&gRcd98WindowLock, windowIrql);
    }
    KeReleaseSpinLock(&gRcdAsyncLock, asyncIrql);
    return hit;
}

static NTSTATUS
RcdSubmitReadSync(PVOID Srb, ULONG Target, ULONG Lba, ULONG Blocks,
                  ULONG BlockBytes)
{
    PRCD_WORK_ITEM item;
    NTSTATUS status;
    BOOLEAN dpmTimingRead;

    if (KeGetCurrentIrql() > APC_LEVEL) {
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0x00);
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* Choose once: bulk/contiguous filesystem reads retain the sync
     * cache, while nonlinear single-sector probes retain DPM timing. */
    dpmTimingRead = (Target < RCD_DT_UNIT_COUNT) ?
        RcdDpmReadNeedsTiming(&gRcdUnits[Target], Lba, Blocks) : FALSE;

    /* 0.71b: ready cache hit returns STATUS_SUCCESS / AL=0. Its owner
     * and media gates are checked while completing the SRB synchronously. */
    if (BlockBytes == RCD_SECTOR_SIZE &&
        !dpmTimingRead &&
        RcdWindowTrySyncRead98(Srb, Target, Lba, Blocks))
        return STATUS_SUCCESS;

    /* D68: both formats use identical deferred data loading on misses.
     * No backing file access is allowed on the active IOS call-down stack. */
    if (Target < RCD_DT_UNIT_COUNT &&
        (gRcdUnits[Target].MountedImageType == RCD_IMAGE_TYPE_ISO ||
         gRcdUnits[Target].MountedImageType == RCD_IMAGE_TYPE_CUE_BIN ||
         gRcdUnits[Target].MountedImageType == RCD_IMAGE_TYPE_MDX ||
         gRcdUnits[Target].MountedImageType == RCD_IMAGE_TYPE_MDX_MULTI))
        return RcdQueueAsyncImageRead(Srb, Target, Lba, Blocks,
                                      BlockBytes, dpmTimingRead);

    item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                          sizeof(RCD_WORK_ITEM));
    if (item == NULL) {
        RcdScsiCheckUnit(Srb, Target, 0x04, 0x44, 0x00);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    RtlZeroMemory(item, sizeof(*item));
    item->Type = RcdWorkRead;
    item->Target = Target;
    item->Srb = Srb;
    item->Lba = Lba;
    item->Blocks = Blocks;

    status = RcdSubmitControlWork(item);
    ExFreePool(item);
    return status;
}

static ULONG __stdcall
RcdWorkerThread(PVOID ThreadSlot)
{
    PRCD_WORK_ITEM item;
    PLIST_ENTRY entry;
    KIRQL oldIrql;
    ULONG i;
    ULONG threadHandle;
    PUCHAR cueScratch;

    /* Each worker owns its own CUE scratch, never shared between workers. */
    cueScratch = NULL;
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

            if (item == NULL) {
                break;
            }

            /* DT347 Bus+14BE5: a null-handler queue item is the exit
             * command.  Ours has a dedicated type instead of a handler
             * pointer.  RcdStopWorker owns this stack item until TCB=0. */
            if (item->Type == RcdWorkStop)
                goto WorkerExit;

            if (item->Type == RcdWorkMount) {
                item->Status = RcdWorkerMount(item);
            } else if (item->Type == RcdWorkMountDisc) {
                item->Status = RcdWorkerMountDisc(item);
            } else if (item->Type == RcdWorkMountMdx) {
                item->Status = RcdWorkerMountMdx(item);
            } else if (item->Type == RcdWorkMountMdxMulti) {
                item->Status = RcdWorkerMountMdxMulti(item);
            } else if (item->Type == RcdWorkUnmount) {
                item->Status = RcdWorkerUnmount(item);
            } else if (item->Type == RcdWorkScsiEject) {
                /* EJECT was admitted and reserved gRcdMediaControlBusy on
                 * the IOS stack. As with explicit UNMOUNT, notify IOS while
                 * old backing handles still exist. Never wait for an item
                 * queued to this same VMM worker or free backing after
                 * a failed IOS notification. */
                if (!RcdBeginMediaQuiesce98(item->Target)) {
                    item->Status = STATUS_DEVICE_BUSY;
                } else {
                    if (!RcdWaitMediaDrain98(item->Target)) {
                        item->Status = STATUS_DEVICE_BUSY;
                    } else if (!RcdNotifyMediaChange(item->Target, 0)) {
                        item->Status = STATUS_DEVICE_NOT_READY;
                    } else {
                        RcdAudioResetTarget(item->Target);
                        item->Status = RcdWorkerUnmount(item);
                        if (NT_SUCCESS(item->Status))
                            InterlockedExchange((PLONG)&gRcdPreventRemoval[item->Target], 0);
                    }
                    RcdEndMediaQuiesce98(item->Target);
                }
                InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
            } else if (item->Type == RcdWorkRead) {
                item->Status = RcdWorkerRead(item, &cueScratch);
            } else if (item->Type == RcdWorkAsyncImageRead) {
                PRCD_WORK_ITEM owner = item->AsyncOwner;
                NTSTATUS readStatus = RcdWorkerAsyncImageRead(item);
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
                /* The load task owns no SRB and no result memory.  Queue a
                 * separate resume request, preserving file-I/O ordering. */
                ExFreePool(item);
                owner->Status = readStatus;
                InterlockedExchange((PLONG)&owner->AsyncReady, 1);
                RcdQueueResumeWork(owner);
                continue;
            } else if (item->Type == RcdWorkAsyncScsiResume) {
                /* The PDR calls Bus finalize, which frees this item. */
                gRcdAsyncNotify(&gRcdBusContext, item->Srb);
                continue;
            } else {
                item->Status = STATUS_INVALID_PARAMETER;
            }

            /* Validation failure: signal stage to avoid blocking MOUNT. */
            if (item->MountReplace && !item->MountReady &&
                item->WaitForCompletion)
                KeSetEvent(&item->MountReadyEvent, IO_NO_INCREMENT, FALSE);
            if (item->WaitForCompletion) {
                KeSetEvent(&item->DoneEvent, IO_NO_INCREMENT, FALSE);
            } else {
                ExFreePool(item);
            }
        }
    }

WorkerExit:
    if (cueScratch != NULL) {
        ExFreePool(cueScratch);
        cueScratch = NULL;
    }
    /* All four workers may have been reading independent units.  Do not
     * close their common backing handles when the FIRST worker exits.
     * Only the LAST worker (after its own queued work has completed) does
     * the D73U4 cleanup in the same VMM context as before. */
    if (InterlockedDecrement((PLONG)&gRcdVmmWorkersLive) == 0) {
        for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
            if (gRcdUnits[i].IsoHandle != NULL) {
                ZwClose(gRcdUnits[i].IsoHandle);
                gRcdUnits[i].IsoHandle = NULL;
            }
            if (gRcdUnits[i].IsoR0Handle != 0 && gRcdFileClose != NULL)
                (VOID)gRcdFileClose(gRcdUnits[i].IsoR0Handle);
            gRcdUnits[i].IsoR0Handle = 0;
            gRcdUnits[i].IsoR0Size = 0;
            (VOID)KeWaitForSingleObject(&gRcdCueGate, Executive, KernelMode,
                                         FALSE, NULL);
            RcdCloseCueFiles98(&gRcdUnits[i]);
            RcdFreeDiscMap(i);
            gRcdUnits[i].MountedImageType = 0;
            gRcdUnits[i].MediaPresent = 0;
            gRcdUnits[i].SectorCount = 0;
            gRcdUnits[i].ReadBlockBytes = RCD_SECTOR_SIZE;
            gRcdUnits[i].MountedPath[0] = 0;
            KeSetEvent(&gRcdCueGate, IO_NO_INCREMENT, FALSE);
        }
    }
    /* DT347 Bus+14BE5: the worker, not its naked caller, owns this exact
     * stdcall stack argument.  It returns the original TCB through EAX.
     * The naked thunk then calls VMMTerminateThread with EDI = EAX. */
    threadHandle = *(volatile ULONG *)ThreadSlot;
    *(volatile ULONG *)ThreadSlot = 0;
    return threadHandle;
}

static NTSTATUS
RcdStartWorker(VOID)
{
    ULONG i;
    ULONG threadHandle;

    if (gRcdWorkerStarted) {
        return STATUS_SUCCESS;
    }

    /* Initialize shared inflater tables before any worker can read. */
    if (!RcdMdxInitInflate())
        return STATUS_INSUFFICIENT_RESOURCES;
    InitializeListHead(&gRcdWorkQueue);
    KeInitializeSpinLock(&gRcdWorkLock);
    gRcdWorkerStop = FALSE;
    gRcdVmmWorkersCreated = 0;
    gRcdVmmWorkersLive = 0;
    RtlZeroMemory((PVOID)gRcdVmmThreadHandle,
                  sizeof(gRcdVmmThreadHandle));

    gRcdVmmSemaphore = RcdVmmCreateSemaphore();
    if (gRcdVmmSemaphore == 0) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    for (i = 0; i < RCD_VMM_WORKER_COUNT; i++) {
        threadHandle = RcdVmmCreateThread((PVOID)&gRcdVmmThreadHandle[i]);
        if (threadHandle == 0) {
            /* A partial start must retire EVERY created VMM thread before
             * destroying the semaphore or unloading its entry thunk. */
            if (gRcdVmmWorkersCreated != 0) {
                gRcdWorkerStarted = TRUE;
                RcdStopWorker();
            } else {
                RcdVmmDestroySemaphore(gRcdVmmSemaphore);
                gRcdVmmSemaphore = 0;
            }
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        gRcdVmmThreadHandle[i] = threadHandle;
        InterlockedIncrement((PLONG)&gRcdVmmWorkersLive);
        gRcdVmmWorkersCreated++;
        RcdVmmBoostThread(threadHandle);
    }
    gRcdWorkerStarted = TRUE;
    return STATUS_SUCCESS;
}

static VOID
RcdStopWorker(VOID)
{
    RCD_STOP_ITEM stopItems[RCD_VMM_WORKER_COUNT];
    LARGE_INTEGER delay;
    ULONG i;

    if (!gRcdWorkerStarted) {
        return;
    }

    /* One stack-owned sentinel per live worker, all in the same FIFO.
     * Each worker exits after consuming exactly one sentinel.  The entire
     * array stays valid until ALL VMM TCB slots have been cleared by their
     * own D73U4 termination thunks.  Preserve the proven delay-based stop;
     * never wait for a kernel KEVENT signalled from this VMM context. */
    RtlZeroMemory(stopItems, sizeof(stopItems));
    gRcdWorkerStop = TRUE;
    for (i = 0; i < gRcdVmmWorkersCreated; i++) {
        stopItems[i].Type = RcdWorkStop;
        RcdQueueWork((PRCD_WORK_ITEM)&stopItems[i]);
    }
    delay.QuadPart = -10000;
    for (;;) {
        for (i = 0; i < gRcdVmmWorkersCreated; i++) {
            if (gRcdVmmThreadHandle[i] != 0)
                break;
        }
        if (i == gRcdVmmWorkersCreated)
            break;
        (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    RcdVmmDestroySemaphore(gRcdVmmSemaphore);
    gRcdVmmSemaphore = 0;
    gRcdVmmWorkersCreated = 0;
    gRcdWorkerStarted = FALSE;
    RcdWindowFreeAll98();
}

/* D73U: isolate worker shutdown from the Win98 PnP removal stack.
 * An uninstall with no remaining virtual targets can retire the VMM worker
 * through the existing shutdown procedure BEFORE ConfigMgr starts removing
 * the IOS child and RCDBUS parent.  On a hung build this deliberately makes
 * the last printed Uninstall stage distinguish worker shutdown from PnP.
 * Do not touch PDR/IOS callbacks or the running-data-read path. */
static NTSTATUS
RcdQuiesceWorkerForUninstall(VOID)
{
    KIRQL oldIrql;
    ULONG i;

    KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
    if (gRcdActiveUnitCount != 0 ||
        gRcdIosCompletionInFlight != 0) {
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
        return STATUS_DEVICE_BUSY;
    }
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
        if (gRcdAsyncPending[i] != NULL) {
            KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);
            return STATUS_DEVICE_BUSY;
        }
    }
    KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

    RcdStopWorker();
    return STATUS_SUCCESS;
}

#if !RCD_RELEASE_BUILD
/* dev5: count all recognized READ opcodes, retain only failed CDBs.
 * The fixed-size ring is armed explicitly by SCICLEAR, off after reboot.
 * No IO, heap allocation or PDR/IOS ownership change occurs here. */
static VOID
RcdScsiProbeCommand(UCHAR Opcode, ULONG Target,
                    const UCHAR *Cdb, UCHAR CdbLength)
{
    KIRQL irq;
    ULONG sequence;
    ULONG i;
    PRCD_SCSI_PROBE_SPECIAL_ENTRY e;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock, &irq);
    if (gRcdScsiProbe.Enabled) {
        ++gRcdScsiProbe.TotalCommands;
        ++gRcdScsiProbe.OpcodeCounts[Opcode];
        /* Keep the complete CDBs for TOC/MODE SENSE even when they
         * succeed. Four of each occur in the recorded game session;
         * neither response nor SRB status is changed or retained here. */
        if ((Opcode == 0x43 || Opcode == 0x5A) &&
            Cdb != NULL && CdbLength != 0) {
            sequence = ++gRcdScsiProbe.SpecialCommands;
            e = &gRcdScsiProbe.Special[(sequence - 1UL) %
                                       RCD_SCSI_PROBE_SPECIAL_SLOTS];
            RtlZeroMemory(e, sizeof(*e));
            e->Sequence = sequence;
            e->Target = Target;
            if (CdbLength > RCD_SCSI_PROBE_CDB_BYTES)
                CdbLength = (UCHAR)RCD_SCSI_PROBE_CDB_BYTES;
            e->CdbLength = CdbLength;
            for (i = 0; i < CdbLength; ++i)
                e->Cdb[i] = Cdb[i];
        }
        switch (Opcode) {
        case 0x28:
            ++gRcdScsiProbe.Read10;
            if (Target < RCD_DT_UNIT_COUNT &&
                gRcdUnits[Target].ReadBlockBytes == 2352UL)
                ++gRcdScsiProbe.Read10Raw2352;
            else if (Target < RCD_DT_UNIT_COUNT &&
                     (gRcdUnits[Target].ReadBlockBytes == 2048UL ||
                      gRcdUnits[Target].ReadBlockBytes == 0))
                ++gRcdScsiProbe.Read10Cooked2048;
            else
                ++gRcdScsiProbe.Read10OtherMode;
            break;
        case 0xA8: ++gRcdScsiProbe.Read12; break;
        case 0xBE: ++gRcdScsiProbe.ReadCd; break;
        case 0xB9: ++gRcdScsiProbe.ReadCdMsf; break;
        case 0x42: ++gRcdScsiProbe.ReadSubChannel; break;
        default: ++gRcdScsiProbe.OtherCommands; break;
        }
    }
    KeReleaseSpinLock(&gRcdScsiProbeLock, irq);
}

static VOID
RcdScsiProbeBadEdc(ULONG Lba)
{
    KIRQL irq;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock, &irq);
    if (gRcdScsiProbe.Enabled) {
        ++gRcdScsiProbe.BadEdcDetections;
        gRcdScsiProbe.LastBadEdcLba = Lba;
    }
    KeReleaseSpinLock(&gRcdScsiProbeLock, irq);
}

static VOID
RcdScsiProbeIntegrity(BOOLEAN Raw, int Result)
{
    KIRQL irq;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock,&irq);
    if (gRcdScsiProbe.Enabled) {
        if (Raw) {
            ++gRcdScsiProbe.CheckedRaw;
            if (Result == RCD_CD_BAD_EDC) ++gRcdScsiProbe.BadEdcRaw;
            if (Result == RCD_CD_BAD_ECC) ++gRcdScsiProbe.BadEccRaw;
            if (Result == RCD_CD_UNCHECKED) ++gRcdScsiProbe.UncheckedRaw;
        } else {
            ++gRcdScsiProbe.CheckedCooked;
            if (Result == RCD_CD_BAD_EDC) ++gRcdScsiProbe.BadEdcCooked;
            if (Result == RCD_CD_BAD_ECC) ++gRcdScsiProbe.BadEccCooked;
            if (Result == RCD_CD_UNCHECKED) ++gRcdScsiProbe.UncheckedCooked;
        }
    }
    KeReleaseSpinLock(&gRcdScsiProbeLock,irq);
}

static VOID
RcdScsiProbeMapHit(VOID)
{
    KIRQL irq;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock,&irq);
    if (gRcdScsiProbe.Enabled) ++gRcdScsiProbe.MdsErrorMapHits;
    KeReleaseSpinLock(&gRcdScsiProbeLock,irq);
}

static VOID
RcdScsiProbeLegacyBatch(VOID)
{
    KIRQL irq;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock,&irq);
    if (gRcdScsiProbe.Enabled) ++gRcdScsiProbe.LegacyBatchReads;
    KeReleaseSpinLock(&gRcdScsiProbeLock,irq);
}

static VOID
RcdScsiProbeAsyncMediumError(ULONG Lba)
{
    KIRQL irq;
    if (!gRcdScsiProbe.Enabled) return;
    KeAcquireSpinLock(&gRcdScsiProbeLock,&irq);
    if (gRcdScsiProbe.Enabled) {
        ++gRcdScsiProbe.ReturnedMediumErrors;
        gRcdScsiProbe.LastReturnedBadLba=Lba;
    }
    KeReleaseSpinLock(&gRcdScsiProbeLock,irq);
}

/* dev12: snapshot MODE SELECT data-out before the command handler can
 * zero SRB.DataTransferLength on CHECK CONDITION. No data is modified,
 * no pointers are kept, and the disabled probe performs no buffer read. */
static ULONG
RcdScsiProbeReadModeSelect(PVOID Srb, PUCHAR Snapshot)
{
    PUCHAR p;
    PUCHAR params;
    ULONG length;

    if (!gRcdScsiProbe.Enabled || Srb == NULL || Snapshot == NULL)
        return 0;
    p = (PUCHAR)Srb;
    if (p[RCD_SRB_CDB_LENGTH_OFFSET] < 6 ||
        p[RCD_SRB_CDB_OFFSET] != 0x15)
        return 0;
    params = (PUCHAR)RcdSrbDataBuffer(Srb);
    if (params == NULL)
        return 0;
    length = RcdSrbDataLength(Srb);
    if (length > (ULONG)p[RCD_SRB_CDB_OFFSET + 4])
        length = (ULONG)p[RCD_SRB_CDB_OFFSET + 4];
    if (length > RCD_SCSI_PROBE_PARAM_BYTES)
        length = RCD_SCSI_PROBE_PARAM_BYTES;
    if (length != 0)
        RtlCopyMemory(Snapshot, params, length);
    return length;
}

static VOID
RcdScsiProbeFailure(PVOID Srb, ULONG Target, NTSTATUS Status, BOOLEAN Async,
                    const UCHAR *Params, ULONG ParamLength)
{
    PUCHAR p;
    PUCHAR cdb;
    UCHAR length;
    ULONG i;
    ULONG sequence;
    KIRQL irq;
    PRCD_SCSI_PROBE_ENTRY e;

    if (!gRcdScsiProbe.Enabled || Srb == NULL) return;
    p = (PUCHAR)Srb;
    cdb = p + RCD_SRB_CDB_OFFSET;
    length = p[RCD_SRB_CDB_LENGTH_OFFSET];
    if (length > RCD_SCSI_PROBE_CDB_BYTES)
        length = (UCHAR)RCD_SCSI_PROBE_CDB_BYTES;
    KeAcquireSpinLock(&gRcdScsiProbeLock, &irq);
    if (gRcdScsiProbe.Enabled) {
        if (Async) ++gRcdScsiProbe.AsyncFailures;
        else ++gRcdScsiProbe.SyncFailures;
        sequence = ++gRcdScsiProbe.TotalFailures;
        e = &gRcdScsiProbe.Failures[(sequence - 1UL) %
                                    RCD_SCSI_PROBE_SLOTS];
        RtlZeroMemory(e, sizeof(*e));
        e->Sequence = sequence;
        e->Target = Target;
        e->NtStatus = (ULONG)Status;
        e->SrbStatus = p[RCD_SRB_STATUS_OFFSET];
        e->ScsiStatus = p[RCD_SRB_SCSI_STATUS_OFFSET];
        e->CdbLength = length;
        e->Lba = 0xFFFFFFFFUL;
        if (length >= 6 &&
            (cdb[0] == 0x28 || cdb[0] == 0xA8 || cdb[0] == 0xBE))
            e->Lba = RcdGetBe32(cdb + 2);
        for (i = 0; i < length; ++i)
            e->Cdb[i] = cdb[i];
        if (length >= 6 && cdb[0] == 0x15 && Params != NULL) {
            if (ParamLength > RCD_SCSI_PROBE_PARAM_BYTES)
                ParamLength = RCD_SCSI_PROBE_PARAM_BYTES;
            e->ParameterLength = ParamLength;
            for (i = 0; i < ParamLength; ++i)
                e->Parameters[i] = Params[i];
        }
    }
    KeReleaseSpinLock(&gRcdScsiProbeLock, irq);
}

/* DEV25: separate ring, no allocation and no IOS/PDR ownership changes.
 * The MODE SELECT parameter copy is taken before RcdHandleScsi can
 * change SRB transfer length. The exact 10-byte READ CDB is retained. */
static ULONG
RcdReadTraceStartSrb(PVOID Srb, ULONG Target,
                     const UCHAR *Params, ULONG ParamLength)
{
    PUCHAR p;
    PUCHAR cdb;
    ULONG requested;
    ULONG mode;
    ULONG sequence;
    KIRQL irq;

    if (!gRcdReadTrace.Enabled || Srb == NULL || Target >= RCD_DT_UNIT_COUNT)
        return 0;
    p = (PUCHAR)Srb;
    cdb = p + RCD_SRB_CDB_OFFSET;
    requested = 0xFFFFFFFFUL;
    if (cdb[0] == 0x15 && Params != NULL && ParamLength == 12 &&
        Params[3] == 8)
        requested = ((ULONG)Params[9] << 16) |
                    ((ULONG)Params[10] << 8) | Params[11];
    mode = gRcdUnits[Target].ReadBlockBytes;
    KeAcquireSpinLock(&gRcdReadTraceLock, &irq);
    sequence = RcdReadTraceBegin(&gRcdReadTrace, Target, cdb,
                                p[RCD_SRB_CDB_LENGTH_OFFSET],
                                mode, requested);
    KeReleaseSpinLock(&gRcdReadTraceLock, irq);
    return sequence;
}

static VOID
RcdReadTraceFinishSrb(ULONG Sequence, PVOID Srb, ULONG Target,
                      NTSTATUS Status, ULONG FailureLba, BOOLEAN Async)
{
    PUCHAR p;
    UCHAR key, asc, ascq;
    KIRQL irq;
    if (Sequence == 0 || Srb == NULL || Target >= RCD_DT_UNIT_COUNT)
        return;
    p = (PUCHAR)Srb;
    key = asc = ascq = 0;
    if (!NT_SUCCESS(Status) ||
        p[RCD_SRB_SCSI_STATUS_OFFSET] != RCD_SCSI_STATUS_GOOD) {
        key = gRcdUnits[Target].SenseKey;
        asc = gRcdUnits[Target].SenseAsc;
        ascq = gRcdUnits[Target].SenseAscq;
        if (p[RCD_SRB_CDB_OFFSET] == 0x28 &&
            FailureLba == 0xFFFFFFFFUL &&
            gRcdUnits[Target].SenseInformationValid)
            FailureLba = gRcdUnits[Target].SenseInformationLba;
    }
    KeAcquireSpinLock(&gRcdReadTraceLock, &irq);
    RcdReadTraceComplete(&gRcdReadTrace, Sequence,
                         gRcdUnits[Target].ReadBlockBytes, (ULONG)Status,
                         p[RCD_SRB_STATUS_OFFSET],
                         p[RCD_SRB_SCSI_STATUS_OFFSET], key, asc, ascq,
                         FailureLba, Async ? 1 : 0);
    KeReleaseSpinLock(&gRcdReadTraceLock, irq);
}

#endif

/*
 * Capture a small selected set of CD/MMC commands at the existing SRB
 * dispatch boundary, without changing the SRB status or SCSI response.
 * ValidBytes is limited by SRB.Length; never read past the actual SRB.
 */
/* The D9 CDB recording path is obsolete in the 0.70 release. */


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
/* The D10 subchannel trace was observational; it is not needed for CDDA. */

/* Returns FALSE when no service is registered, never returns success for
 * real PLAY when the consumer is missing. */
#define RCD_SCSI_EJECT_BUS98 1
#include "..\GENERAL\BUS_AUDIO_QUEUE.H"
#undef RCD_SCSI_EJECT_BUS98

/* 0.82gd2: common dispatcher; platform-specific statements are
 * selected at preprocessing, before compilation. */
#define RCD_GENERAL_BUS98 1
#include "..\GENERAL\BUS_SCSI_DISPATCH.H"
#undef RCD_GENERAL_BUS98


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
    UCHAR modeSelectParams[RCD_SCSI_PROBE_PARAM_BYTES];
    ULONG modeSelectParamLength;
    ULONG traceSequence;
    NTSTATUS status;
    KIRQL traceIrql;
    PRCD_WORK_ITEM traceItem;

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
     * CD-ROM targets currently exist.  First installation may briefly
     * publish target 0; after bootstrap cleanup, reboot starts with none.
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

    /* Synchronous no-media and non-READ commands still finish with AL=0.
     * D33 ISO READ may instead return STATUS_PENDING / AL=1, leaving the
     * original IOS IOP owned by PDR until its deferred completion. */
    RcdScsiProbeCommand(p[RCD_SRB_CDB_OFFSET], p[0x06],
                        p + RCD_SRB_CDB_OFFSET,
                        p[RCD_SRB_CDB_LENGTH_OFFSET]);
    modeSelectParamLength = RcdScsiProbeReadModeSelect(Srb, modeSelectParams);
    traceSequence = RcdReadTraceStartSrb(Srb, p[0x06],
                                        modeSelectParams, modeSelectParamLength);
    /* Block new media-dependent calls while a transaction retires the
     * previous disc.  Count already admitted commands which may access
     * DiscMap/TOC, independently of the deferred PDR/IOS ownership. */
    KeAcquireSpinLock(&gRcdAsyncLock, &traceIrql);
    if (gRcdMediaQuiescing[p[0x06]]) {
        KeReleaseSpinLock(&gRcdAsyncLock, traceIrql);
        if (RcdMmcDuringMediaUpdate(p[RCD_SRB_CDB_OFFSET])) {
            status = RcdHandleScsi(Srb, p[0x06]);
        } else {
            RcdScsiCheckUnit(Srb, p[0x06], 0x02, 0x3A, 0x00);
            status = STATUS_DEVICE_NOT_READY;
        }
    } else {
        ++gRcdScsiActive[p[0x06]];
        KeReleaseSpinLock(&gRcdAsyncLock, traceIrql);
        status = RcdHandleScsi(Srb, p[0x06]);
        KeAcquireSpinLock(&gRcdAsyncLock, &traceIrql);
        --gRcdScsiActive[p[0x06]];
        KeReleaseSpinLock(&gRcdAsyncLock, traceIrql);
    }
    /* D34: Bus has submitted a private request; PDR holds the IOS IOP
     * until its own completion-state check permits the final callback. */
    if (status == STATUS_PENDING) {
        /* One outstanding deferred owner per target, guarded by the
         * established async lock. PDR cannot finalize before return. */
        if (traceSequence != 0) {
            KeAcquireSpinLock(&gRcdAsyncLock, &traceIrql);
            traceItem = gRcdAsyncPending[p[0x06]];
            if (traceItem != NULL && traceItem->Srb == Srb)
                traceItem->TraceSequence = traceSequence;
            KeReleaseSpinLock(&gRcdAsyncLock, traceIrql);
        }
        bus->LastBackendStatus = STATUS_PENDING;
        return 1;
    }
    RcdReadTraceFinishSrb(traceSequence, Srb, p[0x06], status,
                          0xFFFFFFFFUL, FALSE);
    if (!NT_SUCCESS(status))
        RcdScsiProbeFailure(Srb, p[0x06], status, FALSE,
                            modeSelectParams, modeSelectParamLength);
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
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = (PRCD_PDR_TRACE_SNAPSHOT)Interface->Callback34;
#endif
    gRcdGetDriveLetter = (PRCD_GET_DRIVE_LETTER)Interface->PdrCallback0C;
    gRcdFileOpen = (PRCD_FILE_OPEN)Interface->PdrCallback10;
    gRcdFileRead = (PRCD_FILE_READ)Interface->Reserved14;
    gRcdFileClose = (PRCD_FILE_CLOSE)Interface->Reserved18;
    gRcdAsyncNotify = (PRCD_PDR_ASYNC_COUNT)Interface->Reserved2C;
    gRcdAsyncReset = (PRCD_PDR_ASYNC_COUNT)Interface->Reserved28;

    /* D34: recovered DT completion callback is at +20h.  Preserve the
     * PDR callbacks at +28h/+2Ch and move our drive-letter extension to
     * +24h; those contracts must never share a slot. */
    Interface->ScsiDispatch    = (PVOID)RcdScsiDispatch;
    Interface->Callback20      = (PVOID)RcdAsyncCheck;
    Interface->Callback24      = (PVOID)RcdGetDesiredLetter;
    /* +28/+2C are original-shape PDR reset and notify callbacks. */
    Interface->Reserved30      = (PVOID)RcdAsyncAck;
    /* +34 remains reserved; no production consumer. */
    gRcdRemoveTarget = (PRCD_REMOVE_TARGET)Interface->Callback38;
    Interface->Callback38      = NULL;
    gRcdAddTarget = (PRCD_REMOVE_TARGET)Interface->Callback3C;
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
    gRcdMediaControlBusy = 0;
    gRcdRemovePollBusy = 0;
    gRcdRemoveToken = 0;
    gRcdRemoveResult = 0;
    gRcdAddPollBusy = 0;
    gRcdAddToken = 0;
    gRcdAddResult = 0;
    gRcdAddUnitIndex = RCD_TARGET_DEFAULT;
    gRcdRemoveTarget = NULL;
    gRcdAddTarget = NULL;
    RtlZeroMemory((PVOID)gRcdPreventRemoval, sizeof(gRcdPreventRemoval));
    RtlZeroMemory(&gRcdDiag, sizeof(gRcdDiag));
    /* 0.66A7 D1: no new Win95 NTKERN imports; 0 is unlocked spinlock. */
#if !RCD_RELEASE_BUILD
    gRcdAudioLogLock = 0;
    RtlZeroMemory(&gRcdAudioLog, sizeof(gRcdAudioLog));
    gRcdAudioLog.Version = RCD_AUDIO_LOG_VERSION;
    gRcdScsiProbeLock = 0;
    RtlZeroMemory(&gRcdScsiProbe, sizeof(gRcdScsiProbe));
    gRcdScsiProbe.Version = RCD_SCSI_PROBE_VERSION;
    gRcdReadTraceLock = 0;
    RtlZeroMemory(&gRcdReadTrace, sizeof(gRcdReadTrace));
    gRcdReadTrace.Version = RCD_READ_TRACE_VERSION;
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
    gRcdAsyncNotify = NULL;
    gRcdAsyncReset = NULL;
    KeInitializeSpinLock(&gRcdAsyncLock);
#if !RCD_RELEASE_BUILD
    KeInitializeSpinLock(&gRcdQLock);
    RtlZeroMemory(gRcdQStats, sizeof(gRcdQStats));
#endif
    KeInitializeSpinLock(&gRcd98WindowLock);
    RtlZeroMemory(gRcd98Windows, sizeof(gRcd98Windows));
    gRcd98WindowClock = 0;
    RtlZeroMemory(gRcdAsyncPending, sizeof(gRcdAsyncPending));
    gRcdIosCompletionInFlight = 0;
    RtlZeroMemory(gRcdMediaQuiescing, sizeof(gRcdMediaQuiescing));
    RtlZeroMemory(gRcdScsiActive, sizeof(gRcdScsiActive));
#if !RCD_RELEASE_BUILD
    gRcdPdrTraceSnapshot = NULL;
#endif
    gRcdGetDriveLetter = NULL;
    gRcdAdapterPresent = TRUE;
    /* Startup topology is decided below by the first-install marker. */
    gRcdActiveUnitCount = 0;
    KeInitializeEvent(&gRcdCueGate, SynchronizationEvent, TRUE);
    RtlZeroMemory(gRcdUnits, sizeof(gRcdUnits));
    for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
#if !RCD_RELEASE_BUILD
        gRcdQStats[i].Version = RCD_Q_STATUS_VERSION;
        gRcdQStats[i].Target = i;
#endif
        gRcdUnitFileGate[i].Busy = 0;
        gRcdUnitFileGate[i].Waiters = 0;
        KeInitializeEvent(&gRcdUnitFileGate[i].Available,
                          SynchronizationEvent, FALSE);
        gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;
        gRcdUnits[i].SenseKey = 0x02;
        gRcdUnits[i].SenseAsc = 0x3A;
        gRcdUnits[i].SenseAscq = 0x00;
        gRcdUnits[i].SenseInformationValid = FALSE;
        gRcdUnits[i].SenseInformationLba = 0;
    }

    /* First installation only: expose a temporary target so IOS can finish
     * the same PDR discovery sequence as the proven D49 build.  The installer
     * removes it after PDR readiness, persisting DriveConfig with mask 0.
     * On later boots, the mere presence of valid DriveConfig suppresses all
     * virtual targets, even if an older release stored an active mask. */
    configStatus = RcdOpenConfigKey(RegistryPath);
    if (NT_SUCCESS(configStatus)) {
        configStatus = RcdLoadPersistentConfig();
    }
    if (NT_SUCCESS(configStatus)) {
        gRcdActiveUnitCount = 0;
        for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
            gRcdUnits[i].Active = 0;
            gRcdUnits[i].DesiredLetter = RCD_LETTER_AUTO;
        }
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: D53 DriveConfig present; no startup CD-ROMs\n");
#else
((void)0);
#endif
    } else {
        gRcdUnits[0].Active = 1;
        gRcdActiveUnitCount = 1;
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: D53 initial IOS bootstrap target; DriveConfig unavailable %08lX\n",
                 configStatus);
#else
((void)0);
#endif
    }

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
    (VOID)RcdCreateControlDevice(DriverObject);

    return STATUS_SUCCESS;
}


#include "..\GENERAL\BUS_CONTROL_DEVICE.H"


static NTSTATUS
RcdAddDevice(PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT PhysicalDeviceObject)
{
    NTSTATUS status;
    PDEVICE_OBJECT fdo = NULL;
    PRCD_DEVICE_EXTENSION ext;

    status = IoCreateDevice(
        DriverObject,
        sizeof(RCD_DEVICE_EXTENSION),
        NULL,
        FILE_DEVICE_UNKNOWN,
        0,
        FALSE,
        &fdo
        );

    if (!NT_SUCCESS(status)) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: IoCreateDevice(FDO) failed %08lX\n", status);
#else
((void)0);
#endif
        return status;
    }

    ext = (PRCD_DEVICE_EXTENSION)fdo->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));

    ext->Signature = RCD_BUS_SIGNATURE;
    ext->Kind = RCD_KIND_FDO;
    ext->Self = fdo;
    ext->PhysicalDeviceObject = PhysicalDeviceObject;
    ext->LowerDeviceObject = IoAttachDeviceToDeviceStack(fdo, PhysicalDeviceObject);

    if (ext->LowerDeviceObject == NULL) {
#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: IoAttachDeviceToDeviceStack failed\n");
#else
((void)0);
#endif
        IoDeleteDevice(fdo);
        return STATUS_UNSUCCESSFUL;
    }

    /* Win98/ME WDM drivers must remain pageable for power IRPs. */
    fdo->Flags |= DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;

    gRcdBusContext.FunctionalDeviceObject = fdo;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: AddDevice FDO=%08lX PDO=%08lX lower=%08lX\n",
             (ULONG)fdo,
             (ULONG)PhysicalDeviceObject,
             (ULONG)ext->LowerDeviceObject);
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
        sizeof(RCD_DEVICE_EXTENSION),
        NULL,
        FILE_DEVICE_UNKNOWN,
        0,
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
    RtlZeroMemory(childExt, sizeof(*childExt));

    childExt->Signature = RCD_BUS_SIGNATURE;
    childExt->Kind = RCD_KIND_PDO;
    childExt->Self = pdo;
    childExt->ParentFdo = FdoExt->Self;
    childExt->Present = TRUE;
    childExt->Started = FALSE;

    /*
     * In the Win9x/Win2K-era WDM model, bus-created PDOs carry this flag.
     * DO_POWER_PAGABLE is also required for Win98 WDM power handling.
     */
    pdo->Flags |= DO_BUS_ENUMERATED_DEVICE;
    pdo->Flags |= DO_POWER_PAGABLE;
    pdo->Flags &= ~DO_DEVICE_INITIALIZING;

    FdoExt->ChildPdo = pdo;
    gRcdDiag.ChildCreated = 1;

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: child PDO created %08lX hardware=*RCDPRT&0&0&0\n",
             (ULONG)pdo);
#else
((void)0);
#endif

    return STATUS_SUCCESS;
}


#include "..\GENERAL\BUS_RELATIONS.H"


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
     * The IOS bridge can still be unavailable during initial startup.
     * Retry media notifications while the target DCB is being configured.
     *
     * Calling the old 0.45d one-shot media callback in that window silently
     * lost DEVICE_ARRIVED, leaving CDFS showing an empty drive even though the
     * ISO was mounted in the backend.  Retry the PDR callback until the new
     * target DCB exists and IOS accepts the media event.
     */
    interval.QuadPart = -1000000; /* 100 ms, relative */

    for (i = 0; i < 100; i++) {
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
            reason = !gRcdAdapterPresent ? "adapter unavailable" :
                     "PDR callback unavailable";
            lastResult = 0;
        }
#endif

        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    }

#if !RCD_RELEASE_BUILD
    DbgPrint("RCDBUS: media notify target=%lu present=%lu failed after %lu attempts: %s PDR=%08lX\n",
             Target, Present, i, reason, lastResult);
#else
((void)0);
#endif
    return 0;
}


/* Win98 two-phase replacement. The old disc remains open until
 * IOS has accepted the removal; READs already dispatched against the
 * old media drain under the existing file gate before the swap.
 * Do not issue an arrival event here: Windows 98 Auto Insert
 * Notification detects new media itself, and an additional IOS
 * ISP_DEVICE_ARRIVED caused a second AutoRun on subsequent mounts.
 * This path never sleeps to wait for the shell. */
static NTSTATUS RcdSubmitMountWork98(PRCD_WORK_ITEM Item, ULONG WasPresent)
{
    ULONG target = Item->Target, removed;
    NTSTATUS status;
    BOOLEAN fenced;
    PRCD_UNIT_STATE unit;
    if (!WasPresent) return RcdSubmitControlWork(Item);
    if (target >= RCD_DT_UNIT_COUNT) return STATUS_INVALID_PARAMETER;

    Item->WaitForCompletion = TRUE;
    Item->MountReplace = TRUE;
    Item->MountReady = FALSE;
    Item->MountAbort = FALSE;
    KeInitializeEvent(&Item->DoneEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&Item->MountReadyEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&Item->MountCommitEvent, NotificationEvent, FALSE);
    RcdQueueWork(Item);
    status = KeWaitForSingleObject(&Item->MountReadyEvent, Executive,
                                    KernelMode, FALSE, NULL);
    fenced = FALSE;
    if (NT_SUCCESS(status) && Item->MountReady) {
        fenced = RcdBeginMediaQuiesce98(target);
        if (!fenced || !RcdWaitMediaDrain98(target)) {
            Item->MountAbort = TRUE;
            status = STATUS_DEVICE_BUSY;
        } else {
            RcdUnitFileAcquire(target);
            unit = &gRcdUnits[target];
            unit->MediaPresent = 0;
            unit->UnitAttention = 0;
            RcdRememberUnitSense(target, 0x02, 0x3A, 0x00);
            RcdWindowInvalidateTarget98(target);
            RcdUnitFileRelease(target);

            removed = RcdNotifyMediaChange(target, 0);
            if (!removed) {
                RcdUnitFileAcquire(target);
                unit->MediaPresent = 1;
                unit->UnitAttention = 1;
                RcdRememberUnitSense(target, 0x06, 0x28, 0x00);
                RcdUnitFileRelease(target);
                Item->MountAbort = TRUE;
                status = STATUS_DEVICE_NOT_READY;
            }
        }
        KeSetEvent(&Item->MountCommitEvent, IO_NO_INCREMENT, FALSE);
    }
    (VOID)KeWaitForSingleObject(&Item->DoneEvent, Executive,
                                 KernelMode, FALSE, NULL);
    if (fenced)
        RcdEndMediaQuiesce98(target);
    return NT_SUCCESS(status) ? Item->Status : status;
}

static VOID
RcdAnnounceMountedMedia(ULONG Target)
{
    if (Target >= RCD_DT_UNIT_COUNT)
        return;

    /* SCSI reports the new medium; do not synthesize an IOS arrival.
     * The prior media removal (when needed) precedes the backing swap.
     * This avoids an extra AutoRun event without delaying MOUNT. */
    gRcdUnits[Target].UnitAttention = 1;
    RcdRememberUnitSense(Target, 0x06, 0x28, 0x00);
}

/* Serialize IOS removal and media commit as one mount transaction.
 * Reject concurrent control requests instead of interleaving IOS changes
 * or parking every VMM worker in a stage wait. */
static NTSTATUS RcdMountTransaction98(PRCD_WORK_ITEM Item)
{
    NTSTATUS status;
    ULONG target = Item->Target;
    if (target >= RCD_DT_UNIT_COUNT)
        return STATUS_INVALID_PARAMETER;
    if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0)
        return STATUS_DEVICE_BUSY;
    /* Startup and the media snapshot belong to the same transaction:
     * another first mount must not reset a live queue or create more workers. */
    status = RcdStartWorker();
    if (NT_SUCCESS(status))
        status = RcdSubmitMountWork98(Item, gRcdUnits[target].MediaPresent);
    if (NT_SUCCESS(status)) {
        InterlockedExchange((PLONG)&gRcdPreventRemoval[target], 0);
        RcdAnnounceMountedMedia(target);
    }
    InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
    return status;
}

static VOID
RcdCloseCueFiles98(PRCD_UNIT_STATE Unit)
{
    ULONG i;

    if (Unit == NULL)
        return;

    if (Unit->CcdSubHandle != 0 && gRcdFileClose != NULL)
        (VOID)gRcdFileClose(Unit->CcdSubHandle);
    Unit->CcdSubHandle = 0;
    Unit->CcdSubBytes = 0;

    for (i = 0; i < Unit->CueFileCount && i < RCD_DISC_MAP_MAX_FILES; i++) {
        if (Unit->CueFileHandles[i] != NULL)
            ZwClose(Unit->CueFileHandles[i]);
        Unit->CueFileHandles[i] = NULL;
        if (Unit->CueR0Handles[i] != 0 && gRcdFileClose != NULL)
            (VOID)gRcdFileClose(Unit->CueR0Handles[i]);
        Unit->CueR0Handles[i] = 0;
    }
    Unit->CueFileCount = 0;
}

static BOOLEAN
RcdBuildNtPathFromAnsi(PWCHAR Target, ULONG TargetChars, PCSTR DosPath)
{
    WCHAR wide[RCD_MAX_PATH];
    ULONG i;

    if (DosPath == NULL)
        return FALSE;

    for (i = 0; i < RCD_MAX_PATH - 1 && DosPath[i] != 0; i++)
        wide[i] = (WCHAR)(UCHAR)DosPath[i];
    wide[i] = 0;

    if (DosPath[i] != 0)
        return FALSE;

    return RcdBuildNtPath(Target, TargetChars, wide);
}

static NTSTATUS
RcdCueReadSectorFromMap98(
    PRCD_DISC_MAP_HEADER Header,
    PHANDLE Handles,
    ULONG Lba,
    PUCHAR Dest,
    BOOLEAN ValidateXaHeader
    )
{
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    PRCD_DISC_FILE_DESC file;
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER offset;
    ULONGLONG byteOffset;
    UCHAR xaHeader[24];
    ULONG fileFrame;
    ULONG endLba;
    ULONG i;
    NTSTATUS status;

    if (Header == NULL || Handles == NULL || Dest == NULL)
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
    if (fileFrame >= file->FrameCount || Handles[track->FileIndex] == NULL)
        return STATUS_INVALID_PARAMETER;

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
            offset.QuadPart = (LONGLONG)byteOffset;
            status = ZwReadFile(Handles[track->FileIndex],
                                NULL,
                                NULL,
                                NULL,
                                &iosb,
                                xaHeader,
                                sizeof(xaHeader),
                                &offset,
                                NULL);
            if (!NT_SUCCESS(status) || iosb.Information != sizeof(xaHeader)) {
                if (NT_SUCCESS(status))
                    status = STATUS_END_OF_FILE;
                return status;
            }

            if (!RcdXaHeaderForm(xaHeader))
                return STATUS_INVALID_PARAMETER;

            if (RcdXaHeaderForm(xaHeader) == 2)
                return STATUS_NOT_SUPPORTED;
        }

        offset.QuadPart = (LONGLONG)(byteOffset + (ULONGLONG)24UL);
        status = ZwReadFile(Handles[track->FileIndex],
                            NULL,
                            NULL,
                            NULL,
                            &iosb,
                            Dest,
                            RCD_SECTOR_SIZE,
                            &offset,
                            NULL);
        if (!NT_SUCCESS(status) || iosb.Information != RCD_SECTOR_SIZE) {
            if (NT_SUCCESS(status))
                status = STATUS_END_OF_FILE;
            return status;
        }

        return STATUS_SUCCESS;
    }

    if (track->PayloadSize != RCD_SECTOR_SIZE)
        return STATUS_NOT_SUPPORTED;

    byteOffset = RcdDiscTrackByteOffset(Header,track,Lba) +
                 (ULONGLONG)track->PayloadOffset;
    if (byteOffset > (ULONGLONG)0xFFFFFFFFUL ||
        byteOffset + RCD_SECTOR_SIZE > (ULONGLONG)file->SizeLow)
        return STATUS_INVALID_PARAMETER;

    offset.QuadPart = (LONGLONG)byteOffset;
    status = ZwReadFile(Handles[track->FileIndex],
                        NULL,
                        NULL,
                        NULL,
                        &iosb,
                        Dest,
                        RCD_SECTOR_SIZE,
                        &offset,
                        NULL);
    if (!NT_SUCCESS(status) || iosb.Information != RCD_SECTOR_SIZE) {
        if (NT_SUCCESS(status))
            status = STATUS_END_OF_FILE;
        return status;
    }

    return STATUS_SUCCESS;
}

/* DEV20: compute one end-of-read byte bound for each contiguous mapped track
 * segment in the already selected 32-sector window. The ordinary per-LBA
 * map and EDC/ECC decisions remain authoritative. Non-CCD maps can also
 * use the same physical frame offsets. This function does not
 * walk ahead over sectors; it maps only the last planned LBA in the track. */
static ULONG
RcdCcdPlannedReadEnd98(PRCD_DISC_MAP_HEADER Header,
                       PRCD_DISC_TRACK_DESC Track, ULONG TrackEndLba,
                       ULONG Lba, ULONG FileSize, ULONG FrameBytesNeeded,
                       PRCD_R0_PAGE_CACHE Cache)
{
    ULONG lastLba;
    ULONGLONG lastOffset;
    if (Cache == NULL || !Cache->CcdBatchAllowed ||
        !Cache->CcdPlanActive || Cache->CcdPlanLastLba < Lba ||
        TrackEndLba <= Lba)
        return FileSize;
    if (Cache->CcdPlanTrack != Track) {
        lastLba = Cache->CcdPlanLastLba;
        if (lastLba >= TrackEndLba)
            lastLba = TrackEndLba - 1UL;
        lastOffset = RcdDiscTrackByteOffset(Header, Track, lastLba) +
                     (ULONGLONG)FrameBytesNeeded;
        if (lastOffset > (ULONGLONG)FileSize)
            return FileSize;
        Cache->CcdPlanEndByte = (ULONG)lastOffset;
        Cache->CcdPlanTrack = Track;
    }
    return Cache->CcdPlanEndByte;
}

/* D68: preserve the D27 CUE track/LBA/payload mapping, but perform its
 * Ring-0 reads only from the deferred worker into a private aligned page. */
static NTSTATUS
RcdCueReadSectorR098(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest,
                     PRCD_R0_PAGE_CACHE Cache)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    PRCD_DISC_FILE_DESC file;
    ULONGLONG fileFrame;
    ULONGLONG byteOffset;
    ULONG trackEnd;
    ULONG handle;
    ULONG batchEnd;
    ULONG i;
    NTSTATUS status;
#if !RCD_RELEASE_BUILD
    ULONGLONG cpuTrackStart = 0;
    ULONGLONG cpuEdcStart = 0;
#endif

    if (Unit == NULL || Unit->DiscMap == NULL || Dest == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER) ||
        gRcdFileRead == NULL)
        return STATUS_INVALID_DEVICE_STATE;

    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
                hdr->FileCount * sizeof(*files));
    track = NULL;
#if !RCD_RELEASE_BUILD
    if (Cache->CpuProfileActive)
        cpuTrackStart = RcdCpuReadTsc();
#endif
    for (i = 0; i < hdr->TrackCount; i++) {
        trackEnd = (i + 1 < hdr->TrackCount) ?
                    tracks[i + 1].DiscStartLba : hdr->LeadOutLba;
        if (Lba >= tracks[i].DiscStartLba && Lba < trackEnd) {
            track = &tracks[i];
            break;
        }
    }
#if !RCD_RELEASE_BUILD
    if (Cache->CpuProfileActive) {
        Cache->CpuTrackCycles += RcdCpuReadTsc() - cpuTrackStart;
        ++Cache->CpuTrackLookups;
    }
#endif
    if (track == NULL || track->FileIndex >= hdr->FileCount)
        return STATUS_INVALID_PARAMETER;
    if (track->Mode != RCD_TRACK_MODE_MODE1_2048 &&
        track->Mode != RCD_TRACK_MODE_MODE1_2352 &&
        track->Mode != RCD_TRACK_MODE_MODE2_2352)
        return STATUS_NOT_SUPPORTED;

    file = &files[track->FileIndex];
    if (RcdSectorErrorMappedLba(hdr,Unit->DiscMapBytes,Lba)) {
        RcdScsiProbeMapHit();
        return STATUS_UNSUCCESSFUL;
    }
    fileFrame = (ULONGLONG)track->Index01 +
                (ULONGLONG)(Lba - track->DiscStartLba);
    handle = Unit->CueR0Handles[track->FileIndex];
    if (fileFrame >= (ULONGLONG)file->FrameCount || handle == 0)
        return STATUS_INVALID_PARAMETER;

    if (track->Mode == RCD_TRACK_MODE_MODE1_2352 ||
        track->Mode == RCD_TRACK_MODE_MODE2_2352) {
        int integrity;
        ULONG payloadOffset;
        /* Both 2352 and 2448 backing frames store exactly 2352 bytes of
         * main-channel data. Validate that frame BEFORE publishing the
         * 2048-byte cooked payload into a shared read-ahead window. */
        if ((track->SectorSize != 2352 && track->SectorSize != 2448) ||
            (track->Mode == RCD_TRACK_MODE_MODE1_2352 &&
             (track->PayloadOffset != 16 ||
              track->PayloadSize != RCD_SECTOR_SIZE)) ||
            (track->Mode == RCD_TRACK_MODE_MODE2_2352 &&
             (track->PayloadOffset != 24 ||
              (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0)))
            return STATUS_INVALID_PARAMETER;
        byteOffset = RcdDiscTrackByteOffset(hdr, track, Lba);
        if (byteOffset > (ULONGLONG)0xFFFFFFFFUL ||
            byteOffset > (ULONGLONG)file->SizeLow ||
            2352UL > (ULONGLONG)file->SizeLow - byteOffset)
            return STATUS_INVALID_PARAMETER;
        if (Cache->RawFrame == NULL) {
            Cache->RawFrame = (PUCHAR)ExAllocatePool(NonPagedPool, 2352UL);
            if (Cache->RawFrame == NULL)
                return STATUS_INSUFFICIENT_RESOURCES;
        }
        if (Cache->CcdBatchAllowed) {
            batchEnd = RcdCcdPlannedReadEnd98(hdr, track, trackEnd,
                         Lba, file->SizeLow, 2352UL, Cache);
            status = RcdReadR0CcdBatched98(handle, file->SizeLow,
                         (ULONG)byteOffset, Cache->RawFrame, 2352UL,
                         batchEnd, Cache);
        } else
            status = RcdReadR0Aligned(handle, file->SizeLow,
                         (ULONG)byteOffset, Cache->RawFrame, 2352UL, Cache);
        if (!NT_SUCCESS(status))
            return status;
        /* A validated MDS map remains authoritative. DEV15 only needs
         * EDC for ordinary cooked reads: DEV14 delivers ECC-only sectors.
         * While SCICLEAR is armed, keep full ECC for SCISTATUS accuracy. */
#if !RCD_RELEASE_BUILD
        if (Cache->CpuProfileActive)
            cpuEdcStart = RcdCpuReadTsc();
#endif
        if (RcdSectorErrorHasMap(hdr)) {
            integrity = RCD_CD_GOOD;
        }
#if !RCD_RELEASE_BUILD
        else if (*((volatile ULONG *)&gRcdScsiProbe.Enabled)) {
            integrity = RcdSectorErrorRawIntegrity(hdr,Cache->RawFrame,
                          track->Mode == RCD_TRACK_MODE_MODE2_2352,1);
            RcdScsiProbeIntegrity(FALSE,integrity);
        }
#endif
        else {
            integrity = RcdSectorErrorRawIntegrity(hdr,Cache->RawFrame,
                          track->Mode == RCD_TRACK_MODE_MODE2_2352,0);
        }
#if !RCD_RELEASE_BUILD
        if (Cache->CpuProfileActive) {
            Cache->CpuEdcCycles += RcdCpuReadTsc() - cpuEdcStart;
            ++Cache->CpuEdcCalls;
        }
#endif
        /* DEV14: a payload with a valid EDC remains readable when the
         * stored ECC P/Q differs. Keep BAD_ECC in probe diagnostics, but
         * return MEDIUM ERROR only for a failing EDC on cooked reads. */
        if (RcdSectorErrorRejectRaw(integrity,0)) {
            RcdScsiProbeBadEdc(Lba);
            return STATUS_UNSUCCESSFUL;
        }
        payloadOffset = track->PayloadOffset;
        RcdCpuCopy98(Cache, Dest, Cache->RawFrame + payloadOffset,
                     RCD_SECTOR_SIZE);
#if !RCD_RELEASE_BUILD
        if (Cache->CpuProfileActive)
            ++Cache->CpuDecodedFrames;
#endif
        return STATUS_SUCCESS;
    }

    /* An ISO or cooked MODE1/2048 track has no stored EDC/ECC. Only the
     * separately tagged MDS v2 / 2144 variant uses dev31's recovered
     * all-55h read-error signature. Check BEFORE publishing read-ahead
     * data: the legacy RcdCueReadBlocks98 path does not handle normal
     * IOS READ(10) requests on Windows 98. */
    if (track->PayloadSize != RCD_SECTOR_SIZE)
        return STATUS_NOT_SUPPORTED;
    byteOffset = RcdDiscTrackByteOffset(hdr, track, Lba) +
                 (ULONGLONG)track->PayloadOffset;
    if (byteOffset > (ULONGLONG)0xFFFFFFFFUL ||
        byteOffset + RCD_SECTOR_SIZE > (ULONGLONG)file->SizeLow)
        return STATUS_INVALID_PARAMETER;
    if (Cache->CcdBatchAllowed) {
        batchEnd = RcdCcdPlannedReadEnd98(hdr, track, trackEnd,
                     Lba, file->SizeLow,
                     track->PayloadOffset + RCD_SECTOR_SIZE, Cache);
        status = RcdReadR0CcdBatched98(handle, file->SizeLow,
                         (ULONG)byteOffset, Dest, RCD_SECTOR_SIZE,
                         batchEnd, Cache);
#if !RCD_RELEASE_BUILD
        if (NT_SUCCESS(status) && Cache->CpuProfileActive)
            ++Cache->CpuDecodedFrames;
#endif
    } else {
        status = RcdReadR0Aligned(handle, file->SizeLow,
                                 (ULONG)byteOffset, Dest,
                                 RCD_SECTOR_SIZE, Cache);
    }
    if (NT_SUCCESS(status) &&
        RcdSectorErrorMdsV2Cooked(hdr,track,Dest))
        return STATUS_UNSUCCESSFUL;
    return status;
}

/* dev14: a 2352-byte logical block is possible only when EVERY sector
 * exposed to READ(10) has an actual raw main-channel frame in the image.
 * The same validated CUE/MDS/NRG/CCD map carries physical byte offsets.
 * ISO and decoded/compressed MDX are intentionally not re-encoded to fake
 * EDC/ECC bytes.  Do not extend a mixed-mode disc into its CD-DA tail. */
#define RCD_RAW_HANDLE_FIELD CueR0Handles
#include "../GENERAL/BUS_RAW_BLOCK_AVAILABLE.H"
#undef RCD_RAW_HANDLE_FIELD

/* Raw main channel: READ(10) in 2352 mode returns the stored 2352 bytes
 * without synthesis. Like the established cooked MODE1 path, it must
 * report a known-bad 55h-payload/invalid-EDC sector as MEDIUM ERROR,
 * even when 2352-byte blocks were selected. Normal raw reads remain
 * byte-exact; MODE2 and other image formats do not gain new checks.
 * A 2448-byte file contains the same first 2352 main-channel bytes plus
 * 96 subchannel bytes, which this command must not return. */
static NTSTATUS
RcdRawReadSectorR098(PRCD_UNIT_STATE Unit, ULONG Lba, PUCHAR Dest,
                     PRCD_R0_PAGE_CACHE Cache)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    ULONG i, end, handle;
    ULONGLONG offset;
    NTSTATUS status;

    if (Unit == NULL || Unit->DiscMap == NULL || Dest == NULL ||
        Cache == NULL || Unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        Lba >= Unit->SectorCount)
        return STATUS_INVALID_PARAMETER;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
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

    if (RcdSectorErrorMappedLba(hdr,Unit->DiscMapBytes,Lba)) {
        RcdScsiProbeMapHit();
        return STATUS_UNSUCCESSFUL;
    }

    handle = Unit->CueR0Handles[track->FileIndex];
    if (!RcdDiscHasAbsoluteTrackOffsets(hdr) &&
        (ULONGLONG)track->Index01 +
          (ULONGLONG)(Lba - track->DiscStartLba) >=
          (ULONGLONG)files[track->FileIndex].FrameCount)
        return STATUS_INVALID_PARAMETER;
    offset = RcdDiscTrackByteOffset(hdr, track, Lba);
    if (handle == 0 || offset > (ULONGLONG)0xFFFFFFFFUL ||
        offset > (ULONGLONG)files[track->FileIndex].SizeLow ||
        2352UL > files[track->FileIndex].SizeLow - (ULONG)offset)
        return STATUS_INVALID_PARAMETER;
    /* dev15: unlike the cooked window reader, the new dev14 raw path
     * did not initialize the worker's aligned 4-KiB IFSMgr bounce page.
     * RcdReadR0Aligned therefore rejected every raw request before I/O.
     * Prepare it here so future callers cannot repeat the omission. */
    status = RcdWindowPageReady98(Cache);
    if (!NT_SUCCESS(status))
        return status;
    status = RcdReadR0Aligned(handle, files[track->FileIndex].SizeLow,
                              (ULONG)offset, Dest, 2352UL, Cache);
    if (!NT_SUCCESS(status))
        return status;

    /* 0.80 DEV1: generic ECMA-130 EDC and P/Q parity checking for raw
     * MODE1 and MODE2 Form 1. Invalid sectors retain the established
     * asynchronous SCSI 03/11/00 + failing-LBA completion path. */
    if (!RcdSectorErrorHasMap(hdr)) {
        int integrity = RcdSectorErrorRawIntegrity(hdr,Dest,
                          track->Mode == RCD_TRACK_MODE_MODE2_2352,1);
        RcdScsiProbeIntegrity(TRUE,integrity);
        if (RcdSectorErrorRejectRaw(integrity,1)) {
            RcdScsiProbeBadEdc(Lba);
            return STATUS_UNSUCCESSFUL;
        }
    }
    return STATUS_SUCCESS;
}

/* D26 Windows 98 only: replace per-sector raw BIN ZwReadFile calls with
 * bounded contiguous reads.  Track and file boundaries are hard stops, and
 * MODE1/2352 (+16) and MODE2/2352 Form1 (+24) retain their established
 * 2048-byte payload mapping.  MODE2 header validation is performed at mount
 * as before; this is a data-path optimization, not a change of format rules.
 *
 * Scratch belongs exclusively to RcdWorkerThread and is freed at WorkerExit.
 * A failed/short read is propagated to the caller: never return partial data
 * with SCSI success.  No async completion, timeout, or SRB lifetime changes.
 */
static NTSTATUS
RcdCueReadBlocks98(PRCD_UNIT_STATE Unit, ULONG Lba, ULONG Blocks,
                   PUCHAR Dest, PUCHAR *Scratch)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC track;
    PRCD_DISC_FILE_DESC file;
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER offset;
    ULONGLONG frame64;
    ULONGLONG firstByte;
    ULONG i;
    ULONG trackEnd;
    ULONG fileFrame;
    ULONG batch;
    ULONG bytes;
    ULONG payloadOffset;
    ULONG j;
    ULONG sectorSize;
    NTSTATUS status;

    if (Unit == NULL || Unit->DiscMap == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER) ||
        Dest == NULL || Scratch == NULL)
        return STATUS_INVALID_PARAMETER;

    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    RcdScsiProbeLegacyBatch();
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
            Unit->CueFileHandles[track->FileIndex] == NULL)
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

        sectorSize = track->SectorSize;
        payloadOffset = track->PayloadOffset;
        /* MODE2/2352 uses PayloadSize=0 in the disc-map ABI because
         * XA Form 1/2 has sector-dependent payload lengths.  The mount
         * path validates the Form 1 PVD, and the previous per-sector
         * reader also accepted PayloadSize=0 for MODE2.  D26 must not
         * reject every MODE2 data READ merely because it is variable. */
        if (track->Mode != RCD_TRACK_MODE_MODE2_2352 &&
            track->PayloadSize != RCD_SECTOR_SIZE)
            return STATUS_NOT_SUPPORTED;

        /* All raw sectors are packed contiguously on disk.  Retain their
         * complete headers in the scratch buffer; copy only payloads. */
        if (track->Mode == RCD_TRACK_MODE_MODE1_2352 ||
            track->Mode == RCD_TRACK_MODE_MODE2_2352 ||
            (RCD_DISC_IS_MDS_V2(hdr->Version) &&
             track->Mode == RCD_TRACK_MODE_MODE1_2048 &&
             track->SectorSize == 2144UL)) {
            if (((sectorSize != RCD_CUE_RAW_FRAME &&
                  sectorSize != RCD_CUE_RAW_MAX_FRAME) &&
                 !(RCD_DISC_IS_MDS_V2(hdr->Version) &&
                   sectorSize == 2144 && payloadOffset == 0)) ||
                (track->Mode == RCD_TRACK_MODE_MODE1_2352 &&
                    payloadOffset != 16) ||
                (track->Mode == RCD_TRACK_MODE_MODE2_2352 &&
                    (payloadOffset != 24 ||
                     (track->Flags & RCD_TRACK_FLAG_VAR_PAYLOAD) == 0)))
                return STATUS_INVALID_PARAMETER;

            if (*Scratch == NULL) {
                *Scratch = (PUCHAR)ExAllocatePool(NonPagedPool,
                                RCD_CUE_BATCH_FRAMES * RCD_CUE_RAW_MAX_FRAME);
                if (*Scratch == NULL)
                    return STATUS_INSUFFICIENT_RESOURCES;
            }
        } else if (track->Mode == RCD_TRACK_MODE_MODE1_2048) {
            if (sectorSize != RCD_SECTOR_SIZE || payloadOffset != 0)
                return STATUS_INVALID_PARAMETER;
        }

        firstByte = RcdDiscTrackByteOffset(hdr,track,Lba);
        bytes = batch * sectorSize;
        if (firstByte > (ULONGLONG)0xFFFFFFFFUL ||
            firstByte + (ULONGLONG)bytes > (ULONGLONG)file->SizeLow)
            return STATUS_INVALID_PARAMETER;

        offset.QuadPart = (LONGLONG)firstByte;
        status = ZwReadFile(Unit->CueFileHandles[track->FileIndex],
                            NULL, NULL, NULL, &iosb,
                            (sectorSize == RCD_SECTOR_SIZE) ? Dest : *Scratch,
                            bytes, &offset, NULL);
        if (!NT_SUCCESS(status))
            return status;
        if (iosb.Information != bytes)
            return STATUS_END_OF_FILE;

        if (sectorSize != RCD_SECTOR_SIZE) {
            for (j = 0; j < batch; j++) {
                int integrity;
                if (RCD_DISC_IS_MDS_V2(hdr->Version) &&
                    sectorSize == 2144UL) {
                    if (RcdSectorErrorMdsV2Cooked(hdr,track,
                                                  *Scratch+j*sectorSize))
                        return STATUS_UNSUCCESSFUL;
                    RtlCopyMemory(Dest + j*RCD_SECTOR_SIZE,
                                  *Scratch + j*sectorSize,RCD_SECTOR_SIZE);
                    continue;
                }
                if (RcdSectorErrorMappedLba(hdr,Unit->DiscMapBytes,Lba+j)) {
                    RcdScsiProbeMapHit();
                    return STATUS_UNSUCCESSFUL;
                }
                if (!RcdSectorErrorHasMap(hdr)) {
#if !RCD_RELEASE_BUILD
                    if (*((volatile ULONG *)&gRcdScsiProbe.Enabled)) {
                        integrity=RcdSectorErrorRawIntegrity(hdr,
                             *Scratch+j*sectorSize,
                             track->Mode == RCD_TRACK_MODE_MODE2_2352,1);
                        RcdScsiProbeIntegrity(FALSE,integrity);
                    } else
#endif
                    {
                        integrity=RcdSectorErrorRawIntegrity(hdr,
                             *Scratch+j*sectorSize,
                             track->Mode == RCD_TRACK_MODE_MODE2_2352,0);
                    }
                    /* Cooked batch reads obey the same EDC-only rejection
                     * rule; ECC-only anomalies remain observable. */
                    if (RcdSectorErrorRejectRaw(integrity,0)) {
                        RcdScsiProbeBadEdc(Lba+j);
                        return STATUS_UNSUCCESSFUL;
                    }
                }
                RtlCopyMemory(Dest + j * RCD_SECTOR_SIZE,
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

static NTSTATUS
RcdWorkerMountDisc(PRCD_WORK_ITEM Item)
{
    PRCD_DISC_MAP_HEADER hdr;
    PRCD_DISC_FILE_DESC files;
    PRCD_DISC_TRACK_DESC tracks;
    PRCD_DISC_TRACK_DESC dataTrack;
    PRCD_UNIT_STATE unit;
    HANDLE handles[RCD_DISC_MAP_MAX_FILES];
    ULONG ringHandles[RCD_DISC_MAP_MAX_FILES];
    ULONG ringSize;
    ULONG subRingHandle;
    ULONG subRingSize;
    PRCD_DISC_CCD_EXTRA ccdExtra;
    WCHAR ntPath[RCD_MAX_PATH + 16];
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    PVOID mapCopy;
    PUCHAR pvd;
    ULONG expected;
    ULONG i;
    ULONG dataEnd;
    ULONG volumeSectors;
    NTSTATUS status;

    if (Item == NULL || Item->DiscMapBuffer == NULL ||
        Item->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return STATUS_INVALID_PARAMETER;

    hdr = (PRCD_DISC_MAP_HEADER)Item->DiscMapBuffer;
    status = RcdValidateDiscMapPacket(hdr, Item->DiscMapBytes,
                                      &expected, &ccdExtra);
    if (!NT_SUCCESS(status))
        return status;

    if (Item->Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active)
        return STATUS_NO_SUCH_DEVICE;

    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
             hdr->FileCount * sizeof(*files));

    status = RcdValidateDiscMapLayout(hdr, files, tracks, &dataTrack);
    if (!NT_SUCCESS(status))
        return status;

    RtlZeroMemory(handles, sizeof(handles));
    RtlZeroMemory(ringHandles, sizeof(ringHandles));
    subRingHandle = 0;
    subRingSize = 0;
    mapCopy = NULL;
    pvd = NULL;
    status = STATUS_SUCCESS;

    for (i = 0; i < hdr->FileCount; i++) {
        if (!RcdBuildNtPathFromAnsi(ntPath,
                                    sizeof(ntPath) / sizeof(ntPath[0]),
                                    files[i].Path)) {
            status = STATUS_INVALID_PARAMETER;
            goto Fail;
        }

        RtlInitUnicodeString(&name, ntPath);
        InitializeObjectAttributes(&oa,
                                   &name,
                                   OBJ_CASE_INSENSITIVE,
                                   NULL,
                                   NULL);
        status = ZwCreateFile(&handles[i],
                              GENERIC_READ | SYNCHRONIZE,
                              &oa,
                              &iosb,
                              NULL,
                              FILE_ATTRIBUTE_NORMAL,
                              FILE_SHARE_READ,
                              FILE_OPEN,
                              FILE_NON_DIRECTORY_FILE |
                              FILE_SYNCHRONOUS_IO_NONALERT,
                              NULL,
                              0);
        if (!NT_SUCCESS(status))
            goto Fail;
    }

    pvd = (PUCHAR)ExAllocatePool(NonPagedPool, RCD_SECTOR_SIZE);
    if (pvd == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }

    status = RcdCueReadSectorFromMap98(hdr,
                                       handles,
                                       dataTrack->DiscStartLba + 16,
                                       pvd,
                                       TRUE);
    if (!NT_SUCCESS(status))
        goto Fail;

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

    /* DEV10: a single data track may contain sectors beyond its ISO9660
     * volume. READ CAPACITY must expose the readable disc, not the PVD
     * volume length (SafeDisc checks often read the trailing sectors).
     * Probe the final mapped sector before extending the address range;
     * never extend into an audio track, pregap or unmapped image tail. */
    if (hdr->TrackCount == 1 && dataTrack == &tracks[0] &&
        tracks[0].DiscStartLba == 0 &&
        hdr->LeadOutLba > volumeSectors &&
        NT_SUCCESS(RcdCueReadSectorFromMap98(hdr, handles,
                     hdr->LeadOutLba - 1, pvd, FALSE)))
        volumeSectors = hdr->LeadOutLba;

    mapCopy = ExAllocatePool(NonPagedPool, expected);
    if (mapCopy == NULL) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }
    RtlCopyMemory(mapCopy, hdr, expected);
    ((PRCD_DISC_MAP_HEADER)mapCopy)->Target = Item->Target;

    /* Only once the original Zw-based CUE/PVD validation passed, open
     * independent global IFSMgr handles for the direct IOS READ path. */
    if (gRcdFileOpen == NULL || gRcdFileRead == NULL ||
        gRcdFileClose == NULL) {
        status = STATUS_INVALID_DEVICE_STATE;
        goto Fail;
    }
    for (i = 0; i < hdr->FileCount; ++i) {
        ringSize = 0;
        ringHandles[i] = gRcdFileOpen(files[i].Path, &ringSize);
        if (ringHandles[i] == 0 || ringSize < files[i].SizeLow) {
            status = STATUS_INVALID_HANDLE;
            goto Fail;
        }
    }
    if (ccdExtra != NULL && ccdExtra->SubPath[0] != 0) {
        subRingHandle = gRcdFileOpen(ccdExtra->SubPath, &subRingSize);
        if (subRingHandle == 0 || subRingSize != ccdExtra->SubBytes) {
            status = STATUS_INVALID_HANDLE;
            goto Fail;
        }
    }

    if (!RcdMountStageWorker98(Item)) {
        status = STATUS_DEVICE_NOT_READY;
        goto Fail;
    }
    RcdUnitFileAcquire(Item->Target);
    RcdWindowInvalidateTarget98(Item->Target);
    status = KeWaitForSingleObject(&gRcdCueGate, Executive, KernelMode,
                                   FALSE, NULL);
    if (!NT_SUCCESS(status)) {
        RcdUnitFileRelease(Item->Target);
        goto Fail;
    }
    unit = &gRcdUnits[Item->Target];
    if (unit->IsoHandle != NULL) {
        ZwClose(unit->IsoHandle);
        unit->IsoHandle = NULL;
    }
    if (unit->IsoR0Handle != 0 && gRcdFileClose != NULL)
        (VOID)gRcdFileClose(unit->IsoR0Handle);
    unit->IsoR0Handle = 0;
    unit->IsoR0Size = 0;
    RcdCloseCueFiles98(unit);
    RcdFreeDiscMap(Item->Target);

    unit->DiscMap = mapCopy;
    unit->DiscMapBytes = expected;
    RcdDpmAttachUnit(unit, RCD_DISC_HAS_DPM(hdr->Version) ?
        (PRCD_DPM_PROFILE)RcdMdsDpmAt(
            (PRCD_DISC_MAP_HEADER)mapCopy, expected) : NULL, NULL);
    mapCopy = NULL;
    unit->CueFileCount = hdr->FileCount;
    for (i = 0; i < hdr->FileCount; i++) {
        unit->CueFileHandles[i] = handles[i];
        handles[i] = NULL;
        unit->CueR0Handles[i] = ringHandles[i];
        ringHandles[i] = 0;
    }
    unit->CcdSubHandle = subRingHandle;
    unit->CcdSubBytes = subRingSize;
    subRingHandle = 0;
    unit->MountedImageType = RCD_IMAGE_TYPE_CUE_BIN;
    /* Single data-track discs report a validated full lead-out. Mixed-mode
     * discs retain the existing data-volume boundary and audio handling. */
    unit->SectorCount = dataTrack->DiscStartLba + volumeSectors;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->MediaPresent = 1;
    RcdQReset(Item->Target);
    RcdQSetMedia(Item->Target,
                 hdr->ImageType == RCD_IMAGE_TYPE_CCD,
                 RcdBusHasAnySub(unit));
    RcdAudioResetTarget(Item->Target);
    unit->UnitAttention = 0; /* D14: insertion UA is armed by RcdAnnounceMountedMedia. */
    unit->LastStatus = STATUS_SUCCESS;
    for (i = 0; i < RCD_MAX_PATH - 1 && hdr->CuePath[i] != 0; i++)
        unit->MountedPath[i] = (WCHAR)(UCHAR)hdr->CuePath[i];
    unit->MountedPath[i] = 0;
    RcdRememberUnitSense(Item->Target, 0, 0, 0);

    KeSetEvent(&gRcdCueGate, IO_NO_INCREMENT, FALSE);
    RcdUnitFileRelease(Item->Target);
    ExFreePool(pvd);
    return STATUS_SUCCESS;

Fail:
    if (subRingHandle != 0 && gRcdFileClose != NULL)
        (VOID)gRcdFileClose(subRingHandle);
    for (i = 0; i < hdr->FileCount; ++i) {
        if (ringHandles[i] != 0 && gRcdFileClose != NULL)
            (VOID)gRcdFileClose(ringHandles[i]);
    }
    if (pvd != NULL)
        ExFreePool(pvd);
    if (mapCopy != NULL)
        ExFreePool(mapCopy);
    for (i = 0; i < hdr->FileCount; i++) {
        if (handles[i] != NULL)
            ZwClose(handles[i]);
    }
    return status;
}

/* RetroCD 0.75 Win98 pilot: the CLI has already decrypted MDX metadata.
 * This worker validates the compact mount packet and PVD against the
 * actual backing file before changing the active unit. No file I/O or
 * allocation occurs on the IOS call-down / SCSI-resume stack. */
static NTSTATUS
RcdWorkerMountMdx(PRCD_WORK_ITEM Item)
{
    PRCD_MDX_MOUNT packet;
    PRCD_MDX_RUNTIME runtime;
    PRCD_UNIT_STATE unit;
    RCD_R0_PAGE_CACHE page;
    RCD_MDX_READ_CONTEXT io;
    RCD_MDX_U8 *buffers;
    UCHAR imageHeader[64];
    PUCHAR pvd;
    ULONG ringHandle, ringBytes, allocationBytes, entries, volumeSectors, i;
    ULONG footerOffset;
    NTSTATUS status;
    PRCD_DPM_PROFILE dpmCopy=NULL;
    ULONG dpmOffset;
    int mdxCode;

    if (Item == NULL || Item->Target >= RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active ||
        Item->DiscMapBuffer == NULL ||
        Item->DiscMapBytes < RCD_MDX_MOUNT_HEAD_BYTES)
        return STATUS_INVALID_PARAMETER;
    packet = (PRCD_MDX_MOUNT)Item->DiscMapBuffer;
    if (packet->Signature != RCD_MDX_MOUNT_SIGNATURE ||
        packet->Version != RCD_MDX_MOUNT_VERSION ||
        packet->TotalBytes != Item->DiscMapBytes ||
        (packet->TableOffset &&
         packet->GroupCount > RCD_MDX_MOUNT_MAX_GROUPS))
        return STATUS_INVALID_PARAMETER;

    entries = packet->TableOffset ? packet->GroupCount : 0;
    allocationBytes = sizeof(RCD_MDX_RUNTIME) +
                      entries * sizeof(RCD_MDX_GROUP) +
                      (entries ? 2U * RCD_MDX_GROUP_BUFFER : 0);
    runtime = (PRCD_MDX_RUNTIME)ExAllocatePool(NonPagedPool,
                                                allocationBytes);
    if (runtime == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(runtime, allocationBytes);
    mdxCode = RcdMdxValidateMount(packet,Item->DiscMapBytes,
                                  &runtime->Image,
                                  entries ? runtime->FirstGroup : NULL,
                                  entries);
    if (mdxCode != RCD_MDX_OK) {
        ExFreePool(runtime);
        return STATUS_INVALID_PARAMETER;
    }
    if (entries) {
        buffers = (RCD_MDX_U8 *)(runtime->FirstGroup + entries);
        RcdMdxSetBuffers(&runtime->Image,buffers,
                          buffers + RCD_MDX_GROUP_BUFFER);
    }
    if (!gRcdFileOpen || !gRcdFileRead || !gRcdFileClose) {
        ExFreePool(runtime);
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* Open through the existing PDR/IFSMgr global-handle bridge, not Zw. */
    ringBytes = 0;
    ringHandle = gRcdFileOpen(packet->AnsiPath,&ringBytes);
    if (ringHandle == 0 || ringBytes != packet->ImageBytes) {
        if (ringHandle)
            (VOID)gRcdFileClose(ringHandle);
        ExFreePool(runtime);
        return STATUS_INVALID_PARAMETER;
    }
    pvd = (PUCHAR)ExAllocatePool(NonPagedPool,RCD_SECTOR_SIZE);
    RtlZeroMemory(&page,sizeof(page));
    status = STATUS_SUCCESS;
    if (!pvd)
        status = STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status))
        status = RcdWindowPageReady98(&page);
    if (NT_SUCCESS(status)) {
        io.Handle = ringHandle;
        io.FileBytes = ringBytes;
        io.PageCache = &page;
        if (!RcdMdxRingRead98(&io,0,imageHeader,sizeof(imageHeader)) ||
            !RcdMdxHasMagic(imageHeader) ||
            imageHeader[16] != 2 || imageHeader[17] > 1 ||
            imageHeader[44] != 255 || imageHeader[45] != 255 ||
            imageHeader[46] != 255 || imageHeader[47] != 255 ||
            imageHeader[52] || imageHeader[53] ||
            imageHeader[54] || imageHeader[55])
            status = STATUS_INVALID_PARAMETER;
    }
    if (NT_SUCCESS(status)) {
        footerOffset = (ULONG)imageHeader[48] |
                       ((ULONG)imageHeader[49] << 8) |
                       ((ULONG)imageHeader[50] << 16) |
                       ((ULONG)imageHeader[51] << 24);
        if (!footerOffset || footerOffset >= packet->ImageBytes ||
            (packet->TableOffset && packet->TableOffset >= footerOffset))
            status = STATUS_INVALID_PARAMETER;
        /* Non-compressed layouts must end exactly at their MDX footer.
         * This distinguishes 2048-byte MODE1 from 2336-byte MODE2. */
        if (!packet->TableOffset &&
            packet->BaseOffset +
            packet->SectorCount * packet->RawSectorBytes != footerOffset)
            status = STATUS_INVALID_PARAMETER;
    }
    if (NT_SUCCESS(status)) {
        mdxCode = RcdMdxReadSector(&runtime->Image,16,pvd,&io,
                                   RcdMdxRingRead98,RcdMdxInflateRaw);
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
    /* DEV10: verify the last compressed/uncompressed MDX data sector
     * before advertising sectors outside the ISO9660 volume. */
    if (NT_SUCCESS(status) && runtime->Image.SectorCount > volumeSectors &&
        RcdMdxReadSector(&runtime->Image,
                         runtime->Image.SectorCount - 1,pvd,&io,
                         RcdMdxRingRead98,RcdMdxInflateRaw) == RCD_MDX_OK)
        volumeSectors = runtime->Image.SectorCount;
    if (page.Allocation)
        ExFreePool(page.Allocation);
    if (pvd)
        ExFreePool(pvd);
    if (!NT_SUCCESS(status)) {
        (VOID)gRcdFileClose(ringHandle);
        ExFreePool(runtime);
        return status;
    }

    if (!RcdMountStageWorker98(Item)) {
        (VOID)gRcdFileClose(ringHandle);
        ExFreePool(runtime);
        return STATUS_DEVICE_NOT_READY;
    }
    RcdUnitFileAcquire(Item->Target);
    status = KeWaitForSingleObject(&gRcdCueGate,Executive,KernelMode,
                                   FALSE,NULL);
    if (!NT_SUCCESS(status)) {
        RcdUnitFileRelease(Item->Target);
        (VOID)gRcdFileClose(ringHandle);
        ExFreePool(runtime);
        return status;
    }
    if (packet->Version==RCD_MDX_MOUNT_DPM_VERSION) {
        dpmOffset=RcdMdxMountDpmOffset(packet);
        dpmCopy=RcdDpmProfileCopy((const UCHAR *)packet+dpmOffset,
                    Item->DiscMapBytes-dpmOffset,packet->SectorCount);
        if (!dpmCopy) {
            KeSetEvent(&gRcdCueGate,IO_NO_INCREMENT,FALSE);
            RcdUnitFileRelease(Item->Target);
            (VOID)gRcdFileClose(ringHandle);
            ExFreePool(runtime);
            return STATUS_INVALID_PARAMETER;
        }
    }
    unit = &gRcdUnits[Item->Target];
    RcdWindowInvalidateTarget98(Item->Target);
    if (unit->IsoHandle)
        ZwClose(unit->IsoHandle);
    unit->IsoHandle = NULL;
    if (unit->IsoR0Handle)
        (VOID)gRcdFileClose(unit->IsoR0Handle);
    unit->IsoR0Handle = 0;
    RcdCloseCueFiles98(unit);
    RcdFreeDiscMap(Item->Target);

    unit->DiscMap = runtime;
    unit->DiscMapBytes = 0; /* not a CUE DiscMap v1 */
    RcdDpmAttachUnit(unit, dpmCopy, dpmCopy);
    unit->IsoR0Handle = ringHandle;
    unit->IsoR0Size = ringBytes;
    unit->MountedImageType = RCD_IMAGE_TYPE_MDX;
    unit->SectorCount = volumeSectors;
    unit->ReadBlockBytes = RCD_SECTOR_SIZE;
    unit->MediaPresent = 1;
    RcdQReset(Item->Target);
    RcdQSetMedia(Item->Target,0,RcdBusHasAnySub(unit));
    unit->UnitAttention = 0;
    unit->LastStatus = STATUS_SUCCESS;
    for (i = 0; i < RCD_MAX_PATH - 1 && packet->WidePath[i]; ++i)
        unit->MountedPath[i] = (WCHAR)packet->WidePath[i];
    unit->MountedPath[i] = 0;
    RcdAudioResetTarget(Item->Target);
    RcdRememberUnitSense(Item->Target,0,0,0);
    KeSetEvent(&gRcdCueGate,IO_NO_INCREMENT,FALSE);
    RcdUnitFileRelease(Item->Target);
    return STATUS_SUCCESS;
}

#include "..\GENERAL\BUS_DISC_FREE.H"

static NTSTATUS
RcdWorkerMountMdxMulti(PRCD_WORK_ITEM Item)
{
    PRCD_MDX_MULTI_MOUNT packet;
    RCD_MDX_MULTI_RUNTIME *runtime;
    PRCD_UNIT_STATE unit;
    RCD_R0_PAGE_CACHE page;
    RCD_MDX_READ_CONTEXT io;
    RCD_MDX_U8 header[64];
    PUCHAR pvd;
    ULONG fileHandle,fileBytes,footer,volumeSectors,i;
    NTSTATUS status;
    PRCD_DPM_PROFILE dpmCopy=NULL;
    const RCD_MDX_U8 *dpmSuffix;
    RCD_MDX_U32 dpmBytes;

    if (!Item || Item->Target>=RCD_DT_UNIT_COUNT ||
        !gRcdUnits[Item->Target].Active || !Item->DiscMapBuffer ||
        Item->DiscMapBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES ||
        !gRcdFileOpen || !gRcdFileRead || !gRcdFileClose)
        return STATUS_INVALID_PARAMETER;
    packet=(PRCD_MDX_MULTI_MOUNT)Item->DiscMapBuffer;
    runtime=RcdMultiNewRuntime(packet,Item->DiscMapBytes,RcdMdxRingRead98);
    if (!runtime) return STATUS_INVALID_PARAMETER;
    fileBytes=0;
    fileHandle=gRcdFileOpen(packet->AnsiPath,&fileBytes);
    if (!fileHandle || fileBytes!=packet->ImageBytes) {
        if (fileHandle) (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return STATUS_INVALID_PARAMETER;
    }
    pvd=(PUCHAR)ExAllocatePool(NonPagedPool,RCD_SECTOR_SIZE);
    RtlZeroMemory(&page,sizeof(page));
    status=pvd ? RcdWindowPageReady98(&page) :
                 STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status)) {
        io.Handle=fileHandle;
        io.FileBytes=fileBytes;
        io.PageCache=&page;
        if (!RcdMdxRingRead98(&io,0,header,sizeof(header)) ||
            !RcdMdxHasMagic(header) || header[16]!=2 || header[17]>1 ||
            header[44]!=255 || header[45]!=255 ||
            header[46]!=255 || header[47]!=255 ||
            header[52] || header[53] || header[54] || header[55])
            status=STATUS_INVALID_PARAMETER;
    }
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
    /* DEV10: only an uninterrupted all-data disc is eligible for full
     * physical capacity. Keep audio and non-stored gaps on the old path. */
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
    if (page.Allocation) ExFreePool(page.Allocation);
    if (pvd) ExFreePool(pvd);
    if (!NT_SUCCESS(status)) {
        (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return status;
    }

    if (!RcdMountStageWorker98(Item)) {
        (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return STATUS_DEVICE_NOT_READY;
    }
    RcdUnitFileAcquire(Item->Target);
    status=KeWaitForSingleObject(&gRcdCueGate,Executive,KernelMode,
                                  FALSE,NULL);
    if (!NT_SUCCESS(status)) {
        RcdUnitFileRelease(Item->Target);
        (VOID)gRcdFileClose(fileHandle);
        RcdMultiFreeRuntime(runtime);
        return status;
    }
    dpmSuffix=RcdMdxMultiDpmSuffix(packet,Item->DiscMapBytes,&dpmBytes);
    if (RCD_MDX_MULTI_HAS_DPM(packet->Version)) {
        dpmCopy=RcdDpmProfileCopy(dpmSuffix,dpmBytes,packet->LeadOutLba);
        if (!dpmCopy) {
            KeSetEvent(&gRcdCueGate,IO_NO_INCREMENT,FALSE);
            RcdUnitFileRelease(Item->Target);
            (VOID)gRcdFileClose(fileHandle);
            RcdMultiFreeRuntime(runtime);
            return STATUS_INVALID_PARAMETER;
        }
    }
    unit=&gRcdUnits[Item->Target];
    RcdWindowInvalidateTarget98(Item->Target);
    if (unit->IsoHandle) ZwClose(unit->IsoHandle);
    unit->IsoHandle=NULL;
    if (unit->IsoR0Handle) (VOID)gRcdFileClose(unit->IsoR0Handle);
    unit->IsoR0Handle=0;
    RcdCloseCueFiles98(unit);
    RcdFreeDiscMap(Item->Target);
    unit->DiscMap=runtime;
    unit->DiscMapBytes=0;
    RcdDpmAttachUnit(unit, dpmCopy, dpmCopy);
    unit->IsoR0Handle=fileHandle;
    unit->IsoR0Size=fileBytes;
    unit->MountedImageType=RCD_IMAGE_TYPE_MDX_MULTI;
    unit->SectorCount=volumeSectors; /* ISO readable data, not CDDA tail */
    unit->ReadBlockBytes=RCD_SECTOR_SIZE;
    unit->MediaPresent=1;
    RcdQReset(Item->Target);
    RcdQSetMedia(Item->Target,0,RcdBusHasAnySub(unit));
    unit->UnitAttention=0;
    unit->LastStatus=STATUS_SUCCESS;
    for (i=0;i<RCD_MAX_PATH-1 && packet->WidePath[i];++i)
        unit->MountedPath[i]=(WCHAR)packet->WidePath[i];
    unit->MountedPath[i]=0;
    RcdAudioResetTarget(Item->Target);
    RcdRememberUnitSense(Item->Target,0,0,0);
    KeSetEvent(&gRcdCueGate,IO_NO_INCREMENT,FALSE);
    RcdUnitFileRelease(Item->Target);
    return STATUS_SUCCESS;
}

#include "..\GENERAL\BUS_DISC_MAP_DIAG.H"

static NTSTATUS
RcdUnmountTarget(ULONG Target)
{
    PRCD_WORK_ITEM item;
    NTSTATUS status;

    if (Target >= RCD_DT_UNIT_COUNT) {
        return STATUS_INVALID_PARAMETER;
    }
    RcdAudioResetTarget(Target);

    if (!gRcdWorkerStarted) {
        RcdUnitFileAcquire(Target);
        RcdWindowInvalidateTarget98(Target);
        (VOID)KeWaitForSingleObject(&gRcdCueGate, Executive, KernelMode,
                                     FALSE, NULL);
        if (gRcdUnits[Target].IsoHandle != NULL) {
            ZwClose(gRcdUnits[Target].IsoHandle);
            gRcdUnits[Target].IsoHandle = NULL;
        }
        if (gRcdUnits[Target].IsoR0Handle != 0 && gRcdFileClose != NULL)
            (VOID)gRcdFileClose(gRcdUnits[Target].IsoR0Handle);
        gRcdUnits[Target].IsoR0Handle = 0;
        gRcdUnits[Target].IsoR0Size = 0;
        RcdCloseCueFiles98(&gRcdUnits[Target]);
        gRcdUnits[Target].MountedImageType = 0;
        gRcdUnits[Target].MediaPresent = 0;
        gRcdUnits[Target].SectorCount = 0;
        gRcdUnits[Target].ReadBlockBytes = RCD_SECTOR_SIZE;
        gRcdUnits[Target].MountedPath[0] = 0;
        RcdFreeDiscMap(Target);
        gRcdUnits[Target].UnitAttention = 0;
        RcdRememberUnitSense(Target, 0x02, 0x3A, 0x00);
        KeSetEvent(&gRcdCueGate, IO_NO_INCREMENT, FALSE);
        RcdUnitFileRelease(Target);
        return STATUS_SUCCESS;
    }

    item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                          sizeof(RCD_WORK_ITEM));
    if (item == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    RtlZeroMemory(item, sizeof(*item));
    item->Type = RcdWorkUnmount;
    item->Target = Target;
    status = RcdSubmitControlWork(item);
    gRcdBusContext.LastBackendStatus = status;
    ExFreePool(item);
    return status;
}

/* Explicit UNMOUNT and Win98 REMOVE use the staged worker so notification
 * happens while the old image and its handles are still available.
 * No timeout can abandon a queued work-item: its memory and events remain
 * owned by this control call until the worker has completed. */
static NTSTATUS
RcdSubmitUnmountWork98(ULONG Target)
{
    PRCD_WORK_ITEM item;
    NTSTATUS status;
    BOOLEAN fenced;
    ULONG removed;

    if (Target >= RCD_DT_UNIT_COUNT)
        return STATUS_INVALID_PARAMETER;
    /* An empty target needs no IOS media-removal handshake.  A mounted
     * target must never bypass the staged quiesce/drain/notify path. */
    if (!gRcdUnits[Target].MediaPresent)
        return RcdUnmountTarget(Target);
    if (!gRcdWorkerStarted)
        return STATUS_DEVICE_NOT_READY;

    item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                          sizeof(RCD_WORK_ITEM));
    if (item == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(item, sizeof(*item));
    item->Type = RcdWorkUnmount;
    item->Target = Target;
    item->WaitForCompletion = TRUE;
    item->MountReplace = TRUE;
    KeInitializeEvent(&item->DoneEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&item->MountReadyEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&item->MountCommitEvent, NotificationEvent, FALSE);
    RcdQueueWork(item);

    status = KeWaitForSingleObject(&item->MountReadyEvent,
                                    Executive, KernelMode, FALSE, NULL);
    fenced = FALSE;
    if (NT_SUCCESS(status) && item->MountReady) {
        fenced = RcdBeginMediaQuiesce98(Target);
        if (!fenced || !RcdWaitMediaDrain98(Target)) {
            item->MountAbort = TRUE;
            status = STATUS_DEVICE_BUSY;
        } else {
            removed = RcdNotifyMediaChange(Target, 0);
            if (!removed) {
                item->MountAbort = TRUE;
                status = STATUS_DEVICE_NOT_READY;
            } else {
                RcdAudioResetTarget(Target);
            }
        }
        KeSetEvent(&item->MountCommitEvent, IO_NO_INCREMENT, FALSE);
    }
    /* Always retire the staged worker before releasing its memory. */
    (VOID)KeWaitForSingleObject(&item->DoneEvent, Executive,
                                 KernelMode, FALSE, NULL);
    if (fenced)
        RcdEndMediaQuiesce98(Target);
    if (NT_SUCCESS(status))
        status = item->Status;
    if (NT_SUCCESS(status))
        InterlockedExchange((PLONG)&gRcdPreventRemoval[Target], 0);
    ExFreePool(item);
    return status;
}

#define RCD_UNIT_SAFE_MEDIA_CHANGE98 1
#include "..\GENERAL\BUS_UNITS.H"
#undef RCD_UNIT_SAFE_MEDIA_CHANGE98

#include "REMOVE_TARGET.H"
#include "ADD_TARGET.H"


static NTSTATUS
RcdFdoPnp(
    PDEVICE_OBJECT DeviceObject,
    PRCD_DEVICE_EXTENSION Ext,
    PIRP Irp,
    PIO_STACK_LOCATION IrpSp
    )
{
    NTSTATUS status;
    KIRQL oldIrql;

    switch (IrpSp->MinorFunction) {

    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (IrpSp->Parameters.QueryDeviceRelations.Type == BusRelations) {
            status = RcdBuildBusRelations(Ext, Irp);
            if (!NT_SUCCESS(status)) {
                return RcdComplete(Irp, status, 0);
            }

            /*
             * We are the bus function driver for this devnode.  Preserve
             * our relation list and let the lower/root PDO see the IRP too.
             */
            IoCopyCurrentIrpStackLocationToNext(Irp);
            return IoCallDriver(Ext->LowerDeviceObject, Irp);
        }
        break;

    case IRP_MN_REMOVE_DEVICE:
        IoCopyCurrentIrpStackLocationToNext(Irp);
        status = IoCallDriver(Ext->LowerDeviceObject, Irp);

        IoDetachDevice(Ext->LowerDeviceObject);

        /* Serialize the parent pointer with child REMOVE. */
        KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
        if (gRcdBusContext.FunctionalDeviceObject == DeviceObject)
            gRcdBusContext.FunctionalDeviceObject = NULL;
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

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
        gRcdRemoveTarget = NULL;
        gRcdAddTarget = NULL;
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
    KIRQL oldIrql;
    ULONG i;

    switch (IrpSp->MinorFunction) {

    case IRP_MN_START_DEVICE:
        Ext->Started = TRUE;
        gRcdDiag.ChildStarted = 1;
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

        KeAcquireSpinLock(&gRcdAsyncLock, &oldIrql);
        if (parentExt != NULL &&
            parentExt->Signature == RCD_BUS_SIGNATURE &&
            parentExt->Kind == RCD_KIND_FDO &&
            parentExt->ChildPdo == DeviceObject) {
            parentExt->ChildPdo = NULL;
            gRcdRemoveTarget = NULL;
            gRcdAddTarget = NULL;
        }
        KeReleaseSpinLock(&gRcdAsyncLock, oldIrql);

#if !RCD_RELEASE_BUILD
        DbgPrint("RCDBUS: child REMOVE_DEVICE %08lX\n", (ULONG)DeviceObject);
#else
((void)0);
#endif
        RcdComplete(Irp, STATUS_SUCCESS, 0);
        IoDeleteDevice(DeviceObject);
        return STATUS_SUCCESS;

    case IRP_MN_QUERY_ID:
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

            /* Reap even if the initiating process was closed. A new
             * control transaction cannot overtake the scheduled removal. */
            RcdReapRemove98();
            RcdReapAdd98();

            if (code == IOCTL_RCD_QUIESCE_WORKER) {
                NTSTATUS status = RcdQuiesceWorkerForUninstall();
                return RcdComplete(Irp, status, 0);
            }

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

            /* Optional Pentium TSC baseline. CPUID is checked only at ARM,
             * never during a SCSI request; 486 and Win95 paths are inert. */
            if (code == IOCTL_RCD_CPU_STATUS ||
                code == IOCTL_RCD_CPU_CLEAR ||
                code == IOCTL_RCD_CPU_STOP) {
                PRCD_CPU_PROFILE request;
                PRCD_CPU_PROFILE profile;
                ULONG target;
                BOOLEAN tscSupported = FALSE;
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
                    tscSupported = RcdCpuHasTsc();
                    if (!tscSupported)
                        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
                }
                KeAcquireSpinLock(&gRcd98WindowLock, &irq);
                profile = &gRcdCpuProfiles[target];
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
                KeReleaseSpinLock(&gRcd98WindowLock, irq);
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
                KeAcquireSpinLock(&gRcd98WindowLock, &irq);
                profile = &gRcdCcdProfiles[target];
                if (code == IOCTL_RCD_CCD_PERF_CLEAR) {
                    RtlZeroMemory(profile, sizeof(*profile));
                    profile->Version = RCD_CCD_PROFILE_VERSION;
                    profile->Target = target;
                    profile->Enabled = 1;
                    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i)
                        if (gRcd98Windows[i].Target == target)
                            gRcd98Windows[i].ProfileTracked = FALSE;
                } else if (code == IOCTL_RCD_CCD_PERF_STOP) {
                    profile->ResidentUnused = 0;
                    for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
                        PRCD_98_READ_WINDOW slot = &gRcd98Windows[i];
                        if (slot->Ready && slot->ProfileTracked &&
                            slot->Target == target)
                            profile->ResidentUnused += slot->Blocks -
                                RcdCcdProfileCountUsed(slot->ProfileUsedMask);
                        if (slot->Target == target)
                            slot->ProfileTracked = FALSE;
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
                        for (i = 0; i < RCD_98_WINDOW_COUNT; ++i) {
                            PRCD_98_READ_WINDOW slot = &gRcd98Windows[i];
                            if (slot->Ready && slot->ProfileTracked &&
                                slot->Target == target)
                                result.ResidentUnused += slot->Blocks -
                                    RcdCcdProfileCountUsed(slot->ProfileUsedMask);
                        }
                    }
                    *request = result;
                }
                KeReleaseSpinLock(&gRcd98WindowLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS,
                    code == IOCTL_RCD_CCD_PERF_STATUS ?
                    sizeof(RCD_CCD_PROFILE) : 0);
            }
            if (code == IOCTL_RCD_SCSI_PROBE) {
                KIRQL irq;
                if (irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_SCSI_PROBE) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                KeAcquireSpinLock(&gRcdScsiProbeLock, &irq);
                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer,
                              &gRcdScsiProbe, sizeof(gRcdScsiProbe));
                KeReleaseSpinLock(&gRcdScsiProbeLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS,
                                   sizeof(RCD_SCSI_PROBE));
            }
            if (code == IOCTL_RCD_SCSI_READTRACE) {
                KIRQL irq;
                if (irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(RCD_READ_TRACE) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                KeAcquireSpinLock(&gRcdReadTraceLock, &irq);
                RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer,
                              &gRcdReadTrace, sizeof(gRcdReadTrace));
                KeReleaseSpinLock(&gRcdReadTraceLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS,
                                   sizeof(RCD_READ_TRACE));
            }
            if (code == IOCTL_RCD_SCSI_ARM ||
                code == IOCTL_RCD_SCSI_STOP) {
                KIRQL irq;
                KeAcquireSpinLock(&gRcdScsiProbeLock, &irq);
                if (code == IOCTL_RCD_SCSI_ARM) {
                    RtlZeroMemory(&gRcdScsiProbe, sizeof(gRcdScsiProbe));
                    gRcdScsiProbe.Version = RCD_SCSI_PROBE_VERSION;
                    gRcdScsiProbe.Enabled = 1;
                } else {
                    gRcdScsiProbe.Enabled = 0;
                }
                KeReleaseSpinLock(&gRcdScsiProbeLock, irq);
                KeAcquireSpinLock(&gRcdReadTraceLock, &irq);
                if (code == IOCTL_RCD_SCSI_ARM)
                    RcdReadTraceReset(&gRcdReadTrace);
                else
                    gRcdReadTrace.Enabled = 0;
                KeReleaseSpinLock(&gRcdReadTraceLock, irq);
                return RcdComplete(Irp, STATUS_SUCCESS, 0);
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
                PRCD_WORK_ITEM item;
                NTSTATUS status;
                ULONG target;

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


                item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                                      sizeof(RCD_WORK_ITEM));
                if (item == NULL) {
                    return RcdComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);
                }
                RtlZeroMemory(item, sizeof(*item));
                item->Type = RcdWorkMount;
                item->Target = target;
                RtlCopyMemory(item->Path, request->Path, sizeof(item->Path));

                status = RcdMountTransaction98(item);
                gRcdBusContext.LastBackendStatus = status;
                ExFreePool(item);

                /* Worker already freed the previous DiscMap at commit. */
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_MOUNT_DISC_MAP) {
                PRCD_DISC_MAP_HEADER hdr;
                PRCD_WORK_ITEM item;
                NTSTATUS status;
                ULONG inputBytes;
                ULONG target;

                inputBytes = irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    inputBytes < sizeof(RCD_DISC_MAP_HEADER))
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);

                hdr = (PRCD_DISC_MAP_HEADER)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(hdr->Target);
                if (target == RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);


                item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                                      sizeof(RCD_WORK_ITEM));
                if (item == NULL)
                    return RcdComplete(Irp, STATUS_INSUFFICIENT_RESOURCES, 0);

                RtlZeroMemory(item, sizeof(*item));
                item->Type = RcdWorkMountDisc;
                item->Target = target;
                item->DiscMapBuffer = Irp->AssociatedIrp.SystemBuffer;
                item->DiscMapBytes = inputBytes;

                status = RcdMountTransaction98(item);
                gRcdBusContext.LastBackendStatus = status;
                ExFreePool(item);

                /* MOUNT transaction already announced new media to IOS. */
                return RcdComplete(Irp, status, 0);
            }

            if (code == IOCTL_RCD_MOUNT_MDX) {
                PRCD_MDX_MOUNT packet;
                PRCD_WORK_ITEM item;
                NTSTATUS status;
                ULONG inputBytes;
                ULONG target;

                inputBytes = irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (Irp->AssociatedIrp.SystemBuffer == NULL ||
                    inputBytes < RCD_MDX_MOUNT_HEAD_BYTES)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                packet = (PRCD_MDX_MOUNT)Irp->AssociatedIrp.SystemBuffer;
                target = RcdResolveTarget(packet->Target);
                if (target == RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp, STATUS_NO_SUCH_DEVICE, 0);
                item = (PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,
                                                      sizeof(*item));
                if (!item)
                    return RcdComplete(Irp,STATUS_INSUFFICIENT_RESOURCES,0);
                RtlZeroMemory(item,sizeof(*item));
                item->Type = RcdWorkMountMdx;
                item->Target = target;
                item->DiscMapBuffer = packet;
                item->DiscMapBytes = inputBytes;
                status = RcdMountTransaction98(item);
                gRcdBusContext.LastBackendStatus = status;
                ExFreePool(item);
                /* MOUNT transaction already announced new media to IOS. */
                return RcdComplete(Irp,status,0);
            }

            if (code == IOCTL_RCD_MOUNT_MDX_MULTI) {
                PRCD_MDX_MULTI_MOUNT packet;
                PRCD_WORK_ITEM item;
                NTSTATUS status;
                ULONG inputBytes,target;
                inputBytes=irpSp->Parameters.DeviceIoControl.InputBufferLength;
                if (!Irp->AssociatedIrp.SystemBuffer ||
                    inputBytes<RCD_MDX_MULTI_MOUNT_HEAD_BYTES)
                    return RcdComplete(Irp,STATUS_BUFFER_TOO_SMALL,0);
                packet=(PRCD_MDX_MULTI_MOUNT)Irp->AssociatedIrp.SystemBuffer;
                target=RcdResolveTarget(packet->Target);
                if (target==RCD_TARGET_DEFAULT)
                    return RcdComplete(Irp,STATUS_NO_SUCH_DEVICE,0);
                item=(PRCD_WORK_ITEM)ExAllocatePool(NonPagedPool,sizeof(*item));
                if (!item) return RcdComplete(Irp,STATUS_INSUFFICIENT_RESOURCES,0);
                RtlZeroMemory(item,sizeof(*item));
                item->Type=RcdWorkMountMdxMulti;
                item->Target=target;
                item->DiscMapBuffer=packet;
                item->DiscMapBytes=inputBytes;
                status=RcdMountTransaction98(item);
                gRcdBusContext.LastBackendStatus=status;
                ExFreePool(item);
                /* MOUNT transaction already announced new media to IOS. */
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

                if (InterlockedExchange((PLONG)&gRcdMediaControlBusy, 1) != 0)
                    return RcdComplete(Irp, STATUS_DEVICE_BUSY, 0);
                status = RcdSubmitUnmountWork98(target);
                gRcdBusContext.LastBackendStatus = status;
                InterlockedExchange((PLONG)&gRcdMediaControlBusy, 0);
                return RcdComplete(Irp, status, 0);
            }

            /* Reject legacy clients before they can trigger a refresh. */
            if (code == IOCTL_RCD_DRIVE_ADD)
                return RcdComplete(Irp, STATUS_INVALID_DEVICE_REQUEST, 0);

            if (code == IOCTL_RCD_ADD_START) {
                PRCD_DRIVE_REQUEST request;
                NTSTATUS status;
                ULONG token;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_DRIVE_REQUEST) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(ULONG) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                request = (PRCD_DRIVE_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                status = RcdStartAdd98(request->Letter, &token);
                gRcdBusContext.LastBackendStatus = status;
                if (NT_SUCCESS(status))
                    *(PULONG)Irp->AssociatedIrp.SystemBuffer = token;
                return RcdComplete(Irp, status,
                                   NT_SUCCESS(status) ? sizeof(ULONG) : 0);
            }

            if (code == IOCTL_RCD_ADD_POLL) {
                ULONG token;
                ULONG result;
                NTSTATUS status;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(ULONG) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(ULONG) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                token = *(PULONG)Irp->AssociatedIrp.SystemBuffer;
                status = RcdPollAdd98(token, &result);
                if (NT_SUCCESS(status))
                    *(PULONG)Irp->AssociatedIrp.SystemBuffer = result;
                return RcdComplete(Irp, status,
                                   NT_SUCCESS(status) ? sizeof(ULONG) : 0);
            }

            if (code == IOCTL_RCD_DRIVE_REMOVE) {
                PRCD_DRIVE_REQUEST request;
                NTSTATUS status;
                ULONG token;

                /* An old CLI cannot observe the asynchronous result.
                 * Fail closed instead of silently falling back to refresh. */
                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(RCD_DRIVE_REQUEST) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(ULONG) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL) {
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                }
                request = (PRCD_DRIVE_REQUEST)Irp->AssociatedIrp.SystemBuffer;
                status = RcdStartRemove98(request->Target, request->Letter, &token);
                gRcdBusContext.LastBackendStatus = status;
                if (NT_SUCCESS(status))
                    *(PULONG)Irp->AssociatedIrp.SystemBuffer = token;
                return RcdComplete(Irp, status,
                                   NT_SUCCESS(status) ? sizeof(ULONG) : 0);
            }

            if (code == IOCTL_RCD_REMOVE_POLL) {
                ULONG token;
                ULONG result;
                NTSTATUS status;

                if (irpSp->Parameters.DeviceIoControl.InputBufferLength <
                        sizeof(ULONG) ||
                    irpSp->Parameters.DeviceIoControl.OutputBufferLength <
                        sizeof(ULONG) ||
                    Irp->AssociatedIrp.SystemBuffer == NULL)
                    return RcdComplete(Irp, STATUS_BUFFER_TOO_SMALL, 0);
                token = *(PULONG)Irp->AssociatedIrp.SystemBuffer;
                status = RcdPollRemove98(token, &result);
                if (NT_SUCCESS(status))
                    *(PULONG)Irp->AssociatedIrp.SystemBuffer = result;
                return RcdComplete(Irp, status,
                                   NT_SUCCESS(status) ? sizeof(ULONG) : 0);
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
                table->ActiveUnits = 0;

                for (i = 0; i < RCD_DT_UNIT_COUNT; i++) {
                    info = &table->Units[i];
                    info->Target = i;
                    if (RcdAddHidden98(i)) {
                        info->DesiredLetter = RCD_LETTER_AUTO;
                        info->ActualLetter = RCD_LETTER_AUTO;
                        continue;
                    }
                    info->Active = gRcdUnits[i].Active;
                    if (info->Active)
                        ++table->ActiveUnits;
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
            PoStartNextPowerIrp(Irp);
            return RcdComplete(Irp, STATUS_SUCCESS, 0);
        }

        return RcdComplete(Irp, STATUS_NOT_SUPPORTED, 0);
    }

    if (ext->Kind != RCD_KIND_FDO || ext->LowerDeviceObject == NULL) {
        return RcdComplete(Irp, STATUS_INVALID_DEVICE_STATE, 0);
    }

    if (irpSp->MajorFunction == IRP_MJ_POWER) {
        PoStartNextPowerIrp(Irp);
        IoCopyCurrentIrpStackLocationToNext(Irp);
        return PoCallDriver(ext->LowerDeviceObject, Irp);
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
        if (gRcdUnits[i].IsoHandle != NULL) {
            ZwClose(gRcdUnits[i].IsoHandle);
            gRcdUnits[i].IsoHandle = NULL;
        }
        if (gRcdUnits[i].IsoR0Handle != 0 && gRcdFileClose != NULL)
            (VOID)gRcdFileClose(gRcdUnits[i].IsoR0Handle);
        gRcdUnits[i].IsoR0Handle = 0;
        gRcdUnits[i].IsoR0Size = 0;
        RcdCloseCueFiles98(&gRcdUnits[i]);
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

/* Compile the MDX sector mapper in the existing one-object 98DDK SOURCES
 * build. Keep PDR, IOS, Win95 and BUILD.BAT unchanged. */
#include "..\FORMATS\MDX\IMAGE.C"
#include "..\FORMATS\MDX\MOUNT_PACKET.C"
#include "..\FORMATS\MDX\MULTITRACK.C"
#include "..\FORMATS\MDX\MULTITRACK_MOUNT.C"
#include "..\FORMATS\MDX\MULTITRACK_RUNTIME.C"
/* SOURCES intentionally builds the WDM/IOS control code with /Od.
 * Optimize ONLY the CPU-intensive, OS-independent DEFLATE functions;
 * do not change the compiler mode of the delicate bus/worker callbacks.
 * The MSVC optimize pragma is function-scoped, and the empty reset below
 * restores the baseline /Od setting. No SSE or post-486 instructions. */
#if defined(_MSC_VER)
#pragma optimize("gt", on)
#endif
#include "..\FORMATS\MDX\INFLATE.C"
/* Smaller than a full inflate library: short Huffman codes use a local
 * 9-bit table and long/partial codes retain the reference decoder. */
#define RCD_PUFF_FAST_TABLE 1
#include "..\THIRD_PARTY\PUFF.C"
#undef RCD_PUFF_FAST_TABLE
#if defined(_MSC_VER)
#pragma optimize("", on)
#endif
