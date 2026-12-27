/* Host C89 test of the actual tray command builder and CLI prefix parser. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../GENERAL/GUI_COMMAND_LINE.H"

typedef int BOOL,HANDLE;
typedef struct { unsigned long cb,dwFlags; HANDLE hStdInput,hStdOutput,hStdError; } STARTUPINFOA;
typedef struct { HANDLE hProcess,hThread; } PROCESS_INFORMATION;
#define STARTF_USESTDHANDLES 0x100
#define DETACHED_PROCESS 8
#define ClearMemory(p,n) memset(p,0,n)
static int expectedNt,launchOK;
static BOOL CreateProcessA(const char *exe,char *line,void *pa,void *ta,
                           BOOL inherit,unsigned long flags,void *env,const char *folder,
                           STARTUPINFOA *si,PROCESS_INFORMATION *pi)
{
    assert(exe && line && folder && !pa && !ta && !env);
    assert(inherit==!expectedNt && flags==DETACHED_PROCESS && si->cb==sizeof(*si));
    if(expectedNt)assert(!si->dwFlags && !si->hStdInput && !si->hStdOutput && !si->hStdError);
    else assert(si->dwFlags==STARTF_USESTDHANDLES && si->hStdInput==42 &&
                si->hStdOutput==42 && si->hStdError==42);
    if(launchOK){pi->hProcess=10;pi->hThread=11;}
    return launchOK;
}
#include "../../../GUI/CLI_PROCESS.H"

int main(void)
{
    char line[1024],tiny[8];
    const char *exe="C:\\Program Files\\RetroCD\\RetroCD.exe";
    const char *log="C:\\Temp Dir\\RCD123.tmp";
    const char *image="D:\\CD Images\\test disc.iso";
    const char *parsed;
    char *args[7];
    int n;
    PROCESS_INFORMATION pi;
    assert(RcdGuiBuildCommand(line,sizeof(line),exe,log,"REMOVE",4,0));
    assert(!strcmp(line,"\"C:\\Program Files\\RetroCD\\RetroCD.exe\" --nt-gui-log \"C:\\Temp Dir\\RCD123.tmp\" REMOVE E:"));
    assert(RcdGuiBuildCommand(line,sizeof(line),exe,0,"REMOVE",4,0));
    assert(!strcmp(line,"\"C:\\Program Files\\RetroCD\\RetroCD.exe\" REMOVE E:"));
    assert(RcdGuiBuildCommand(line,sizeof(line),exe,log,"MOUNT",6,image));
    assert(strstr(line," MOUNT G: \"D:\\CD Images\\test disc.iso\""));
    assert(RcdGuiBuildCommand(line,sizeof(line),exe,log,"AUTORUN OFF",5,0));
    assert(strstr(line," AUTORUN OFF F:"));
    assert(RcdGuiBuildCommand(line,sizeof(line),exe,log,"-h",0xffffffffUL,0));
    assert(!strcmp(line+strlen(line)-3," -h"));
    assert(!RcdGuiBuildCommand(tiny,sizeof(tiny),exe,log,"REMOVE",4,0));
    args[0]=(char*)exe;args[1]=RCD_GUI_LOG_SWITCH;args[2]=(char*)log;
    args[3]="MOUNT";args[4]="G:";args[5]=(char*)image;args[6]=0;n=6;
    assert(RcdGuiStripLog(&n,args,&parsed)==1 && n==4 && parsed==log);
    assert(args[0]==exe && !strcmp(args[1],"MOUNT") &&
           !strcmp(args[2],"G:") && args[3]==image && !args[4]);
    assert(RcdGuiStripLog(&n,args,&parsed)==0 && n==4 && !parsed);
    args[1]=RCD_GUI_LOG_SWITCH;args[2]=(char*)log;args[3]=0;n=3;
    assert(RcdGuiStripLog(&n,args,&parsed)==-1 && n==3);
    args[2]="";args[3]="REMOVE";args[4]=0;n=4;
    assert(RcdGuiStripLog(&n,args,&parsed)==-1);
    args[2]=(char*)log;args[3]="-h";
    assert(RcdGuiStripLog(&n,args,&parsed)==1 && n==2 &&
           !strcmp(args[1],"-h") && !args[2]);
    expectedNt=1;launchOK=1;
    assert(RcdGuiCreateCli(1,exe,line,"C:\\",42,&pi) && pi.hProcess==10);
    launchOK=0;assert(!RcdGuiCreateCli(1,exe,line,"C:\\",42,&pi));
    expectedNt=0;launchOK=1;
    assert(RcdGuiCreateCli(0,exe,line,"C:\\",42,&pi));
    puts("NT09 GUI COMMAND PASS");
    return 0;
}
