"""R06: compile actual C89 resource-control functions with minimal API stubs.
No DDK, kernel, real audio device or filesystem driver is exercised.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
bus95 = (root / "BUS95/RCDBUS.C").read_text()
bus98 = (root / "BUS98/RCDBUS.C").read_text()
nt = (root / "BUSNT/DRIVER/FILEWORK/RCDFILE.C").read_text()
cli = (root / "RETROCD.C").read_text()


def body(source, name):
    start = re.search(r"^static [^\n]*\n?(?:\s*)" + name +
                      r"\([^;]*?\)\s*\{", source, re.M).start()
    end = source.index("\n}", start) + 2
    return source[start:end]


def run(name, stubs, sources, tests, extra=()):
    with tempfile.TemporaryDirectory() as folder:
        c = Path(folder) / "test.c"
        exe = Path(folder) / "test"
        c.write_text("#include <assert.h>\n#include <string.h>\n" +
                     stubs + "\n" + "\n".join(sources) + "\n" + tests)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c89",
                        "-pedantic-errors", "-Wall", "-Wextra", "-I", str(root),
                        "-x", "c", str(c), *map(str, extra), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
        print("RESOURCE PASS", name, flush=True)


types = r"""
typedef int NTSTATUS;
typedef unsigned long ULONG;
typedef long LONG;
typedef LONG *PLONG;
typedef int BOOLEAN;
typedef int KIRQL;
#define VOID void
typedef void *PVOID;
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_INSUFFICIENT_RESOURCES (-1)
#define STATUS_DEVICE_BUSY (-2)
#define STATUS_INVALID_PARAMETER (-3)
#define NT_SUCCESS(s) ((s)>=0)
"""
run("Win95 startup: reentry, init/semaphore/thread failure, retry, reuse", types + r"""
static int gRcdAsyncLock, gRcdWorkQueue, gRcdWorkLock;
static ULONG gRcdVmmThreadHandle, gRcdVmmSemaphore;
static BOOLEAN gRcdWorkerStarting, gRcdWorkerStarted, gRcdWorkerStop;
static int locked, fail, starts, destroys, queues, warms, boosts, inside;
static NTSTATUS RcdStartWorker(void);
static void KeAcquireSpinLock(int *lock,KIRQL *irq)
{ assert(lock==&gRcdAsyncLock && !locked);locked=1;*irq=0; }
static void KeReleaseSpinLock(int *lock,KIRQL irq)
{ assert(lock==&gRcdAsyncLock && locked && irq==0);locked=0; }
static int RcdMdxInitInflate(void)
{ assert(!locked && gRcdWorkerStarting);++warms;return fail!=1; }
static void InitializeListHead(int *q)
{ assert(!locked && q==&gRcdWorkQueue);++queues; }
static ULONG RcdVmmCreateSemaphore(void)
{ assert(!locked);return fail==2?0:11; }
static void RcdVmmDestroySemaphore(ULONG h)
{ assert(h==11 && !locked);++destroys; }
static ULONG RcdVmmCreateThread(void *slot)
{
    assert(slot==&gRcdVmmThreadHandle && !locked);
    assert(!inside);inside=1;
    ++starts;
    /* Competing caller while initial resources exist but are unpublished. */
    assert(RcdStartWorker()==STATUS_DEVICE_BUSY);
    inside=0;
    return fail==3?0:22;
}
static void RcdVmmBoostThread(ULONG t)
{ assert(t==22 && !locked);++boosts; }
""", [body(bus95, "RcdStartWorker")], r"""
int main(void)
{
    for(fail=1;fail<=3;++fail){
        assert(RcdStartWorker()==STATUS_INSUFFICIENT_RESOURCES);
        assert(!locked && !gRcdWorkerStarting && !gRcdWorkerStarted);
        assert(!gRcdVmmSemaphore && !gRcdVmmThreadHandle);
    }
    assert(destroys==1 && starts==1 && boosts==0 && queues==2);
    fail=0;
    assert(RcdStartWorker()==0 && gRcdWorkerStarted);
    assert(starts==2 && boosts==1 && warms==4 && queues==3);
    assert(RcdStartWorker()==0 && starts==2 && warms==4);
    gRcdWorkerStop=1;
    assert(RcdStartWorker()==STATUS_DEVICE_BUSY);
    gRcdWorkerStarted=0;
    assert(RcdStartWorker()==0 && !gRcdWorkerStop && starts==3);
    return 0;
}
""")

run("Win98 mount transaction: busy admission, startup failure, fresh snapshot", types + r"""
#define RCD_DT_UNIT_COUNT 4
typedef struct { ULONG Target; } RCD_WORK_ITEM,*PRCD_WORK_ITEM;
static struct { ULONG MediaPresent; } gRcdUnits[4];
static LONG gRcdMediaControlBusy,gRcdPreventRemoval[4];
static int fail, startCalls, mountCalls, announced;
static NTSTATUS RcdMountTransaction98(PRCD_WORK_ITEM);
static LONG InterlockedExchange(PLONG p,LONG n)
{ LONG old=*p;*p=n;return old; }
static NTSTATUS RcdStartWorker(void)
{
    RCD_WORK_ITEM other;
    other.Target=3;
    assert(gRcdMediaControlBusy==1);
    ++startCalls;
    assert(RcdMountTransaction98(&other)==STATUS_DEVICE_BUSY);
    return fail==1?STATUS_INSUFFICIENT_RESOURCES:STATUS_SUCCESS;
}
static NTSTATUS RcdSubmitMountWork98(PRCD_WORK_ITEM item,ULONG present)
{
    assert(gRcdMediaControlBusy==1 && item->Target==1);
    assert(present==gRcdUnits[1].MediaPresent);
    ++mountCalls;
    return fail==2?STATUS_DEVICE_BUSY:STATUS_SUCCESS;
}
static void RcdAnnounceMountedMedia(ULONG target)
{ assert(gRcdMediaControlBusy==1 && target==1);++announced; }
""", [body(bus98, "RcdMountTransaction98")], r"""
int main(void)
{
    RCD_WORK_ITEM item;
    item.Target=4;
    assert(RcdMountTransaction98(&item)==STATUS_INVALID_PARAMETER);
    item.Target=1;gRcdMediaControlBusy=1;
    assert(RcdMountTransaction98(&item)==STATUS_DEVICE_BUSY && !startCalls);
    gRcdMediaControlBusy=0;gRcdPreventRemoval[1]=1;gRcdPreventRemoval[2]=1;
    fail=1;
    assert(RcdMountTransaction98(&item)==STATUS_INSUFFICIENT_RESOURCES);
    assert(!gRcdMediaControlBusy && !mountCalls && gRcdPreventRemoval[1]);
    fail=2;gRcdUnits[1].MediaPresent=1;
    assert(RcdMountTransaction98(&item)==STATUS_DEVICE_BUSY);
    assert(!gRcdMediaControlBusy && mountCalls==1 && !announced);
    fail=0;
    assert(RcdMountTransaction98(&item)==0 && !gRcdMediaControlBusy);
    assert(mountCalls==2 && announced==1 && !gRcdPreventRemoval[1]);
    assert(gRcdPreventRemoval[2]==1 && !gRcdUnits[2].MediaPresent);
    return 0;
}
""")

run("NT close bank: failures retained for retry, other bank/slot untouched",
    types + r"""
#define RCD_DISC_MAP_MAX_FILES 3
typedef ULONG HANDLE;
#undef NULL
#define NULL 0
typedef struct { HANDLE Images[2][3]; HANDLE SubFiles[2]; } RCD04_SLOT,*PRCD04_SLOT;
static HANDLE failure;
static int closes;
static NTSTATUS ZwClose(HANDLE h)
{ assert(h);++closes;return h==failure?STATUS_DEVICE_BUSY:0; }
""", [body(nt, "CloseBank")], r"""
int main(void)
{
    RCD04_SLOT slots[4];
    memset(slots,0,sizeof(slots));
    slots[1].Images[0][0]=10; slots[1].Images[0][1]=11;
    slots[1].SubFiles[0]=12; slots[1].Images[1][0]=20;
    slots[2].Images[0][0]=30;
    failure=11;
    assert(CloseBank(&slots[1],0)==STATUS_DEVICE_BUSY && closes==3);
    assert(!slots[1].Images[0][0] && slots[1].Images[0][1]==11);
    assert(!slots[1].SubFiles[0] && slots[1].Images[1][0]==20);
    assert(slots[2].Images[0][0]==30);
    failure=0;
    assert(CloseBank(&slots[1],0)==0 && closes==4);
    assert(CloseBank(&slots[1],0)==0 && closes==4);
    return 0;
}
""")

run("shared fixed inflater warmup and repeated exact decoding", r"""
#include "FORMATS/MDX/INFLATE.H"
""", [], r"""
int main(void)
{
    static const RCD_MDX_U8 fixedA[]={0x73,0x04,0x00};
    RCD_MDX_U8 out;
    unsigned i;
    assert(RcdMdxInitInflate());
    for(i=0;i<1000;++i){
        out=0;
        assert(RcdMdxInflateRaw(fixedA,sizeof(fixedA),&out,1) && out=='A');
    }
    assert(RcdMdxInitInflate());
    return 0;
}
""", (root/"FORMATS/MDX/INFLATE.C", root/"THIRD_PARTY/PUFF.C"))

run("shared MDX runtime: each of eight allocations can fail, independent ownership",
    r"""
#include <stdlib.h>
typedef void VOID;
#define NonPagedPool 0
#define RtlZeroMemory(p,n) memset(p,0,n)
#define RtlCopyMemory(d,s,n) memcpy(d,s,n)
#include "FORMATS/MDX/MULTITRACK_RUNTIME.H"
#include "FORMATS/MDX/INFLATE.H"
static unsigned attempts,failAt,live;
static void *ExAllocatePool(int type,size_t bytes)
{
    void *p;
    assert(type==NonPagedPool && bytes);
    if(++attempts==failAt)return NULL;
    p=malloc(bytes);assert(p);++live;return p;
}
static void ExFreePool(void *p)
{ assert(p && live);--live;free(p); }
static int readAt(void *ctx,RCD_MDX_U32 off,RCD_MDX_U8 *dst,RCD_MDX_U32 bytes)
{ (void)ctx;(void)off;(void)dst;(void)bytes;return 0; }
""", [body((root/"FORMATS/MDX/MULTITRACK_RUNTIME.C").read_text(),"RcdMultiFreeRuntime"),
       body((root/"FORMATS/MDX/MULTITRACK_RUNTIME.C").read_text(),"RcdMultiNewRuntime")], r"""
int main(void)
{
    union { RCD_MDX_MULTI_MOUNT p; RCD_MDX_U8 wire[sizeof(RCD_MDX_MULTI_MOUNT)+8]; } packet;
    RCD_MDX_MULTI_RUNTIME *a,*b;
    unsigned n,i;
    memset(&packet,0,sizeof(packet));
    n=RCD_MDX_MULTI_MOUNT_HEAD_BYTES+sizeof(RCD_MDX_MULTI_MOUNT_TRACK)+8;
    packet.p.Signature=RCD_MDX_MULTI_MOUNT_SIGNATURE;
    packet.p.Version=RCD_MDX_MULTI_MOUNT_ERRORS_VERSION;
    packet.p.TotalBytes=n;packet.p.ImageBytes=41000;packet.p.FooterOffset=40006;
    packet.p.LeadOutLba=20;packet.p.TrackCount=1;
    strcpy(packet.p.AnsiPath,"C:/TEST.MDX");packet.p.WidePath[0]='C';
    packet.p.Tracks[0].Number=1;packet.p.Tracks[0].SectorCount=20;
    packet.p.Tracks[0].BaseOffset=64;packet.p.Tracks[0].RawSectorBytes=2048;
    packet.p.Tracks[0].GroupSectors=8;packet.p.Tracks[0].GroupCount=3;
    packet.p.Tracks[0].TableOffset=40000;packet.p.Tracks[0].TableBytes=6;
    packet.wire[n-8]=1;packet.wire[n-4]=3;
    for(i=1;i<=8;++i){
        attempts=0;failAt=i;
        assert(!RcdMultiNewRuntime(&packet.p,n,readAt) && !live);
    }
    failAt=0;attempts=0;
    a=RcdMultiNewRuntime(&packet.p,n,readAt);
    assert(a && live==8 && attempts==8 && a->ErrorLbas[0]==3);
    b=RcdMultiNewRuntime(&packet.p,n,readAt);
    assert(b && live==16 && a->Cache!=b->Cache && a->Groups!=b->Groups);
    assert(a->Disc!=b->Disc && a->ErrorLbas!=b->ErrorLbas);
    RcdMultiFreeRuntime(a);
    assert(live==8 && b->ErrorLbas[0]==3 && b->Reader.Disc==b->Disc);
    RcdMultiFreeRuntime(b);assert(live==0);
    packet.p.Signature=0;
    assert(!RcdMultiNewRuntime(&packet.p,n,readAt) && !live);
    return 0;
}
""", tuple(root/path for path in ("FORMATS/MDX/IMAGE.C","FORMATS/MDX/MULTITRACK.C",
      "FORMATS/MDX/MULTITRACK_MOUNT.C","FORMATS/MDX/AUDIO_FRAMES.C",
      "FORMATS/MDX/INFLATE.C","THIRD_PARTY/PUFF.C")))

run("audio ownership closure and interrupted target report", r"""
typedef unsigned long DWORD;
typedef void *HANDLE;
#define ZeroMemory(p,n) memset(p,0,n)
#define RCD_AUDIO_BRIDGE_VERSION 4
#define IOCTL_RCD_AUDIO_REPORT 77
#define RCD_AUDIO_ST_IDLE 0
typedef struct { DWORD Version,Target,Sequence,AudioStatus,CurrentLba; } RCD_AUDIO_MESSAGE;
static HANDLE closed[2];
static int count,result;
static void CloseHandle(HANDLE h)
{ assert(h && count<2);closed[count++]=h; }
static int RcdAudioBridgeIoctl(HANDLE h,DWORD code,RCD_AUDIO_MESSAGE *m,int out)
{ assert(h && code==77 && !out && m->Version==4);return result; }
""", [body(cli,"RcdAudioReportPlayback"),body(cli,"RcdAudioReleaseOwner")], r"""
int main(void)
{
    int objects[2];
    RCD_AUDIO_MESSAGE msg;
    RcdAudioReleaseOwner(&objects[0],&objects[1]);
    assert(count==2 && closed[0]==&objects[0] && closed[1]==&objects[1]);
    count=0;
    RcdAudioReleaseOwner(&objects[0],NULL);
    assert(count==1 && closed[0]==&objects[0]);
    result=1;
    assert(RcdAudioReportPlayback(&objects[0],&msg,2,17,0,100,200,40));
    assert(msg.Target==2 && msg.Sequence==17 && !msg.AudioStatus && msg.CurrentLba==140);
    assert(RcdAudioReportPlayback(&objects[0],&msg,2,17,0,100,200,300));
    assert(msg.CurrentLba==200);
    result=0;
    assert(!RcdAudioReportPlayback(&objects[0],&msg,2,17,0,100,200,0));
    return 0;
}
""")

# Integration ordering (host mocks cannot execute actual IRP/IOS callbacks).
iso = body(bus95, "RcdMountUserFile")
assert iso.index("RcdCloseCueFiles95(unit)") < iso.index("RcdFreeDiscMap(Target)") < iso.index("unit->MediaPresent = 1")
dispatch = bus95[bus95.index("if (code == IOCTL_RCD_MOUNT_ISO)"):]
mounts = dispatch[:dispatch.index("if (code == IOCTL_RCD_GET_DISC_MAP)")]
assert "RcdFreeDiscMap(target)" not in mounts
for case in mounts.split("if (code == IOCTL_RCD_MOUNT_")[1:]:
    assert case.index("RcdBeginMediaUpdate(target)") < case.index("wasPresent = gRcdUnits[target].MediaPresent")
for source in (bus95,bus98):
    unload = body(source, "RcdUnload")
    assert unload.index("RcdStopWorker()") < unload.index("RcdFreeDiscMap(i)")
assert bus98.count("RcdStartWorker()")==1
assert bus98.count("RcdMountTransaction98(item)")==4
assert body(nt,"SlotStart").index("RcdMdxInitInflate()") < body(nt,"SlotStart").index("PsCreateSystemThread")
worker = body(cli,"RcdAudioWorker")
assert worker.count("RcdAudioReleaseOwner(")==4
assert cli.count("return RcdAudioWorker(h);")==2
assert "if (activeTarget!=target)" in worker
interrupt = worker[worker.index("if (activeTarget!=target)"):worker.index("activeTarget=target;")]
assert "RcdAudioReportPlayback(h,&rep,activeTarget,activeSeq," in interrupt
assert "RCD_AUDIO_ST_IDLE,activeStartLba,activeEndLba,curSectors" in interrupt
print("RESOURCE CHECK PASS (6 compiled groups; integration ordering assertions)")
