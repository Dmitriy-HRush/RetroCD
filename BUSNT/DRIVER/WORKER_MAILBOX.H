/* NT09b: one mailbox and gate per target. Gate owned by miniport or control caller.
 * A pending timer retains the lease until drain after cancellation.
 * Worker alone owns image handle and publishes RESULT. */
#ifndef RCD_NT04_MAIL_H
#define RCD_NT04_MAIL_H
#include "TIMING.H"
#include "CONTROL_ABI.H"
#include "../SCSI/READ_RESULT.H"
#define RCD04_MAIL_ABI 20UL
/* Worker-published readable DATA extent, separate from disc lead-out. */
#define RCD04_OBSERVE_DATA_SECTORS 12UL
#define RCD04_FREE 0UL
#define RCD04_REQUESTED 1UL
#define RCD04_RESULT 2UL
#define RCD04_READ 1UL
#define RCD04_OPEN 2UL
#define RCD04_CLOSE 3UL
/* SCSI eject: worker takes ownership of Gate; no ControlDone waiter. */
#define RCD04_EJECT 5UL
/* NT08a.1: original 2352-byte MODE1 main-channel sectors. */
#define RCD04_READ_RAW_MODE1 8UL
#define RCD04_READ_RAW_XA1 9UL
#define RCD04_READ_RAW_XA2 10UL
#define RCD04_READ_RAW_BLOCK 11UL
#define RCD04_OBSERVE_RAW_BLOCK 13UL
#define RCD04_OBSERVE_IS_CCD 14UL
#define RCD04_OBSERVE_TOC_LBA 0x400UL
#define RCD04_OBSERVE_INDEX00 0x500UL
#define RCD04_OBSERVE_CCD_INDEX 0x80000000UL
#define RCD04_OBSERVE_HAS_SUB 15UL /* legacy CCD media capability */
#define RCD04_OBSERVE_SUB_AT 0x40000000UL /* low 30 bits: logical LBA */
#define RCD04_OBSERVE_SUB_LBA_MASK 0x3FFFFFFFUL
#define RCD04_READ_SUB 12UL
#define RCD04_BYTES 65536UL
typedef struct _RCD04_MAIL {
    ULONG State,Abi,Operation,Id,Lba,Length,Generation;
    ULONG ResultId,Status,Bytes,ResultGeneration,WorkerIrql;
    ULONG FailureKind,FailureLba; /* worker result only; reset per request */
    UCHAR Data[RCD04_BYTES];
    WCHAR Path[RCD04_PATH_CHARS];
} RCD04_MAIL;
static VOID Rcd04Publish(volatile ULONG *p,ULONG v)
{
    __asm {
        mov edx,p
        mov eax,v
        xchg dword ptr [edx],eax
    }
}
#ifndef RCD04_WORKER
__declspec(dllimport) ULONG __cdecl RcdFileControlBAt(ULONG target,const RCD04_REQUEST *q,RCD04_REPLY *r);
__declspec(dllimport) volatile RCD04_MAIL * __cdecl RcdFileStartAt(ULONG target);
__declspec(dllimport) ULONG __cdecl RcdFileSubmitAt(ULONG target);
__declspec(dllimport) ULONG __cdecl RcdFileObserveAt(ULONG target,ULONG selector);
__declspec(dllimport) VOID __cdecl RcdFileReleaseAt(ULONG target);
__declspec(dllimport) ULONG __cdecl RcdFileAcquireAt(ULONG target);
__declspec(dllimport) volatile RCD04_MAIL * __cdecl RcdFileStart(VOID);
__declspec(dllimport) ULONG __cdecl RcdFileAcquire(VOID);
__declspec(dllimport) VOID __cdecl RcdFileRelease(VOID);
__declspec(dllimport) ULONG __cdecl RcdFileSubmit(VOID);
__declspec(dllimport) ULONG __cdecl RcdFileObserve(ULONG selector);
__declspec(dllimport) ULONG __cdecl RcdFileControlB(const RCD04_REQUEST *request,RCD04_REPLY *reply);
#endif
#endif
