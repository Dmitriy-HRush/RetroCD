/* Host-only C89 regression of the real NT09 multi-session test.
 * Model NT4 refusing a new RW open after mounting, and verify that
 * the two originally empty handles are retained across every stage. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stddef.h>

typedef unsigned char UCHAR,*PUCHAR,*LPBYTE;
typedef unsigned short USHORT;
typedef unsigned int ULONG,DWORD;
typedef int LONG,BOOL,HANDLE,HKEY;
typedef void VOID;
#define INVALID_HANDLE_VALUE (-1)
#define GENERIC_READ 0x80000000U
#define GENERIC_WRITE 0x40000000U
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_SUCCESS 0
#define REG_SZ 1
#define KEY_QUERY_VALUE 1
#define HKEY_LOCAL_MACHINE 1
#define FILE_DEVICE_CONTROLLER 4
#define METHOD_BUFFERED 0
#define FILE_ANY_ACCESS 0
#define FILE_READ_ACCESS 1
#define FILE_WRITE_ACCESS 2
#define DRIVE_CDROM 5
#define FILE_BEGIN 0
#define FALSE 0
#define CTL_CODE(t,f,m,a) (((t)<<16)|((a)<<14)|((f)<<2)|(m))

static unsigned int mask,step,opens,closes,reads,sourceOpens,sourceCloses,offset[2],badRead,abortInput,denied,baseTarget;
static unsigned int sectors[2]={40,48};
static int held[2];
static DWORD GetVersion(void){return 4;}
static DWORD GetLastError(void){return ERROR_ACCESS_DENIED;}
static int _stricmp(const char *a,const char *b){return strcmp(a,b);}
static int lstrcmpiA(const char *a,const char *b){return strcmp(a,b);}
static DWORD GetDriveTypeA(const char *a){(void)a;return DRIVE_CDROM;}
static LONG RegOpenKeyExA(HKEY k,const char *p,DWORD a,DWORD b,HKEY *out)
{ (void)k;(void)p;(void)a;(void)b;*out=1;return 0; }
static LONG RegQueryValueExA(HKEY k,const char *p,void *a,DWORD *t,LPBYTE b,DWORD *n)
{ (void)k;(void)p;(void)a;*t=REG_SZ;memcpy(b,"RcdNt",6);*n=6;return 0; }
static LONG RegCloseKey(HKEY k){(void)k;return 0;}
static HANDLE CreateFileA(const char *p,DWORD a,DWORD b,void *c,DWORD d,DWORD e,void *f)
{
    int i;
    (void)b;(void)c;(void)d;(void)e;(void)f;
    if(!strcmp(p,"\\\\.\\E:") || !strcmp(p,"\\\\.\\G:")){
        i=p[4]=='E'?0:1;
        if((mask&(1U<<i)) && (a&GENERIC_WRITE)){++denied;return INVALID_HANDLE_VALUE;}
        assert(!held[i]);held[i]=1;++opens;return i+1;
    }
    assert(a==GENERIC_READ);
    assert(!strcmp(p,"one.iso") || !strcmp(p,"two.iso"));
    ++sourceOpens;return !strcmp(p,"one.iso")?3:4;
}
static BOOL CloseHandle(HANDLE h)
{
    if(h<=2){assert(h>=1 && held[h-1]);held[h-1]=0;++closes;}
    else {assert(h<=4);++sourceCloses;}
    return 1;
}
static DWORD GetFileSize(HANDLE h,DWORD *high){*high=0;return sectors[h-3]*2048;}
static DWORD SetFilePointer(HANDLE h,DWORD off,void *high,DWORD whence)
{ (void)high;(void)whence;offset[h-3]=off;return off; }
static void Fill(UCHAR *dst,unsigned int t,unsigned int lba,unsigned int bytes)
{ unsigned int i;for(i=0;i<bytes;++i)dst[i]=(UCHAR)(t*73+lba*3+i); }
static BOOL ReadFile(HANDLE h,void *dst,DWORD size,DWORD *got,void *o)
{ (void)o;Fill((UCHAR*)dst,h-3,offset[h-3]/2048,size);*got=size;return 1; }
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over);
static int MockGetchar(void)
{
    static const unsigned int next[]={3,1,3,2,3,0};
    assert(held[0] && held[1]);
    if(abortInput)return EOF;
    assert(step<sizeof(next)/sizeof(next[0]));
    mask=next[step++];return '\n';
}
#define RCD09_MULTI_MOCK
#define getchar MockGetchar
#define main MultiMain
#include "NT09_MULTI_TEST.C"
#undef main
#undef getchar
static BOOL DeviceIoControl(HANDLE h,DWORD code,void *in,DWORD inBytes,void *out,DWORD outBytes,DWORD *got,void *over)
{
    unsigned int t=h-1;
    PACKET *v;
    RCD_NT_SCSI_ADDRESS *addr;
    (void)in;(void)inBytes;(void)over;
    assert(t<2 && held[t]);
    if(code==RCD_NT_GET_SCSI_ADDRESS){
        addr=(RCD_NT_SCSI_ADDRESS*)out;memset(addr,0,sizeof(*addr));
        addr->Length=sizeof(*addr);addr->PortNumber=3;addr->TargetId=(UCHAR)(t+baseTarget);
        *got=sizeof(*addr);return 1;
    }
    assert(code==RCD_TEST_SPT_IOCTL);
    v=(PACKET*)out;assert(v->Spt.TargetId==t+baseTarget);
    *got=outBytes;
    if(!(mask&(1U<<t))){
        assert(v->Spt.Cdb[0]==0);v->Spt.ScsiStatus=2;v->Sense[2]=2;v->Sense[12]=0x3A;return 1;
    }
    if(v->Spt.Cdb[0]==0){v->Spt.ScsiStatus=0;return 1;}
    if(v->Spt.Cdb[0]==0x25){
        RcdPutBe32(v->Data,sectors[t]-1);RcdPutBe32(v->Data+4,2048);return 1;
    }
    assert(v->Spt.Cdb[0]==0x28);++reads;
    Fill(v->Data,t,RcdGetBe32(v->Spt.Cdb+2),2048);
    if(badRead)v->Data[0]^=1;
    return 1;
}
static void Reset(void)
{
    assert(!held[0] && !held[1]);
    mask=step=opens=closes=reads=sourceOpens=sourceCloses=badRead=abortInput=denied=baseTarget=0;
}
int main(void)
{
    char *args[]={"test","E:","one.iso","G:","two.iso","--wait-mount","--upper",NULL};
    assert(MultiMain(6,args)==0);
    assert(step==6 && opens==2 && closes==2 && reads==32 && !denied);
    assert(sourceOpens==8 && sourceCloses==8);
    Reset();baseTarget=2;
    assert(MultiMain(7,args)==0 && step==6 && reads==32 && closes==2);
    Reset();mask=3;
    assert(MultiMain(5,args)==1 && denied==2 && !opens);
    Reset();badRead=1;
    assert(MultiMain(6,args)==1 && step==1 && opens==2 && closes==2 && sourceOpens==sourceCloses);
    Reset();abortInput=1;
    assert(MultiMain(6,args)==1 && step==0 && opens==2 && closes==2);
    puts("NT09 MULTI SESSION MOCK PASS");return 0;
}
