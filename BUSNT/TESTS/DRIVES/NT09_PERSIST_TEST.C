/* Exercise the production registry helper against a deterministic fake.
 * No Windows registry is accessed, even on NT4. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned char BYTE,*LPBYTE;
typedef int HKEY;
#define REG_SZ 1
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
static const char name[]="\\Device\\CdRom2";
static const char other[]="\\Device\\CdRom0";
static char saved[4],reserved[4];
static DWORD savedType,savedSize;
static int present,failSet,failFlush,failQuery,failDelete,mutateOnFlush,writes,deletes;
static int lstrcmpiA(const char *a,const char *b)
{
    while(*a && toupper((unsigned char)*a)==toupper((unsigned char)*b)){++a;++b;}
    return toupper((unsigned char)*a)-toupper((unsigned char)*b);
}
static LONG RegQueryValueExA(HKEY key,const char *n,DWORD *r,DWORD *type,LPBYTE data,DWORD *size)
{
    const char *src;DWORD count;
    (void)key;(void)r;
    if(failQuery)return ERROR_ACCESS_DENIED;
    if(!strcmp(n,name)){
        if(!present)return ERROR_FILE_NOT_FOUND;
        src=saved;count=savedSize;*type=savedType;
    }else if(!strcmp(n,other)){src=reserved;count=3;*type=REG_SZ;}
    else return ERROR_FILE_NOT_FOUND;
    if(*size<count){*size=count;return ERROR_MORE_DATA;}
    memcpy(data,src,count);*size=count;return ERROR_SUCCESS;
}
static LONG RegEnumValueA(HKEY key,DWORD index,char *n,DWORD *len,DWORD *r,DWORD *t,LPBYTE d,DWORD *size)
{
    const char *src;
    (void)key;(void)r;(void)t;(void)d;(void)size;
    if(index>1)return ERROR_NO_MORE_ITEMS;
    src=index?other:"Information";
    if(*len<=strlen(src))return ERROR_MORE_DATA;
    strcpy(n,src);*len=(DWORD)strlen(src);return ERROR_SUCCESS;
}
static LONG RegSetValueExA(HKEY key,const char *n,DWORD r,DWORD type,const BYTE *data,DWORD size)
{
    (void)key;(void)r;
    if(strcmp(n,name) || failSet)return ERROR_ACCESS_DENIED;
    ++writes;present=1;savedType=type;savedSize=size;memcpy(saved,data,size);
    return ERROR_SUCCESS;
}
static LONG RegDeleteValueA(HKEY key,const char *n)
{
    (void)key;
    if(strcmp(n,name) || failDelete)return ERROR_ACCESS_DENIED;
    ++deletes;present=0;return ERROR_SUCCESS;
}
static LONG RegFlushKey(HKEY key)
{
    (void)key;
    if(mutateOnFlush){strcpy(saved,"Z:");mutateOnFlush=0;}
    if(failFlush){--failFlush;return ERROR_ACCESS_DENIED;}
    return ERROR_SUCCESS;
}
#include "../../DRIVES/LETTER_PERSIST.H"
static unsigned checks;
#define CHECK(x) do{++checks;if(!(x)){printf("FAIL line %d\n",__LINE__);return 1;}}while(0)
static void Reset(void)
{
    present=1;savedType=REG_SZ;savedSize=3;strcpy(saved,"F:");strcpy(reserved,"X:");
    failSet=failFlush=failQuery=failDelete=mutateOnFlush=writes=deletes=0;
}
int main(void)
{
    RCD09_SAVED_LETTER old;
    Reset();
    CHECK(Rcd09ReadSaved(1,name,&old) && old.Present && !strcmp(old.Data,"F:"));
    CHECK(Rcd09CommitSaved(1,name,&old,"%:") && !strcmp(saved,"%:") && writes==1);
    CHECK(Rcd09ReadSaved(1,name,&old) && Rcd09CommitSaved(1,name,&old,"G:") && !strcmp(saved,"G:"));
    Reset();savedType=4;CHECK(!Rcd09ReadSaved(1,name,&old) && !writes);
    Reset();savedSize=2;CHECK(!Rcd09ReadSaved(1,name,&old));
    Reset();savedSize=4;CHECK(!Rcd09ReadSaved(1,name,&old));
    Reset();saved[2]='x';CHECK(!Rcd09ReadSaved(1,name,&old));
    Reset();saved[0]='?';CHECK(!Rcd09ReadSaved(1,name,&old));
    Reset();failQuery=1;CHECK(!Rcd09ReadSaved(1,name,&old));
    Reset();present=0;CHECK(Rcd09ReadSaved(1,name,&old) && !old.Present);
    CHECK(Rcd09CommitSaved(1,name,&old,"G:") && present && !strcmp(saved,"G:"));
    Reset();CHECK(Rcd09ReadSaved(1,name,&old));strcpy(saved,"E:");
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && !writes && !strcmp(saved,"E:"));
    Reset();CHECK(Rcd09ReadSaved(1,name,&old));CHECK(!Rcd09CommitSaved(1,name,&old,"X:") && !writes);
    Reset();CHECK(Rcd09ReadSaved(1,name,&old));failSet=1;
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && !writes && !strcmp(saved,"F:"));
    Reset();CHECK(Rcd09ReadSaved(1,name,&old));failFlush=1;
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && writes==2 && !strcmp(saved,"F:"));
    Reset();present=0;CHECK(Rcd09ReadSaved(1,name,&old));failFlush=1;
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && writes==1 && deletes==1 && !present);
    Reset();CHECK(Rcd09ReadSaved(1,name,&old));mutateOnFlush=1;
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && writes==1 && !strcmp(saved,"Z:"));
    Reset();present=0;CHECK(Rcd09ReadSaved(1,name,&old));failFlush=1;failDelete=1;
    CHECK(!Rcd09CommitSaved(1,name,&old,"%:") && present && !deletes);
    printf("NT09 PERSIST POLICY PASS (%u checks)\n",checks);return 0;
}
