#ifndef RCD_TRAY_STARTUP_H
#define RCD_TRAY_STARTUP_H
#include "TRAY_REGISTRY.H"

/* Same eight-byte registry format as the existing Win9x tray. */
typedef struct {
    DWORD KeepMask;
    DWORD AudioLetter;
} STARTUP_DRIVES;

#define RCD_STARTUP_LETTERS 0x03FFFFF0UL
#define RCD_STARTUP_NO_AUDIO 0xFFFFFFFFUL

/* Shared by the GUI and the NT CLI's explicit REMOVE path. */
static LONG RcdTrayReadStartup(STARTUP_DRIVES *prefs)
{
    HKEY key;
    LONG rc;
    DWORD type,size=sizeof(*prefs);
    prefs->KeepMask=0;prefs->AudioLetter=RCD_STARTUP_NO_AUDIO;
    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_TRAY_KEY,0,KEY_QUERY_VALUE,&key);
    if(rc==ERROR_FILE_NOT_FOUND || rc==ERROR_PATH_NOT_FOUND)return ERROR_SUCCESS;
    if(rc!=ERROR_SUCCESS)return rc;
    rc=RegQueryValueExA(key,RCD_TRAY_PREFS,NULL,&type,(LPBYTE)prefs,&size);
    RegCloseKey(key);
    if(rc==ERROR_SUCCESS && type==REG_BINARY && size==sizeof(*prefs)){
        prefs->KeepMask&=RCD_STARTUP_LETTERS;
        if(prefs->AudioLetter>=26 || !(prefs->KeepMask&(1UL<<prefs->AudioLetter)))
            prefs->AudioLetter=RCD_STARTUP_NO_AUDIO;
        return ERROR_SUCCESS;
    }
    prefs->KeepMask=0;prefs->AudioLetter=RCD_STARTUP_NO_AUDIO;
    return rc==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:
           rc==ERROR_SUCCESS?ERROR_INVALID_DATA:rc;
}

#ifndef RCD_TRAY_STARTUP_CLI
/* Return only pending free letters. Consume each attempted letter once
 * and let the existing ADD path revalidate the live pool and capacity. */
static DWORD RcdTrayNextRestore(DWORD *pending,DWORD freeMask)
{
    DWORD letter;
    *pending&=RCD_STARTUP_LETTERS;
    for(letter=4;letter<26;++letter){
        if(!(*pending&(1UL<<letter)))continue;
        *pending&=~(1UL<<letter);
        if(freeMask&(1UL<<letter))return letter;
    }
    return RCD_STARTUP_NO_AUDIO;
}
#endif

/* Explicit NT REMOVE via CLI or tray forgets the saved letter. Never
 * called by boot reset, UNMOUNT, or the ADD rollback. */
static LONG RcdTrayForgetStartup(DWORD letter)
{
    STARTUP_DRIVES prefs;
    HKEY key;
    LONG rc;
    if(letter>=26)return ERROR_INVALID_DATA;
    rc=RcdTrayReadStartup(&prefs);
    if(rc!=ERROR_SUCCESS || !(prefs.KeepMask&(1UL<<letter)))return rc;
    prefs.KeepMask&=~(1UL<<letter);
    if(prefs.AudioLetter==letter)prefs.AudioLetter=RCD_STARTUP_NO_AUDIO;
    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_TRAY_KEY,0,KEY_SET_VALUE,&key);
    if(rc!=ERROR_SUCCESS)return rc;
    rc=RegSetValueExA(key,RCD_TRAY_PREFS,0,REG_BINARY,(const BYTE*)&prefs,sizeof(prefs));
    RegCloseKey(key);
    if(rc!=ERROR_SUCCESS || prefs.KeepMask)return rc;
    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_TRAY_RUN_KEY,0,KEY_SET_VALUE,&key);
    if(rc==ERROR_FILE_NOT_FOUND || rc==ERROR_PATH_NOT_FOUND)return ERROR_SUCCESS;
    if(rc!=ERROR_SUCCESS)return rc;
    rc=RegDeleteValueA(key,RCD_TRAY_RUN_NAME);RegCloseKey(key);
    return rc==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:rc;
}

#ifdef RCD_TRAY_STARTUP_CLI
/* Mirror the GUI's Audio CD preference save: preserve the keep mask and
 * remember the selected drive only when that drive is restored at startup.
 * This CLI-only helper intentionally does not create startup settings. */
static LONG RcdTraySaveStartupAudioLetter(DWORD letter)
{
    STARTUP_DRIVES prefs;
    HKEY key;
    LONG rc;
    DWORD type,size;

    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_TRAY_KEY,0,
                     KEY_QUERY_VALUE|KEY_SET_VALUE,&key);
    if(rc==ERROR_FILE_NOT_FOUND || rc==ERROR_PATH_NOT_FOUND)
        return ERROR_SUCCESS;
    if(rc!=ERROR_SUCCESS)return rc;

    type=0;size=sizeof(prefs);
    rc=RegQueryValueExA(key,RCD_TRAY_PREFS,NULL,&type,(LPBYTE)&prefs,&size);
    if(rc==ERROR_FILE_NOT_FOUND) {
        RegCloseKey(key);
        return ERROR_SUCCESS;
    }
    if(rc!=ERROR_SUCCESS || type!=REG_BINARY || size!=sizeof(prefs)) {
        RegCloseKey(key);
        return rc==ERROR_SUCCESS ? ERROR_INVALID_DATA : rc;
    }

    prefs.KeepMask&=RCD_STARTUP_LETTERS;
    if(!prefs.KeepMask) {
        RegCloseKey(key);
        return ERROR_SUCCESS;
    }
    prefs.AudioLetter=(letter<26 && (prefs.KeepMask&(1UL<<letter))) ?
                      letter : RCD_STARTUP_NO_AUDIO;
    rc=RegSetValueExA(key,RCD_TRAY_PREFS,0,REG_BINARY,
                      (const BYTE *)&prefs,sizeof(prefs));
    RegCloseKey(key);
    return rc;
}
#endif

#endif
