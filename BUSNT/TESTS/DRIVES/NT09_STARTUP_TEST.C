/* Host C89 test of shared tray preferences and explicit NT REMOVE. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef unsigned int DWORD;
typedef long LONG;
typedef int HKEY;
typedef unsigned char BYTE,*LPBYTE;
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_DATA 13
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_BINARY 3
#define HKEY_LOCAL_MACHINE 1
#include "../../../GENERAL/TRAY_REGISTRY.H"
static DWORD values[2],type=REG_BINARY;
static int exists,runExists,failWrite,runDeletes;
static LONG RegOpenKeyExA(HKEY base,const char *path,DWORD reserved,DWORD access,HKEY *key)
{
    (void)reserved;(void)access;assert(base==HKEY_LOCAL_MACHINE);
    if(!strcmp(path,RCD_TRAY_KEY))*key=2;
    else {assert(!strcmp(path,RCD_TRAY_RUN_KEY));*key=3;}
    return ERROR_SUCCESS;
}
static LONG RegQueryValueExA(HKEY key,const char *name,void *reserved,DWORD *outType,LPBYTE out,DWORD *size)
{
    (void)reserved;assert(key==2 && !strcmp(name,RCD_TRAY_PREFS));
    if(!exists)return ERROR_FILE_NOT_FOUND;
    assert(*size==8);*outType=type;memcpy(out,values,8);return ERROR_SUCCESS;
}
static LONG RegSetValueExA(HKEY key,const char *name,DWORD reserved,DWORD t,const BYTE *data,DWORD size)
{
    (void)reserved;assert(key==2 && !strcmp(name,RCD_TRAY_PREFS) && t==REG_BINARY && size==8);
    if(failWrite)return ERROR_ACCESS_DENIED;
    memcpy(values,data,size);exists=1;return ERROR_SUCCESS;
}
static LONG RegDeleteValueA(HKEY key,const char *name)
{
    assert(key==3 && !strcmp(name,RCD_TRAY_RUN_NAME));
    ++runDeletes;runExists=0;return ERROR_SUCCESS;
}
static LONG RegCloseKey(HKEY key){(void)key;return ERROR_SUCCESS;}
#include "../../../GENERAL/TRAY_STARTUP.H"
int main(void)
{
    STARTUP_DRIVES p;
    DWORD e=1UL<<4,f=1UL<<5,g=1UL<<6,h=1UL<<7,pending;
    assert(RcdTrayReadStartup(&p)==0 && !p.KeepMask && p.AudioLetter==RCD_STARTUP_NO_AUDIO);
    exists=1;runExists=1;values[0]=e|f|g|h;values[1]=6;
    assert(RcdTrayReadStartup(&p)==0 && p.KeepMask==(e|f|g|h) && p.AudioLetter==6);
    pending=p.KeepMask;
    assert(RcdTrayNextRestore(&pending,e|g|h)==4);
    assert(RcdTrayNextRestore(&pending,e|g|h)==6); /* F occupied: never adopt it */
    assert(RcdTrayNextRestore(&pending,e|g|h)==7);
    assert(RcdTrayNextRestore(&pending,e|g|h)==RCD_STARTUP_NO_AUDIO && !pending);
    failWrite=1;assert(RcdTrayForgetStartup(6)==ERROR_ACCESS_DENIED && values[0]==(e|f|g|h));
    failWrite=0;assert(RcdTrayForgetStartup(6)==0 && values[0]==(e|f|h) && values[1]==RCD_STARTUP_NO_AUDIO && runExists);
    assert(RcdTrayForgetStartup(5)==0 && RcdTrayForgetStartup(4)==0 && runExists);
    assert(RcdTrayForgetStartup(7)==0 && !values[0] && !runExists && runDeletes==1);
    assert(RcdTrayForgetStartup(7)==0 && runDeletes==1); /* repeated REMOVE */
    values[0]=0xffffffffUL;values[1]=31;
    assert(RcdTrayReadStartup(&p)==0 && p.KeepMask==RCD_STARTUP_LETTERS && p.AudioLetter==RCD_STARTUP_NO_AUDIO);
    type=4;assert(RcdTrayReadStartup(&p)==ERROR_INVALID_DATA && !p.KeepMask);
    puts("NT09 startup restore, collision, forget and malformed preferences PASS");
    return 0;
}
