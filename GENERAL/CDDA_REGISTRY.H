/* Win9x and NT4 MCI store the default CD-ROM as a zero-based ordinal. */
#ifndef RCD_CDDA_REGISTRY_H
#define RCD_CDDA_REGISTRY_H

#define RCD_CDA_MCI_KEY \
    "System\\CurrentControlSet\\Control\\MediaResources\\mci\\cdaudio"
#define RCD_CDA_MCI_VALUE "Default Drive"

/* An installed MCI driver without a saved preference uses the first CD-ROM.
 * NT4 can lazily create the entire MCI key. Only its callers may treat a
 * missing key as an unset preference; read operations never create it.
 * stored distinguishes an explicit ordinal 0 from an inferred default. */
static int RcdCdaReadDefault(DWORD *ordinal, DWORD *valueType,
                             int allowCreate, int *stored)
{
    HKEY key;
    DWORD cb, type, value;
    LONG rc;
    if (!ordinal || !valueType) return 0;
    if (stored) *stored=0;
    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE, RCD_CDA_MCI_KEY, 0,
                     KEY_QUERY_VALUE, &key);
    if (rc!=ERROR_SUCCESS) {
        if (!allowCreate ||
            (rc!=ERROR_FILE_NOT_FOUND && rc!=ERROR_PATH_NOT_FOUND)) return 0;
        *ordinal=0;
        *valueType=REG_BINARY;
        return 1;
    }
    cb=sizeof(value);
    type=0;
    rc=RegQueryValueExA(key,RCD_CDA_MCI_VALUE,NULL,&type,
                        (LPBYTE)&value,&cb);
    RegCloseKey(key);
    if (rc==ERROR_FILE_NOT_FOUND) {
        *ordinal=0;
        *valueType=REG_BINARY;
        return 1;
    }
    if (rc!=ERROR_SUCCESS || cb!=sizeof(value) ||
        (type!=REG_BINARY && type!=REG_DWORD)) return 0;
    *ordinal=value;
    *valueType=type;
    if (stored) *stored=1;
    return 1;
}

static int RcdCdaWriteDefault(DWORD ordinal, DWORD type, int allowCreate)
{
    HKEY key;
    LONG rc;
    DWORD disposition;
    if (ordinal>=26 || (type!=REG_BINARY && type!=REG_DWORD)) return 0;
    rc=RegOpenKeyExA(HKEY_LOCAL_MACHINE,RCD_CDA_MCI_KEY,0,
                     KEY_SET_VALUE,&key);
    if (allowCreate &&
        (rc==ERROR_FILE_NOT_FOUND || rc==ERROR_PATH_NOT_FOUND)) {
        /* Confirmed by NT4 Multimedia/Regmon: the preference key is
         * created on first save. Do not initialize unit N or volume data. */
        rc=RegCreateKeyExA(HKEY_LOCAL_MACHINE,RCD_CDA_MCI_KEY,0,NULL,
                           REG_OPTION_NON_VOLATILE,KEY_SET_VALUE,NULL,&key,&disposition);
    }
    if (rc!=ERROR_SUCCESS) return 0;
    rc=RegSetValueExA(key,RCD_CDA_MCI_VALUE,0,type,
                      (const BYTE *)&ordinal,sizeof(ordinal));
    RegCloseKey(key);
    return rc==ERROR_SUCCESS;
}

/* The CD-ROM ordinal is not an ASCII letter or a Windows drive bitmask. */
static int RcdCdaOrdinalForLetter(DWORD letter, DWORD *ordinal)
{
    DWORD i, index;
    char root[4];
    if (!ordinal || letter>=26) return 0;
    root[1]=':'; root[2]='\\'; root[3]=0;
    index=0;
    for (i=0;i<26;i++) {
        root[0]=(char)('A'+i);
        if (GetDriveTypeA(root)!=DRIVE_CDROM) continue;
        if (i==letter) { *ordinal=index; return 1; }
        ++index;
    }
    return 0;
}

static int RcdCdaLetterForOrdinal(DWORD ordinal, DWORD *letter)
{
    DWORD i,index;
    char root[4];
    if (!letter || ordinal>=26) return 0;
    root[1]=':'; root[2]='\\'; root[3]=0;
    index=0;
    for (i=0;i<26;i++) {
        root[0]=(char)('A'+i);
        if (GetDriveTypeA(root)!=DRIVE_CDROM) continue;
        if (index==ordinal) { *letter=i; return 1; }
        ++index;
    }
    return 0;
}

/* GUI selects an actual CD-ROM letter using the same ordinal and type rules
 * as the CLI. A malformed existing preference is never overwritten. */
static int RcdCdaSelectLetter(DWORD letter, int allowCreate)
{
    DWORD ordinal, previous, type;
    return RcdCdaOrdinalForLetter(letter,&ordinal) &&
           RcdCdaReadDefault(&previous,&type,allowCreate,NULL) &&
           RcdCdaWriteDefault(ordinal,type,allowCreate);
}

#endif
