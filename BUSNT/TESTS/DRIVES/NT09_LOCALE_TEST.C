/* Host-only test: production catalogs, command result mapper and setup texts. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int UINT,LANGID;
typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define LANG_RUSSIAN 0x19
#define LANG_POLISH 0x15
#define LANG_GERMAN 7
#define LANG_FRENCH 12
#define PRIMARYLANGID(x) ((x)&0x3ff)
static LANGID lang;
static UINT page;
static LANGID GetUserDefaultLangID(void){return lang;}
static UINT GetACP(void){return page;}
#include "../../../GUI/TRAY_LOCALE.H"
#include "../../../GUI/TRAY_COMMANDS.H"
#include "../../../GUI/COMMAND_RESULT.H"
#include "../../../SETUP/SETUP_DIALOG_TEXT.H"
static void CheckFormats(const char *a,const char *b)
{
    while ((a=strchr(a,'%'))!=NULL) {
        b=strchr(b,'%');assert(b && a[1]==b[1]);
        if(a[1]=='l') {assert(a[2]==b[2]);++a;++b;}
        a+=2;b+=2;
    }
    assert(!strchr(b,'%'));
}
int main(void)
{
    unsigned i,j,k,seen[RCD_MSG_COUNT];
    const char *setupEnglish[RCD_DLG_COUNT];
    lang=9;page=1252;
    for(j=0;j<RCD_DLG_COUNT;++j) {
        setupEnglish[j]=RcdSetupDialogText(j);assert(setupEnglish[j] && *setupEnglish[j]);
    }
    for(i=0;i<RCD_LOCALE_COUNT;++i) {
        lang=rcdLocales[i].Language;page=rcdLocales[i].CodePage;
        assert(SelectLocale(lang,page));
        memset(seen,0,sizeof(seen));
        for(j=0;j<rcdLocales[i].Count;++j) {
            k=rcdLocales[i].Text[j].Id;assert(k<RCD_MSG_COUNT && !seen[k]++);
        }
        for(j=0;j<RCD_MSG_COUNT;++j) {
            assert(seen[j] && rcdText[j] && *rcdText[j]);CheckFormats(rcdEnglish[j],rcdText[j]);
        }
        for(j=0;j<RCD_DLG_COUNT;++j) {
            const char *s=RcdSetupDialogText(j);
            assert(s && *s);CheckFormats(setupEnglish[j],s);
        }
        assert(strcmp(DLG_TEXT(STAGE_NT_REGISTER),setupEnglish[RCD_DLG_STAGE_NT_REGISTER]));
    }
    assert(!SelectLocale(LANG_RUSSIAN,1252) && !strcmp(TR(FAIL_BUSY),rcdEnglish[RCD_MSG_FAIL_BUSY]));
    assert(RcdGuiFailureText(IDM_REMOVE,"log\r\nRetroCD drive is busy; close all open files and retry.\r\n")==RCD_MSG_FAIL_BUSY);
    assert(RcdGuiFailureText(IDM_REMOVE,"remove RetroCD drive failed: error 170\r\n")==RCD_MSG_FAIL_BUSY);
    assert(RcdGuiFailureText(IDM_REMOVE,"remove RetroCD drive failed: error 1700\r\n")==RCD_MSG_FAIL_REMOVE);
    assert(RcdGuiFailureText(IDM_MOUNT,"Image file not found: D:\\test.iso")==RCD_MSG_FAIL_IMAGE_MISSING);
    assert(RcdGuiFailureText(IDM_MOUNT,"Invalid or unsupported ISO image")==RCD_MSG_FAIL_IMAGE_INVALID);
    assert(RcdGuiFailureText(IDM_REMOVE,"unknown diagnostic")==RCD_MSG_FAIL_REMOVE);
    assert(RcdGuiFailureText(IDM_RESTORE_DRIVE,"")==RCD_MSG_FAIL_ADD);
    assert(RcdGuiFailureText(IDM_MOUNT,"")==RCD_MSG_FAIL_MOUNT);
    assert(RcdGuiFailureText(IDM_UNMOUNT,"")==RCD_MSG_FAIL_UNMOUNT);
    assert(RcdGuiFailureText(IDM_AUTORUN,"")==RCD_MSG_FAIL_AUTORUN);
    assert(RcdGuiAutoRunText(0,"")==RCD_MSG_AUTORUN_RESTART);
    assert(RcdGuiAutoRunText(1,"AutoRun: policy saved; Explorer notified.")==RCD_MSG_AUTORUN_NOTIFY_OK);
    assert(RcdGuiAutoRunText(1,"AutoRun: policy saved; Explorer notification timed out or failed.")==RCD_MSG_AUTORUN_NOTIFY_FAILED);
    puts("NT09 GUI/SETUP LOCALE PASS");return 0;
}
