/* NT09b runtime test, read-only on both virtual drives and backing ISOs.
 * A '-' expected image means that slot must be empty. */
#ifndef RCD09_MULTI_MOCK
#include <windows.h>
#include <winioctl.h>
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stddef.h>
#include "../../../CONTROL/NT_DRIVE_ID.H"
#include "../../../GENERAL/SCSI_BYTES.H"
#include "../../SCSI/SPT_TRANSPORT.H"

static UCHAR expected[2048];
/* Keep the class-device handle obtained before CDFS mounts a medium.
 * NT4 may refuse a new read/write volume open once CDFS is mounted. */
static HANDLE OpenSlot(unsigned int target,const char *letter)
{
    char path[]="\\\\.\\A:";
    HANDLE h;
    DWORD error;
    if(strlen(letter)!=2 || letter[1]!=':' || toupper((unsigned char)letter[0])<'C' ||
       toupper((unsigned char)letter[0])>'Z'){
        printf("Invalid drive letter: %s\n",letter);return INVALID_HANDLE_VALUE;
    }
    path[4]=(char)toupper((unsigned char)letter[0]);
    h=CreateFileA(path,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                  NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){
        error=GetLastError();
        printf("Open %s failed: %lu\n",path,error);
        if(error==ERROR_ACCESS_DENIED)
            puts("NT4 mounted-volume open may be denied; unmount both and use --wait-mount.");
        return h;
    }
    if(RcdNtTargetOfHandle(h)!=(int)target){
        printf("Wrong RetroCD SCSI target for %s (expected %u)\n",letter,target);
        CloseHandle(h);return INVALID_HANDLE_VALUE;
    }
    printf("OPEN PASS TARGET %u LETTER %s\n",target,letter);
    return h;
}
static int CheckSlot(HANDLE h,unsigned int target,const char *letter,const char *image)
{
    HANDLE file=INVALID_HANDLE_VALUE;
    DWORD size,high,got,lbas[4],i,lba;
    int ok=0;
    if(RcdNtTargetOfHandle(h)!=(int)target){
        puts("Held handle no longer identifies expected RetroCD target");goto done;
    }
    printf("TARGET %u LETTER %s EXPECT %s\n",target,letter,image);
    if(!strcmp(image,"-")){
        Init(6,0);p.Spt.TargetId=(UCHAR)target;SptExchange(h,0);
        if(sptIo && sptGot>=offsetof(PACKET,Sense)+18 && p.Spt.ScsiStatus==2 &&
           (p.Sense[2]&15)==6){Init(6,0);p.Spt.TargetId=(UCHAR)target;SptExchange(h,0);}
        ok=sptIo && sptGot>=offsetof(PACKET,Sense)+18 && p.Spt.ScsiStatus==2 &&
           (p.Sense[2]&15)==2 && p.Sense[12]==0x3A && !p.Sense[13];
        printf("TUR io=%d bytes=%lu error=%lu status=%02X sense=%02X/%02X/%02X\n",
               sptIo,sptGot,sptError,(unsigned)p.Spt.ScsiStatus,
               (unsigned)(p.Sense[2]&15),(unsigned)p.Sense[12],(unsigned)p.Sense[13]);
        goto done;
    }
    file=CreateFileA(image,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                    NULL,OPEN_EXISTING,0,NULL);
    if(file==INVALID_HANDLE_VALUE){printf("Open source %s failed: %lu\n",image,GetLastError());goto done;}
    size=GetFileSize(file,&high);
    if(high || size<18*2048UL || size>0x7FFFFFFFUL || size%2048UL){
        printf("Invalid source ISO size: high=%lu low=%lu\n",high,size);goto done;
    }
    Init(10,8);p.Spt.TargetId=(UCHAR)target;p.Spt.Cdb[0]=0x25;
    if(!SendSpt(h,8,1) || RcdGetBe32(p.Data)+1!=size/2048UL ||
       RcdGetBe32(p.Data+4)!=2048UL){puts("Capacity mismatch");goto done;}
    lbas[0]=16;lbas[1]=17;lbas[2]=(size/2048UL)/2;lbas[3]=size/2048UL-1;
    for(i=0;i<4;++i){
        lba=lbas[i];
        if(SetFilePointer(file,lba*2048UL,NULL,FILE_BEGIN)!=lba*2048UL ||
           !ReadFile(file,expected,sizeof(expected),&got,NULL) || got!=sizeof(expected)){
            printf("Source read failed LBA=%lu error=%lu\n",lba,GetLastError());goto done;
        }
        Init(10,2048);p.Spt.TargetId=(UCHAR)target;p.Spt.Cdb[0]=0x28;
        RcdPutBe32(p.Spt.Cdb+2,lba);p.Spt.Cdb[8]=1;
        if(!SendSpt(h,2048,1) || memcmp(p.Data,expected,sizeof(expected))){
            printf("READ mismatch LBA=%lu\n",lba);goto done;
        }
        printf("READ PASS LBA=%lu\n",lba);
    }
    ok=1;
done:
    if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    printf("TARGET %u %s\n",target,ok?"PASS":"FAIL");return ok;
}
static int CheckBoth(unsigned int base,HANDLE h0,HANDLE h1,const char *l0,const char *i0,
                     const char *l1,const char *i1)
{
    int a,b;
    a=CheckSlot(h0,base,l0,i0);b=CheckSlot(h1,base+1,l1,i1);
    fflush(stdout);return a && b;
}
/* stderr keeps instructions visible when stdout is redirected to a log.
 * Require an actual Enter line (or stop on EOF); never launch or mutate
 * media ourselves. The operator uses a second console. */
static int Prompt(const char *l0,const char *i0,const char *l1,const char *i1)
{
    int ch;
    fprintf(stderr,"\nSet %s = %s; %s = %s in another console.\n",
            l0,!strcmp(i0,"-")?"<empty>":i0,l1,!strcmp(i1,"-")?"<empty>":i1);
    fputs("Press Enter here when ready (Ctrl+C to abort).\n",stderr);
    fflush(stderr);
    do { ch=getchar(); } while(ch!='\n' && ch!=EOF);
    return ch=='\n';
}
static int Session(unsigned int base,HANDLE h0,HANDLE h1,const char *l0,const char *i0,
                   const char *l1,const char *i1)
{
    unsigned int n;
    /* Empty, both, second empty, both, first empty, both, empty.
     * Each bit indicates whether the corresponding ISO is expected. */
    static const unsigned char states[]={0,3,1,3,2,3,0};
    const char *a,*b;
    for(n=0;n<sizeof(states)/sizeof(states[0]);++n){
        a=(states[n]&1)?i0:"-";b=(states[n]&2)?i1:"-";
        if(n && !Prompt(l0,a,l1,b)){puts("SESSION ABORT: no input");return 0;}
        printf("STAGE %u EXPECT %s %s | %s %s\n",n+1,l0,a,l1,b);
        if(!CheckBoth(base,h0,h1,l0,a,l1,b)){
            printf("STAGE %u FAIL; session stopped\n",n+1);return 0;
        }
        printf("STAGE %u PASS\n",n+1);fflush(stdout);
    }
    return 1;
}
int main(int argc,char **argv)
{
    HANDLE h0,h1;
    int session=0,ok=0,i,valid=1;
    unsigned int base=0;
    for(i=5;i<argc;++i){
        if(!_stricmp(argv[i],"--wait-mount") && !session)session=1;
        else if(!_stricmp(argv[i],"--upper") && !base)base=2;
        else valid=0;
    }
    if(argc<5 || argc>7 || !valid || (GetVersion()&0x80000000UL) || (GetVersion()&0xFF)!=4 ||
       (session && (!strcmp(argv[2],"-") || !strcmp(argv[4],"-")))){
        puts("NT09_MULTI_TEST <letter:> <ISO or -> <letter:> <ISO or -> [--wait-mount] [--upper]");
        puts("--upper: Target 2/3 (default Target 0/1).");
        puts("--wait-mount: both drives initially empty, two ISO paths required.");
        return 2;
    }
    printf("NT09c MULTI TEST (Targets %u/%u)\n",base,base+1);
    h0=OpenSlot(base,argv[1]);h1=OpenSlot(base+1,argv[3]);
    if(h0!=INVALID_HANDLE_VALUE && h1!=INVALID_HANDLE_VALUE){
        if(session)ok=Session(base,h0,h1,argv[1],argv[2],argv[3],argv[4]);
        else ok=CheckBoth(base,h0,h1,argv[1],argv[2],argv[3],argv[4]);
    }
    if(h0!=INVALID_HANDLE_VALUE)CloseHandle(h0);
    if(h1!=INVALID_HANDLE_VALUE)CloseHandle(h1);
    puts(ok?"NT09 MULTI PASS":"NT09 MULTI FAIL");return ok?0:1;
}
