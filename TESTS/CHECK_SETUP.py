"""R05: compile production setup helper bodies as C89 with host API stubs.
No Windows SDK, registry, devices, or system files are accessed.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
install = (root / "SETUP/INSTALL.C").read_text()
uninstall = (root / "SETUP/UNINSTALL.C").read_text()
nt = (root / "SETUP/NT_UNINSTALL.H").read_text()

def function(source, name):
    start = re.search(r"^static [^\n]*\b" + name + r"\(", source, re.M).start()
    end = source.index("\n}", start) + 2
    return source[start:end]

def run(name, stubs, sources, tests):
    with tempfile.TemporaryDirectory() as folder:
        c = Path(folder) / "test.c"
        exe = Path(folder) / "test"
        c.write_text("#include <assert.h>\n#include <stdio.h>\n#include <string.h>\n" +
                     stubs + "\n" + "\n".join(sources) + "\n" + tests)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c89", "-pedantic-errors",
                        "-Wall", "-Wextra", "-x", "c", str(c), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
        print("SETUP PASS", name, flush=True)

run("Win98 bootstrap: success, no bridge, no letter, wraparound", r"""
typedef unsigned int DWORD;
#define DRIVE_CDROM 5
#define GetTickCount() ticks
static DWORD ticks, elapsed, bridgeAt, letterAt;
static int RcdIsWorkingBridge98(void) { return elapsed >= bridgeAt; }
static DWORD GetLogicalDrives(void) { return elapsed >= letterAt ? 0x30U : 0x10U; }
static int GetDriveTypeA(const char *root) { return root[0]=='F' ? DRIVE_CDROM : 3; }
static void Sleep(DWORD n) { ticks += n; elapsed += n; }
""", [function(install, "RcdWaitInitialCdrom")], r"""
int main(void) {
    DWORD letter = 99;
    bridgeAt=250; letterAt=750;
    assert(RcdWaitInitialCdrom(0x10U,&letter)==1 && letter==5 && elapsed==750);
    ticks=0;elapsed=0;bridgeAt=200000;letter=99;
    assert(!RcdWaitInitialCdrom(0x10U,&letter) && letter==99 && elapsed==120000);
    ticks=0xffffff00U;elapsed=0;bridgeAt=0;letterAt=200000;
    assert(!RcdWaitInitialCdrom(0x10U,&letter) && elapsed==120000 && letter==99);
    return 0;
}
""")

run("preflight and full Win9x CHECK aggregation", r"""
#define HKEY_LOCAL_MACHINE 1
#define HKEY_CURRENT_USER 2
#define RCD_TRAY_RUN_KEY "Run"
#define RCD_TRAY_RUN_NAME "RetroCD tray"
#define RCD_CLASS_SYSTEM "System"
#define RCD_CLASS_SCSI "Scsi"
#define RCD_BUS_DESC "Bus"
#define RCD_PRT_DESC "Port"
static int calls, positive, failure;
static int next(void) { ++calls; return calls==positive ? 1 : (calls==failure ? -1 : 0); }
#define CheckRetroCDRootBindingRemains() next()
#define CheckRetroCDInstalledFileRemnants() next()
#define CheckRetroCDSettingsRemnants() next()
#define RcdCheckNamedValue(a,b,c) next()
#define RcdCheckOwnedKey(a,b) next()
#define CheckRetroCDPciIosRemnants() next()
#define CheckRetroCDScsiRemnants() next()
#define RcdCheckClassEntries(a,b,c,d) next()
#define RcdCheckOtherEnum() next()
#define RcdCheckCachedInfs() next()
#define RcdCheckLiveControl() next()
""", [function(uninstall,"RcdUninstallPresence")], r"""
int main(void) {
    int i;
    assert(!RcdUninstallPresence(1) && calls==15);
    for(i=1;i<=15;++i) {
        calls=0;positive=i;failure=0;
        assert(RcdUninstallPresence(1)==1 && calls==15);
        calls=0;positive=0;failure=i;
        assert(RcdUninstallPresence(1)==-1 && calls==15);
    }
    calls=0;positive=2;failure=1;
    assert(RcdUninstallPresence(0)==1 && calls==2);
    calls=0;
    assert(RcdUninstallPresence(1)==1 && calls==15);
    return 0;
}
""")

run("local INF ownership and PNF order", r"""
#define MAX_PATH 260
static int infState, pnfState, owner, deletes, failDelete;
static int JoinPath(char *out, unsigned n, const char *dir, const char *name) {
    if(strlen(dir)+strlen(name)+1>n) return 0;
    strcpy(out,dir);strcat(out,name);return 1;
}
static int RcdSetupFileState(const char *path) { return strstr(path,".inf") ? infState : pnfState; }
static int RcdCacheIsOwnDriverInf(const char *path,int pdr) { (void)path;(void)pdr;return owner; }
#define RcdUninstallDetail puts_unused
static void puts_unused(const char *fmt,const char *path) { (void)fmt;(void)path; }
static int DeleteRetroCDFile(const char *path) {
    assert(strstr(path,deletes==0?".pnf":".inf")!=0);
    ++deletes;return !failDelete;
}
""", [function(uninstall,"RcdLocalInfPair")], r"""
int main(void) {
    assert(!RcdLocalInfPair("C:\\WIN",0,0));
    infState=pnfState=1;
    assert(!RcdLocalInfPair("C:\\WIN",1,1) && deletes==0);
    owner=1;
    assert(RcdLocalInfPair("C:\\WIN",0,0)==1 && deletes==0);
    failDelete=1;
    assert(RcdLocalInfPair("C:\\WIN",0,1)==-1 && deletes==1);
    failDelete=deletes=0;
    assert(!RcdLocalInfPair("C:\\WIN",0,1) && deletes==2);
    deletes=0;infState=0;
    assert(RcdLocalInfPair("C:\\WIN",0,1)==-1 && deletes==0);
    infState=1;owner=-1;
    assert(RcdLocalInfPair("C:\\WIN",0,1)==-1 && deletes==0);
    return 0;
}
""")

run("NT file scheduling: absent, directory, access denied, retry", r"""
typedef unsigned long DWORD;
typedef int (*RCD_NT_MOVE_FILE)(const char *,const char *,DWORD);
#define FILE_ATTRIBUTE_DIRECTORY 16
#define ERROR_DIRECTORY 267
#define MOVEFILE_DELAY_UNTIL_REBOOT 4
static DWORD attr, error;
static int calls, moveOk;
static DWORD GetFileAttributesA(const char *p) { (void)p;return attr; }
static DWORD GetLastError(void) { return error; }
static int RcdNtSetupMissing(DWORD e) { return e==2 || e==3; }
static int move(const char *p,const char *to,DWORD f) {
    (void)p; assert(!to && f==4); ++calls;return moveOk;
}
""", [function(nt,"RcdNtScheduleFile")], r"""
int main(void) {
    attr=0xffffffffUL;error=2;
    assert(RcdNtScheduleFile(move,"file") && !calls);
    error=5;assert(!RcdNtScheduleFile(move,"file") && !calls);
    attr=16;assert(!RcdNtScheduleFile(move,"file") && !calls);
    attr=0;assert(!RcdNtScheduleFile(move,"file") && calls==1);
    moveOk=1;assert(RcdNtScheduleFile(move,"file") && calls==2);
    return 0;
}
""")

run("NT startup remnants, owned policy, and access errors", r"""
typedef unsigned long DWORD;
#define HKEY_LOCAL_MACHINE 1
#define HKEY_CURRENT_USER 2
#define RCD_TRAY_RUN_KEY "Run"
#define RCD_TRAY_RUN_NAME "RetroCD tray"
#define RCD_TRAY_GUI_RUN_NAME "RetroCDGui"
#define RCD_TRAY_KEY "Tray"
#define RCD_TRAY_PREFS "StartupDrives"
#define RCD_AR_OWNER_KEY "AutoRun"
#define RCD_AR_OWNER_VAL "OwnedBits"
static int calls, positive, failure, policyError;
static DWORD bits;
static int RcdCheckNamedValue(int root,const char *path,const char *name) {
    (void)root;(void)path;(void)name;
    ++calls; return calls==positive ? 1 : (calls==failure ? -1 : 0);
}
static int RcdArReadValue(const char *key,const char *value,DWORD *owned,void *unused) {
    (void)key;(void)value;(void)unused; *owned=bits;return !policyError;
}
#define RcdUninstallDetail puts
""", [function(nt,"RcdNtStartupPresence")], r"""
int main(void) {
    int i;
    assert(!RcdNtStartupPresence() && calls==4);
    for(i=1;i<=4;++i) {
        positive=i;calls=0;
        assert(RcdNtStartupPresence()==1 && calls==4);
        positive=0;failure=i;calls=0;
        assert(RcdNtStartupPresence()==-1 && calls==4);
        failure=0;
    }
    calls=0;bits=16;
    assert(RcdNtStartupPresence()==1);
    policyError=1;assert(RcdNtStartupPresence()==-1);
    return 0;
}
""")

run("source package preflight: empty, absent, directory, nonempty", r"""
typedef unsigned long DWORD;
typedef int HANDLE;
#define INVALID_HANDLE_VALUE (-1)
#define FILE_ATTRIBUTE_DIRECTORY 16
typedef struct { DWORD dwFileAttributes,nFileSizeHigh,nFileSizeLow; } WIN32_FIND_DATAA;
static WIN32_FIND_DATAA input;
static int exists, closes;
static HANDLE FindFirstFileA(const char *p, WIN32_FIND_DATAA *out) {
    (void)p;*out=input;return exists ? 1 : INVALID_HANDLE_VALUE;
}
static void FindClose(HANDLE h) { assert(h==1);++closes; }
""", [function(install,"RcdSetupRequiredFile")], r"""
int main(void) {
    assert(!RcdSetupRequiredFile("file") && !closes);
    exists=1;assert(!RcdSetupRequiredFile("file") && closes==1);
    input.nFileSizeLow=1;input.dwFileAttributes=16;
    assert(!RcdSetupRequiredFile("file") && closes==2);
    input.dwFileAttributes=0;assert(RcdSetupRequiredFile("file") && closes==3);
    return 0;
}
""")

run("fresh copy: destination collision and failed copy cleanup", r"""
typedef unsigned long DWORD;
#define MAX_PATH 260
#define ERROR_FILENAME_EXCED_RANGE 206
#define ERROR_INVALID_NAME 123
#define ERROR_SUCCESS 0
#define FILE_ATTRIBUTE_NORMAL 128
#define FALSE 0
static int copyOk, attrOk, moveOk, tempOk, deletes, moves;
static DWORD error;
static unsigned GetTempFileNameA(const char *dir,const char *prefix,unsigned u,char *out) {
    (void)prefix;(void)u;
    assert(strcmp(dir,"C:\\WIN")==0);
    if(!tempOk) return 0;
    strcpy(out,"C:\\WIN\\RCD.tmp");return 1;
}
static int CopyFileA(const char *src,const char *dst,int fail) {
    assert(!fail && strcmp(src,"source")==0 && strstr(dst,".tmp"));
    if(!copyOk) error=29;
    return copyOk;
}
static int SetFileAttributesA(const char *path,unsigned a) {
    assert(strstr(path,".tmp") && a==128);
    if(!attrOk) error=5;
    return attrOk;
}
static int MoveFileA(const char *src,const char *dst) {
    assert(strstr(src,".tmp") && strcmp(dst,"C:\\WIN\\target.sys")==0);
    ++moves;if(!moveOk) error=183;return moveOk;
}
static int DeleteFileA(const char *path) { assert(strstr(path,".tmp"));++deletes;return 1; }
static DWORD GetLastError(void) { return error; }
""", [function(install,"RcdSetupCopyFreshFile")], r"""
int main(void) {
    const char *dst="C:\\WIN\\target.sys";
    error=5;assert(RcdSetupCopyFreshFile("source",dst)==5 && !deletes);
    tempOk=1;assert(RcdSetupCopyFreshFile("source",dst)==29 && deletes==1 && !moves);
    copyOk=1;assert(RcdSetupCopyFreshFile("source",dst)==5 && deletes==2 && !moves);
    attrOk=1;assert(RcdSetupCopyFreshFile("source",dst)==183 && deletes==3 && moves==1);
    moveOk=1;assert(!RcdSetupCopyFreshFile("source",dst) && deletes==3 && moves==2);
    return 0;
}
""")

# Structural invariants across the full integration (not simulated OS tests).
main = install[install.index("int main(void)"):]
assert main.index("RcdSetupRequiredFile(srcBus)") < main.index("Rcd95PurgeOfflineIosEnum")
assert main.index("RcdCheckOwnDriverInfDestination(dstPdrInf") < main.index("RcdCopyFreshDriverFile(srcBus")
assert main.index("if (!RcdWaitInitialCdrom(") < main.index("if (!RcdRemoveInitialDrive())")
main = uninstall[uninstall.index("int main(int argc"):]
assert "RcdUninstallPresence(1)" in main and "RcdUninstallPresence(0)" in main
remove = function(nt, "RcdNtRemoveDrivers")
assert remove.index("services[i] = open") < remove.index("change(services[i]") < remove.index("RcdNtScheduleFile(move")
assert 'RCD_NT_BOOT_SERVICE, RCD_NT_CTL_SERVICE, RCD_NT_BUS_SERVICE' in remove
assert "removed = presence ? RcdNtRemoveDrivers(paths) : 1;" in nt
schedule = function(uninstall,"ScheduleDeleteWinInit")
assert "got != oldSize" in schedule and "!SetEndOfFile(hFile)" in schedule
print("SETUP CHECK PASS (7 compiled groups; integration ordering assertions)")
