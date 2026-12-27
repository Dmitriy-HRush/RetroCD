"""Compile the real C89 REMOVE transaction and CLI helper with mocked APIs.
The PDR/IOS checks are structural, not an execution of Win98 or MASM code.
"""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
def run(code):
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "test.c"
        exe = Path(tmp) / "test"
        src.write_text(code)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c89",
                        "-pedantic-errors", "-Wall", "-Wextra", "-I", str(root),
                        str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

run(r'''
#include <assert.h>
#include <stdio.h>
#include "GENERAL/RCD_CONTROL_CODES.H"
typedef unsigned long ULONG;
typedef long LONG;
typedef LONG *PLONG;
typedef ULONG *PULONG;
typedef int NTSTATUS;
#define VOID void
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY (-1)
#define STATUS_DEVICE_NOT_READY (-2)
#define STATUS_NO_SUCH_DEVICE (-3)
#define STATUS_INVALID_PARAMETER (-4)
#define NT_SUCCESS(s) ((s)>=0)
#define RCD_DT_UNIT_COUNT 8
static struct { int Active, MediaPresent; ULONG DesiredLetter; } gRcdUnits[8];
static ULONG gRcdActiveUnitCount, gRcdRemoveToken, gRcdRemoveResult;
static ULONG gRcdRemoveUnitIndex, mailbox, starts, polls, saves, resets, unmounts;
static LONG gRcdPreventRemoval[8], gRcdMediaControlBusy, gRcdRemovePollBusy;
static int gRcdAdapterPresent=1, saveFail, unmountFail;
static ULONG actual[8];
static LONG InterlockedExchange(PLONG p, LONG x)
{ LONG old=*p; *p=x; return old; }
static ULONG RcdGetActualLetter(ULONG t) { return actual[t]; }
static void RcdAudioResetTarget(ULONG t) { assert(t!=0); ++resets; }
static NTSTATUS RcdSavePersistentConfig(void)
{ assert(gRcdMediaControlBusy && gRcdUnits[0].Active); ++saves; return saveFail?-1:0; }
static NTSTATUS RcdSubmitUnmountWork98(ULONG t)
{
    assert(t!=0 && gRcdMediaControlBusy);
    ++unmounts;
    if(unmountFail) return STATUS_DEVICE_BUSY;
    gRcdUnits[t].MediaPresent=0;
    return 0;
}
static ULONG callback(ULONG target, ULONG letter, ULONG start)
{
    assert(target!=0 && gRcdMediaControlBusy);
    if(start){ assert(letter==actual[target]); ++starts; }
    else ++polls;
    return mailbox;
}
static ULONG (*gRcdRemoveTarget)(ULONG,ULONG,ULONG)=callback;
#include "BUS98/REMOVE_TARGET.H"
static void activate(ULONG t, ULONG letter, int media)
{
    assert(!gRcdUnits[t].Active);
    ++gRcdActiveUnitCount;
    gRcdUnits[t].Active=1;
    gRcdUnits[t].MediaPresent=media;
    gRcdUnits[t].DesiredLetter=actual[t]=letter;
}
int main(void)
{
    ULONG token, result, old;
    activate(0,4,1); /* other virtual drive, e.g. copying */
    activate(1,5,0);
    mailbox=RCD_REMOVE_PENDING;
    assert(RcdStartRemove98(1,6,&token)==STATUS_NO_SUCH_DEVICE);
    assert(!starts && !gRcdMediaControlBusy);
    assert(RcdStartRemove98(1,5,&token)==0);
    old=token;
    assert(gRcdMediaControlBusy && gRcdUnits[1].Active && !unmounts);
    assert(RcdStartRemove98(1,5,&token)==STATUS_DEVICE_BUSY);
    assert(RcdPollRemove98(old,&result)==0 && result==RCD_REMOVE_PENDING);
    assert(!saves && !resets && gRcdActiveUnitCount==2);
    mailbox=RCD_REMOVE_QUERY_FAILED|3;
    RcdReapRemove98(); /* initiating client disappeared */
    assert(!gRcdMediaControlBusy && gRcdUnits[1].Active);
    assert(RcdPollRemove98(old,&result)==0 && result==mailbox);
    assert(!saves && !resets);
    mailbox=RCD_REMOVE_PENDING;
    assert(RcdStartRemove98(1,5,&token)==0 && token!=old);
    assert(RcdPollRemove98(old,&result)==STATUS_INVALID_PARAMETER);
    mailbox=RCD_REMOVE_DONE;
    assert(RcdPollRemove98(token,&result)==0 && result==RCD_REMOVE_DONE);
    assert(gRcdActiveUnitCount==1 && !gRcdUnits[1].Active &&
           gRcdUnits[0].MediaPresent && actual[0]==4);
    assert(!gRcdMediaControlBusy && resets==1 && saves==1 && !unmounts);
    RcdReapRemove98();
    assert(saves==1);
    activate(2,6,1);
    unmountFail=1;
    assert(RcdStartRemove98(2,6,&token)==STATUS_DEVICE_BUSY);
    assert(gRcdUnits[2].MediaPresent && !gRcdMediaControlBusy);
    unmountFail=0; mailbox=RCD_REMOVE_APPY_TIMEOUT;
    assert(RcdStartRemove98(2,6,&token)==0);
    assert(RcdPollRemove98(token,&result)==0 && result==mailbox);
    assert(gRcdUnits[2].Active && !gRcdUnits[2].MediaPresent && !gRcdMediaControlBusy);
    mailbox=RCD_REMOVE_PENDING; saveFail=1;
    assert(RcdStartRemove98(2,RCD_LETTER_AUTO,&token)==0);
    mailbox=RCD_REMOVE_DONE;
    RcdReapRemove98();
    assert(RcdPollRemove98(token,&result)==0 && result==RCD_REMOVE_PERSIST_FAILED);
    assert(!gRcdUnits[2].Active && gRcdUnits[0].Active && saves==2);
    activate(3,7,0); mailbox=RCD_REMOVE_PENDING;
    assert(RcdStartRemove98(3,7,&token)==0);
    mailbox=RCD_REMOVE_DESTROY_FAILED;
    RcdReapRemove98();
    assert(RcdPollRemove98(token,&result)==0 && result==mailbox);
    assert(gRcdUnits[3].Active && gRcdMediaControlBusy);
    assert(RcdStartRemove98(3,7,&token)==STATUS_DEVICE_BUSY);
    assert(saves==2 && gRcdUnits[0].MediaPresent);
    /* Model a fresh boot for immediate result and lost-callback cases. */
    gRcdMediaControlBusy=0; saveFail=0; mailbox=RCD_REMOVE_DONE;
    old=polls;
    assert(RcdStartRemove98(3,7,&token)==0);
    assert(polls==old && !gRcdUnits[3].Active && !gRcdMediaControlBusy);
    activate(4,8,0); mailbox=RCD_REMOVE_PENDING;
    assert(RcdStartRemove98(4,8,&token)==0);
    gRcdRemoveTarget=NULL;
    RcdReapRemove98();
    assert(RcdPollRemove98(token,&result)==0 && result==RCD_REMOVE_UNCONFIRMED);
    assert(gRcdMediaControlBusy && gRcdUnits[4].Active);
    assert(saves==3 && gRcdUnits[0].MediaPresent);
    puts("PASS driver transaction: pending, veto, retry, stale token, media, timeout, persistence, isolation, quarantine, immediate completion, callback loss");
    return 0;
}
''')

run(r'''
#include <stdio.h>
#include <assert.h>
#include <string.h>
#include "GENERAL/RCD_CONTROL_CODES.H"
typedef unsigned int DWORD;
typedef int BOOL;
typedef void *HANDLE;
typedef void *LPVOID;
typedef struct { DWORD dwOSVersionInfoSize,dwPlatformId,dwMajorVersion,dwMinorVersion; } OSVERSIONINFOA;
#define VER_PLATFORM_WIN32_WINDOWS 1
#define FALSE 0
#define TRUE 1
#define ERROR_INVALID_DATA 13
#define ERROR_GEN_FAILURE 31
#define ERROR_BUSY 170
#define ZeroMemory(p,n) memset(p,0,n)
static int win95, starts, polls, mode, lastError;
static DWORD tick;
static BOOL GetVersionExA(OSVERSIONINFOA *v)
{ v->dwPlatformId=1; v->dwMajorVersion=4; v->dwMinorVersion=win95?0:10; return 1; }
static void SetLastError(int e) { lastError=e; }
static DWORD GetTickCount(void) { return tick; }
static void Sleep(DWORD n) { tick+=n; }
static BOOL DeviceIoControl(HANDLE h,DWORD code,LPVOID in,DWORD n,
                            LPVOID out,DWORD size,DWORD *got,LPVOID ov)
{
    (void)h; (void)ov;
    if(code==IOCTL_RCD_DRIVE_REMOVE){
        ++starts; assert(n==2*sizeof(DWORD));
        if(win95){ assert(out==NULL && size==0); *got=0; return TRUE; }
        assert(size==sizeof(DWORD)); *(DWORD*)out=42; *got=size; return TRUE;
    }
    assert(code==IOCTL_RCD_REMOVE_POLL && *(DWORD*)in==42 && size==sizeof(DWORD));
    ++polls; *got=size;
    *(DWORD*)out=mode==1 ? RCD_REMOVE_QUERY_FAILED|3 :
                  mode==3 ? RCD_REMOVE_UNCONFIRMED :
                  mode==2 || polls==1 ? RCD_REMOVE_PENDING : RCD_REMOVE_DONE;
    return TRUE;
}
#include "CONTROL/WIN9X_REMOVE.H"
int main(void)
{
    DWORD req[2]={1,5};
    assert(RcdRemoveDrive9x(NULL,req,sizeof(req)) && starts==1 && polls==2);
    mode=1; polls=0;
    assert(!RcdRemoveDrive9x(NULL,req,sizeof(req)) && lastError==ERROR_BUSY && starts==2 && polls==1);
    mode=2; polls=0; tick=0xFFFFFF00UL;
    assert(!RcdRemoveDrive9x(NULL,req,sizeof(req)) && starts==3 && polls==100);
    mode=3; polls=0;
    assert(!RcdRemoveDrive9x(NULL,req,sizeof(req)) && lastError==ERROR_GEN_FAILURE && starts==4);
    win95=1; polls=0;
    assert(RcdRemoveDrive9x(NULL,req,sizeof(req)) && starts==5 && !polls);
    puts("PASS CLI: one START, bounded polling, veto, Win95 legacy request");
    return 0;
}
''')
pdr = (root / "PDR/RCDPRT.ASM").read_text()
appy = pdr.split("RCD_RemoveAppy PROC NEAR")[1].split("RCD_RemoveAppy ENDP")[0]
assert appy.index("CAAFL_TIMEOUT") < appy.index("ISP_QUERY_REMOVE_DCB")
assert appy.index("ISP_QUERY_REMOVE_DCB") < appy.index("RCD_RA_QueryFailed") < appy.index("ISP_DESTROY_DCB")
assert appy.count("call RCD_RemoveIdentity")==2
assert "rcd_config_candidate+ecx*4" in appy
assert appy.index("rcd_remove_blocked+ecx*4], 1") < appy.index("ISP_DESTROY_DCB")
assert "rcd_target_dcb+ecx*4" in appy and "rcd_remove_unconfig" in appy
assert "rcd_remove_peers+ecx*4" in appy
assert "RCD_CancelRemove" in pdr.split("BeginProc RCD_EXIT")[1].split("EndProc RCD_EXIT")[0]
for forbidden in ("RcdRefreshAdapter(", "IoInvalidateDeviceRelations(", "RcdWaitMediaDrain98("):
    assert forbidden not in (root / "BUS98/REMOVE_TARGET.H").read_text()
for f in ("RETROCD.C", "SETUP/INSTALL.C", "SETUP/UNINSTALL.C"):
    assert "RcdRemoveDrive9x(" in (root / f).read_text()
print("PASS PDR/IOS and call-site structural checks (not native assembly)")

config = pdr.split("RCD_CD:")[1].split("RCD_CD_Done:")[0]
# Configured physical DCB is retained before optional letter binding;
# REMOVE still uses full live IOS pointer/letter identity before destroy.
assert config.index("jnz RCD_CD_InsertFailed") < config.index("mov DWORD PTR [rcd_config_candidate+eax*4], esi") < config.index("call RCD_AssociateDesiredLetter")
remove_identity = pdr.split("RCD_RemoveIdentity PROC NEAR")[1].split("RCD_RemoveIdentity ENDP")[0]
assert "ISP_GET_DCB" in remove_identity and "cmp edx, esi" in remove_identity
assert "cmp edx, DWORD PTR [rcd_remove_letter]" in remove_identity
assert "RCD_DcbSnapshot" not in pdr and "rcd_dcb_report" not in pdr
assert "RcdPrintDcbReport" not in (root / "CONTROL/WIN9X_REMOVE.H").read_text()
