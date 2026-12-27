"""Host C89 checks of the real ADD mailbox and CLI; MASM/IOS is structural only."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]


def run(code):
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "test.c"
        exe = Path(tmp) / "test"
        src.write_text(code)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c89",
                        "-pedantic-errors", "-Wall", "-Wextra",
                        "-Wno-unused-function", "-I", str(root),
                        str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


run(r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "GENERAL/RCD_CONTROL_CODES.H"
typedef unsigned long ULONG;
typedef long LONG;
typedef LONG *PLONG;
typedef ULONG *PULONG;
typedef int NTSTATUS;
typedef int BOOLEAN;
typedef void *PVOID;
#define VOID void
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY (-1)
#define STATUS_DEVICE_NOT_READY (-2)
#define STATUS_INVALID_PARAMETER (-3)
#define STATUS_INVALID_DEVICE_STATE (-4)
#define STATUS_OBJECT_NAME_COLLISION (-5)
#define STATUS_INSUFFICIENT_RESOURCES (-6)
#define NT_SUCCESS(s) ((s)>=0)
#define RCD_DT_UNIT_COUNT 8
#define RCD_UNIT_SAFE_MEDIA_CHANGE98 1
#define RtlZeroMemory(p,n) memset(p,0,n)
#define RtlCopyMemory memcpy
#define PagedPool 0
#define IO_NO_INCREMENT 0
typedef struct { struct { NTSTATUS Status; ULONG Information; } IoStatus; } *PIRP;
static NTSTATUS RcdComplete(PIRP, NTSTATUS, ULONG);
static void *ExAllocatePool(int pool, ULONG bytes) { (void)pool; return malloc(bytes); }
static void IoCompleteRequest(PIRP irp, int inc) { (void)irp; (void)inc; }
static struct { ULONG Active, DesiredLetter, SenseKey, SenseAsc, MediaPresent; } gRcdUnits[8];
static ULONG gRcdActiveUnitCount, gRcdAddToken, gRcdAddResult;
static ULONG gRcdAddUnitIndex, mailbox, starts, polls, saves;
static LONG gRcdMediaControlBusy, gRcdAddPollBusy;
static int gRcdAdapterPresent=1, saveFail;
static ULONG actual[8];
static LONG InterlockedExchange(PLONG p, LONG x)
{ LONG old=*p; *p=x; return old; }
static ULONG RcdGetActualLetter(ULONG t) { return actual[t]; }
static void RcdSyncCurrentLetters(void) {}
static NTSTATUS RcdSavePersistentConfig(void)
{
    assert(gRcdMediaControlBusy && gRcdUnits[0].Active && gRcdUnits[0].MediaPresent);
    assert(gRcdUnits[gRcdAddUnitIndex].Active);
    ++saves;
    return saveFail?-1:0;
}
static ULONG callback(ULONG target, ULONG letter, ULONG start)
{
    assert(gRcdMediaControlBusy);
    assert(target != 0 && gRcdUnits[target].Active);
    assert(gRcdUnits[0].MediaPresent==1 && gRcdUnits[0].DesiredLetter==4);
    if (start) {
        ++starts;
        assert(letter==gRcdUnits[target].DesiredLetter);
    } else ++polls;
    return mailbox;
}
static ULONG (*gRcdAddTarget)(ULONG,ULONG,ULONG)=callback;
#include "GENERAL/BUS_UNITS.H"
#include "BUS98/ADD_TARGET.H"
int main(void)
{
    ULONG token, result, old, target;
    unsigned i;
    for (i=0;i<8;i++) actual[i]=RCD_LETTER_AUTO;
    gRcdUnits[0].Active=1;
    gRcdUnits[0].DesiredLetter=actual[0]=4;
    gRcdUnits[0].MediaPresent=1;
    gRcdActiveUnitCount=1;
    assert(RcdStartAdd98(4,&token)==STATUS_OBJECT_NAME_COLLISION);
    assert(!gRcdMediaControlBusy && !starts);
    mailbox=RCD_ADD_PENDING;
    assert(!RcdStartAdd98(5,&token));
    assert(token && starts==1 && gRcdMediaControlBusy && !saves);
    target=gRcdAddUnitIndex;
    assert(target==1 && RcdAddHidden98(target) && !RcdAddHidden98(0));
    assert(gRcdUnits[target].SenseKey==2 && gRcdUnits[target].SenseAsc==0x3A);
    assert(RcdStartAdd98(6,&old)==STATUS_DEVICE_BUSY && starts==1);
    assert(RcdPollAdd98(token+1,&result)==STATUS_INVALID_PARAMETER);
    assert(!RcdPollAdd98(token,&result) && result==RCD_ADD_PENDING);
    /* Client can disconnect: a later STATUS reaps without another START. */
    mailbox=RCD_ADD_DONE;
    actual[target]=5;
    RcdReapAdd98();
    assert(!gRcdMediaControlBusy && saves==1 && !RcdAddHidden98(target));
    assert(!RcdPollAdd98(token,&result) && result==RCD_ADD_DONE);
    assert(gRcdActiveUnitCount==2 && gRcdUnits[target].Active);

    /* Safe schedule failure / synchronous no-CONFIG: only new slot cleared. */
    mailbox=RCD_ADD_NO_CONFIG|1;
    old=token;
    assert(!RcdStartAdd98(6,&token) && token!=old);
    assert(!RcdPollAdd98(token,&result) && result==mailbox);
    assert(!gRcdMediaControlBusy && gRcdActiveUnitCount==2 && saves==1);
    assert(!gRcdUnits[2].Active && gRcdUnits[2].DesiredLetter==RCD_LETTER_AUTO);
    assert(RcdPollAdd98(old,&result)==STATUS_INVALID_PARAMETER);
    mailbox=0x11000UL;
    assert(!RcdStartAdd98(6,&token) && !gRcdUnits[2].Active);
    assert(gRcdUnits[0].MediaPresent && gRcdUnits[1].Active);

    /* A confirmed DCB cannot be rolled back on registry write failure. */
    mailbox=RCD_ADD_DONE;
    saveFail=1;
    actual[2]=6;
    assert(!RcdStartAdd98(6,&token));
    assert(!RcdPollAdd98(token,&result) && result==RCD_ADD_PERSIST_FAILED);
    assert(gRcdUnits[2].Active && !RcdAddHidden98(2) && !gRcdMediaControlBusy);

    /* CONFIG observed but registration/peer postcheck failed: quarantine. */
    mailbox=RCD_ADD_PENDING;
    assert(!RcdStartAdd98(7,&token));
    gRcdAdapterPresent=0;
    RcdReapAdd98();
    assert(gRcdAddResult==RCD_ADD_UNCERTAIN);
    assert(gRcdUnits[3].Active && RcdAddHidden98(3) && gRcdMediaControlBusy);
    assert(RcdStartAdd98(8,&old)==STATUS_DEVICE_BUSY);
    assert(gRcdUnits[0].MediaPresent==1 && actual[0]==4 && actual[1]==5);
    assert(saves==2);
    /* Simulate reboot, retaining fixture peers only. A registration failure
     * is passed through, never treated as success or safe to roll back. */
    gRcdAdapterPresent=1;
    gRcdMediaControlBusy=0;
    gRcdAddResult=0;
    gRcdUnits[3].Active=0;
    --gRcdActiveUnitCount;
    mailbox=(RCD_ADD_UNCERTAIN | 5UL);
    assert(!RcdStartAdd98(7,&token));
    assert(!RcdPollAdd98(token,&result) && result==mailbox);
    assert(gRcdMediaControlBusy && RcdAddHidden98(3) && saves==2);
    assert(RcdStartAdd98(8,&old)==STATUS_DEVICE_BUSY);
    /* A port confirmation cannot bypass the bus's final exact letter
     * check, even when the new DCB is already present at another letter. */
    gRcdMediaControlBusy=0;
    gRcdAddResult=0;
    gRcdUnits[3].Active=0;
    --gRcdActiveUnitCount;
    mailbox=RCD_ADD_DONE;
    actual[3]=9;
    assert(!RcdStartAdd98(7,&token));
    assert(!RcdPollAdd98(token,&result) && result==RCD_ADD_UNCERTAIN);
    assert(gRcdMediaControlBusy && RcdAddHidden98(3) && saves==2);
    assert(RcdStartAdd98(8,&old)==STATUS_DEVICE_BUSY);
    puts("PASS ADD driver: collision, reserve, pending, orphan reap, stale token, rollback, persistence, quarantine, peers");
    return 0;
}
''')

run(r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "GENERAL/RCD_CONTROL_CODES.H"
typedef unsigned int DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef void *LPVOID;
#define TRUE 1
#define FALSE 0
#define ERROR_INVALID_DATA 13
#define ERROR_BUSY 170
#define ERROR_GEN_FAILURE 31
static DWORD now, error, starts, polls, result, pending, bad;
static void SetLastError(DWORD e) { error=e; }
static DWORD GetTickCount(void) { return now; }
static void Sleep(DWORD n) { now+=n; }
static BOOL DeviceIoControl(HANDLE h,DWORD code,LPVOID in,DWORD bytes,
                            LPVOID out,DWORD outbytes,DWORD *got,LPVOID ov)
{
    (void)h; (void)ov;
    assert(in && bytes && out && outbytes==sizeof(DWORD));
    *got=sizeof(DWORD);
    if (code==IOCTL_RCD_ADD_START) {
        ++starts;
        if (bad==1) return FALSE;
        *(DWORD *)out=123;
        if (bad==2) *got=0;
    } else {
        assert(code==IOCTL_RCD_ADD_POLL && *(DWORD *)in==123);
        ++polls;
        *(DWORD *)out=polls<=pending?RCD_ADD_PENDING:result;
        if (bad==3) *got=0;
    }
    return TRUE;
}
#include "CONTROL/WIN98_ADD.H"
int main(void)
{
    DWORD req[2]={0,5};
    result=RCD_ADD_DONE;
    pending=2;
    assert(RcdAddDrive98(NULL,req,sizeof(req)) && starts==1 && polls==3);
    polls=0; pending=0; result=RCD_ADD_NO_CONFIG|2;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && error==ERROR_GEN_FAILURE);
    result=(RCD_ADD_UNCERTAIN | 5UL);
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && error==ERROR_GEN_FAILURE);
    result=RCD_ADD_PERSIST_FAILED;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)));
    polls=0; pending=200; now=0xFFFFFF00UL;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && polls==100 && error==ERROR_BUSY);
    bad=1; polls=0;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && !polls);
    bad=2;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && error==ERROR_INVALID_DATA && !polls);
    bad=3;
    assert(!RcdAddDrive98(NULL,req,sizeof(req)) && error==ERROR_INVALID_DATA && polls==1);
    assert(starts==8);
    puts("PASS ADD CLI: exact protocol, one START, bounded/wrapped time, malformed response, no legacy fallback");
    return 0;
}
''')

pdr = (root / "PDR/RCDPRT.ASM").read_text()
bus = (root / "BUS98/RCDBUS.C").read_text()
appy = pdr.split("RCD_AddAppy PROC NEAR")[1].split("RCD_AddAppy ENDP")[0]
start = pdr.split("RCD_AddTarget PROC NEAR")[1].split("RCD_AddTarget ENDP")[0]
check = pdr.split("RCD_AddCheckDcb PROC NEAR")[1].split("RCD_AddCheckDcb ENDP")[0]
assert "_SHELL_CallAtAppyTime" in start and "_CONFIGMG_Reenumerate_DevNode" not in start
assert appy.count("VxDCall _CONFIGMG_Reenumerate_DevNode")==1
assert appy.index("CAAFL_TIMEOUT") < appy.index("CM_REENUMERATE_SYNCHRONOUS")
assert "push DWORD PTR [rcd_add_devnode]" in appy and "rcd_parent_devnode" not in appy
assert appy.index("RCD_AA_Snapshot:") < appy.index("_CONFIGMG_Reenumerate_DevNode") < appy.index("RCD_AA_PostPeers:")
assert "rcd_add_peerletters+ecx*4" in appy and "rcd_add_seen" in appy and "rcd_add_changed" in appy
# Production confirmation retains every identity predicate and all callers
# accept only 1. Registration/peer changes remain uncertain, not rollback.
predicates = [
    "test esi, esi", "cmp esi, DWORD PTR [rcd_config_candidate+ebx*4]",
    "cmp esi, DWORD PTR [rcd_target_dcb+ebx*4]", "cmp edx, 25",
    "test eax, eax", "cmp edx, esi",
    "cmp esi, DWORD PTR [rcd_config_candidate+ebx*4]",
    "cmp esi, DWORD PTR [rcd_target_dcb+ebx*4]",
    "cmp DWORD PTR [esi], esi", "cmp WORD PTR [esi+3EH], 4342H",
    "cmp eax, 0C000H", "cmp eax, ebx", "cmp eax, DWORD PTR [ebp-4]",
]
branches = ["jz", "jne", "jne", "ja", "jnz"] + ["jne"] * 8
checks = re.findall(r"^    (.+)\n    (j\w+) RCD_ACD_Fail$", check, re.M)
assert checks == list(zip(predicates, branches))
assert len(re.findall(r"call RCD_AddCheckDcb\s+cmp eax, 1", appy)) == 3
assert "RCD_ACD_Fail:\n    xor eax, eax" in check
assert "rcd_add_config_error" not in pdr
assert "mov eax, 20010H" not in check
assert "RCD_AA_CheckNew:\n    mov ebx, 20005H" in appy
# Regression: manual letter association is not the CONFIG calldown.
# A failure of the optional request must not suppress the candidate or
# veto IOS's own assignment, and must not imply final ADD success.
config = pdr.split("RCD_CD:")[1].split("RCD_CD_Done:")[0]
assert config.index("jnz RCD_CD_InsertFailed") < config.index("mov DWORD PTR [rcd_config_candidate+eax*4], esi") < config.index("call RCD_AssociateDesiredLetter")
bind = config.split("call RCD_AssociateDesiredLetter")[1].split("RCD_CD_InsertFailed:")[0]
assert bind.strip() == "jmp RCD_CD_Done"
assert "AEP_result" not in bind
insert_fail = config.split("RCD_CD_InsertFailed:")[1]
assert "mov WORD PTR [ebx.AEP_result], AEP_FAILURE" in insert_fail
assert "rcd_config_candidate" not in insert_fail
assert "call RCD_AddCheckDcb\n    cmp eax, 1\n    jne RCD_AA_Done\n    cmp DWORD PTR [rcd_add_changed], 0\n    jne RCD_AA_Done\n    mov ebx, 1" in appy
assert "cmp eax, DWORD PTR [ebp-4]" in check
assert "cmp edx, esi" in check  # actual IOS mapping, not just DCB field

assert "ISP_GET_DCB" in check and "rcd_config_candidate" in check and "RCD_DCB_DRIVE_LETTER" in check
assert "cmp DWORD PTR [rcd_add_state], 2" in pdr.split("RCD_CD:")[1]
assert "call RCD_CancelAdd" in pdr.split("BeginProc RCD_EXIT")[1].split("EndProc RCD_EXIT")[0]
assert "call RCD_CancelAdd" in pdr.split("RCD_AEP0F:")[1].split("RCD_DI:")[0]
assert "OFFSET32 RCD_AddTarget" in pdr and "Interface->Callback3C" in bus
assert "RcdRefreshAdapter(" not in bus and "RcdRecoverFailedRefresh98(" not in bus
assert "IoInvalidateDeviceRelations(" not in (root / "BUS98/ADD_TARGET.H").read_text()
assert "RcdAddHidden98(i)" in bus and "RcdReapAdd98();" in bus
cli = (root / "RETROCD.C").read_text().split("static int CmdAdd(")[1].split("static int CmdRemove(")[0]
assert cli.index("RcdAddDrive98") < cli.index("IOCTL_RCD_DRIVE_ADD")
assert "IOCTL_RCD_ADD_START" not in (root / "BUS95/RCDBUS.C").read_text()
assert "IOCTL_RCD_ADD_START" not in (root / "PDR/RCDPRT95.ASM").read_text()
print("PASS ADD structural: Appy-only CONFIGMG, existing child, DCB/peer checks, cancel, no fallback, Win95 legacy")

# Regression for native C2065: actually preprocess the shared header in
# each platform mode. Keep the existing Win95 refresh and media guards.
for mode in ("95", "98"):
    expanded = subprocess.check_output(
        [os.environ.get("CC", "cc"), "-E", "-P", "-x", "c",
         "-DRCD_ASYNC_SUB_BUS" + mode,
         str(root / "GENERAL/BUS_ASYNC_SUB_POSITION.H")], text=True)
    if mode == "98":
        assert "gRcdAdapterRefreshing" not in expanded
        assert "gRcdMediaQuiescing[Target]" in expanded
    else:
        assert "gRcdAdapterRefreshing" in expanded
        assert "gRcdMediaUpdating[Target]" in expanded
        assert "gRcdMediaQuiescing" not in expanded
assert "gRcdAdapterRefreshing" not in bus
assert "#if 1 /* experimental DCB report */" not in bus
print("PASS platform-specific subchannel guards (preprocessor)")
