/* Host-only test of the actual shared MCI registry and ADD helpers.
 * Simulate the lazily created NT4 key and Win9x's existing behavior. */
#include <stdio.h>
#include <string.h>
#include <assert.h>

typedef unsigned int DWORD;
typedef long LONG;
typedef int HKEY;
typedef unsigned char BYTE,*LPBYTE;
#define HKEY_LOCAL_MACHINE 1
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_OPTION_NON_VOLATILE 0
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_SZ 1
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_MORE_DATA 234
#define DRIVE_CDROM 5
#define ZeroMemory(p,n) memset((p),0,(n))

#define TEST_MCI_KEY "System\\CurrentControlSet\\Control\\MediaResources\\mci\\cdaudio"
static DWORD cds,value,valueType,valueBytes;
static int keyPresent,valuePresent,createCalls,writeCalls,handles;
static LONG missingKeyError,queryError,setAccessError,createError,writeError,valueError;

static LONG RegOpenKeyExA(HKEY base,const char *path,DWORD reserved,DWORD access,HKEY *key)
{
    assert(base==HKEY_LOCAL_MACHINE && !strcmp(path,TEST_MCI_KEY) && !reserved);
    assert(access==KEY_QUERY_VALUE || access==KEY_SET_VALUE);
    if(access==KEY_QUERY_VALUE && queryError)return queryError;
    if(access==KEY_SET_VALUE && setAccessError)return setAccessError;
    if(!keyPresent)return missingKeyError;
    *key=2;++handles;return ERROR_SUCCESS;
}
static LONG RegCreateKeyExA(HKEY base,const char *path,DWORD reserved,void *cls,
    DWORD opt,DWORD access,void *security,HKEY *key,DWORD *disposition)
{
    assert(base==HKEY_LOCAL_MACHINE && !strcmp(path,TEST_MCI_KEY) && !reserved);
    assert(!cls && opt==REG_OPTION_NON_VOLATILE && access==KEY_SET_VALUE && !security);
    ++createCalls;
    if(createError)return createError;
    *disposition=keyPresent?2:1;
    keyPresent=1;*key=2;++handles;return ERROR_SUCCESS;
}
static LONG RegQueryValueExA(HKEY key,const char *name,void *reserved,DWORD *type,
    LPBYTE bytes,DWORD *size)
{
    assert(key==2 && handles>0 && !strcmp(name,"Default Drive") && !reserved);
    if(valueError)return valueError;
    if(!valuePresent)return ERROR_FILE_NOT_FOUND;
    if(*size<valueBytes){*size=valueBytes;return ERROR_MORE_DATA;}
    *type=valueType;*size=valueBytes;memcpy(bytes,&value,valueBytes);return ERROR_SUCCESS;
}
static LONG RegSetValueExA(HKEY key,const char *name,DWORD reserved,DWORD type,
    const BYTE *bytes,DWORD size)
{
    /* Any attempt to modify unit N, volume or another value fails this test. */
    assert(key==2 && handles>0 && !strcmp(name,"Default Drive") && !reserved);
    assert(size==4 && (type==REG_BINARY || type==REG_DWORD));
    ++writeCalls;
    if(writeError)return writeError;
    memcpy(&value,bytes,size);valuePresent=1;valueType=type;valueBytes=size;
    return ERROR_SUCCESS;
}
static LONG RegCloseKey(HKEY key)
{
    assert(key==2 && handles>0);--handles;return ERROR_SUCCESS;
}
static unsigned GetDriveTypeA(const char *root)
{
    assert(root[0]>='A' && root[0]<='Z' && root[1]==':' && root[2]=='\\' && !root[3]);
    return (cds&(1UL<<(root[0]-'A')))?DRIVE_CDROM:3;
}
#include "../../../AUDIO/CDDA_DEFAULT_DRIVE.H"

static void Reset(DWORD mask,int present,int saved,DWORD ordinal,DWORD type)
{
    assert(!handles);
    cds=mask;keyPresent=present;valuePresent=saved;value=ordinal;valueType=type;valueBytes=4;
    createCalls=writeCalls=0;missingKeyError=ERROR_FILE_NOT_FOUND;
    queryError=setAccessError=createError=writeError=valueError=0;
}
static void Check(DWORD ordinal,DWORD type,int creates,int writes)
{
    assert(keyPresent && valuePresent && value==ordinal && valueType==type && valueBytes==4);
    assert(createCalls==creates && writeCalls==writes && !handles);
}

int main(void)
{
    const DWORD d=1UL<<3,e=1UL<<4,f=1UL<<5,g=1UL<<6,x=1UL<<23;
    RCD_CDA_ADD_CONTEXT ctx;
    DWORD ordinal,type,letter;
    int stored;
    /* Missing parent: read is non-mutating; manual GUI selects F then X. */
    Reset(e|f|x,0,0,0,0);missingKeyError=ERROR_PATH_NOT_FOUND;
    assert(!RcdCdaReadDefault(&ordinal,&type,0,NULL));
    assert(RcdCdaReadDefault(&ordinal,&type,1,&stored) && ordinal==0 &&
           type==REG_BINARY && !stored && !createCalls && !writeCalls && !keyPresent);
    assert(RcdCdaSelectLetter(5,1));Check(1,REG_BINARY,1,1);
    assert(RcdCdaSelectLetter(23,1));Check(2,REG_BINARY,1,2);
    assert(RcdCdaSelectLetter(4,1));Check(0,REG_BINARY,1,3);
    assert(RcdCdaReadDefault(&ordinal,&type,0,&stored) && stored &&
           RcdCdaLetterForOrdinal(ordinal,&letter) && letter==4);
    /* First NT4 ADD: materialize explicit ordinal zero, not just infer it. */
    Reset(x,0,0,0,0);
    RcdCdaBeforeAddEx(&ctx,0,1);assert(!keyPresent && !createCalls && !writeCalls);
    cds|=e;RcdCdaAfterAdd(&ctx,4);Check(0,REG_BINARY,1,1);
    /* Earlier physical disk remains in the ordinal count. */
    Reset(d|x,0,0,0,0);
    RcdCdaBeforeAddEx(&ctx,0,1);cds|=e;RcdCdaAfterAdd(&ctx,4);Check(1,REG_BINARY,1,1);
    /* First ADD with existing key but missing value. */
    Reset(x,1,0,0,0);
    RcdCdaBeforeAddEx(&ctx,0,1);cds|=e;RcdCdaAfterAdd(&ctx,4);Check(0,REG_BINARY,0,1);
    /* Existing valid binary or DWORD format preserved. */
    Reset(e|x,1,1,0,REG_BINARY);
    assert(RcdCdaSelectLetter(23,1));Check(1,REG_BINARY,0,1);
    Reset(e|x,1,1,0,REG_DWORD);
    assert(RcdCdaSelectLetter(23,1));Check(1,REG_DWORD,0,1);
    /* Later ADD changes ordinal but preserves selected X, or retains E. */
    Reset(e|x,1,1,1,REG_BINARY);
    RcdCdaBeforeAddEx(&ctx,1,1);cds|=f;RcdCdaAfterAdd(&ctx,5);Check(2,REG_BINARY,0,1);
    assert(RcdCdaLetterForOrdinal(value,&letter) && letter==23);
    Reset(e|x,1,1,0,REG_BINARY);
    RcdCdaBeforeAddEx(&ctx,1,1);cds|=f;RcdCdaAfterAdd(&ctx,5);Check(0,REG_BINARY,0,0);
    /* External preference changes during ADD are honored. */
    Reset(e|g|x,1,1,2,REG_BINARY);
    RcdCdaBeforeAddEx(&ctx,1,1);cds|=f;value=0;
    RcdCdaAfterAdd(&ctx,5);Check(0,REG_BINARY,0,0);
    /* Win9x never invents a missing key, and keeps zero-index skip-write. */
    Reset(e|x,0,0,0,0);
    assert(!RcdCdaSelectLetter(4,0));RcdCdaBeforeAdd(&ctx,0);RcdCdaAfterAdd(&ctx,4);
    assert(!keyPresent && !createCalls && !writeCalls);
    Reset(e|x,1,0,0,0);
    RcdCdaBeforeAdd(&ctx,0);RcdCdaAfterAdd(&ctx,4);
    assert(!valuePresent && !createCalls && !writeCalls);
    assert(RcdCdaSelectLetter(23,0));Check(1,REG_BINARY,0,1);
    RcdCdaBeforeAdd(&ctx,1);cds|=f;RcdCdaAfterAdd(&ctx,5);Check(2,REG_BINARY,0,2);
    /* Wrong type or size must not be overwritten. */
    Reset(e|x,1,1,0,REG_SZ);assert(!RcdCdaSelectLetter(4,1));
    valueType=REG_BINARY;valueBytes=2;assert(!RcdCdaSelectLetter(4,1));
    valueBytes=8;assert(!RcdCdaSelectLetter(4,1));
    assert(!createCalls && !writeCalls && !handles);
    /* Invalid drive and read/write/create failures: no alternate key. */
    Reset(e|x,0,0,0,0);
    assert(!RcdCdaSelectLetter(3,1) && !RcdCdaSelectLetter(26,1));
    queryError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(4,1));
    assert(!createCalls && !writeCalls);queryError=0;
    createError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(4,1));
    assert(createCalls==1 && !writeCalls && !keyPresent && !handles);
    Reset(e|x,1,1,0,REG_BINARY);
    valueError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(23,1));valueError=0;
    setAccessError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(23,1));setAccessError=0;
    assert(!createCalls && !writeCalls);
    writeError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(23,1));Check(0,REG_BINARY,0,1);
    Reset(e|x,0,0,0,0);
    writeError=ERROR_ACCESS_DENIED;assert(!RcdCdaSelectLetter(4,1));
    assert(keyPresent && !valuePresent && createCalls==1 && writeCalls==1 && !handles);
    writeError=0;assert(RcdCdaSelectLetter(4,1));Check(0,REG_BINARY,1,2);
    puts("NT09 CD Audio default registry/ADD mock PASS");
    return 0;
}
