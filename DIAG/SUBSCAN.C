/* Offline recursive collection scan, C89 / ANSI Win32.
 * Included after SUBMETA.C. No writes except a unique report. */
#include <io.h>
#include <fcntl.h>
#define RCD_SUBSCAN_REPARSE 0x400UL

typedef struct RCD_SUBSCAN_GROUP {
    ULONG Tracks,Read,Errors,Matches;
    char Example[MAX_PATH];
    int Complete;
} RCD_SUBSCAN_GROUP;
static RCD_SUBSCAN_GROUP gSubGroups[4][4][2][4];
static const char *gSubFamily[]={"CCD","MDS v1","MDS v2","MDX"};
static const ULONG gSubStride[]={2144,2352,2432,2448};
static const char *gSubKind[]={"INCONCLUSIVE","DEINTERLEAVED","INTERLEAVED","AMBIGUOUS"};
static RCD_SUBMETA_OBSERVER gSubObserver;
static const char *gSubImage;
static ULONG gSubImages,gSubNoSub,gSubCandidates,gSubIdentified,gSubIncomplete;
static ULONG gSubDirs,gSubTreeErrors,gSubReparse,gSubOrphan;
static ULONG gSubTrackResults,gSubTrackKnown,gSubTrackErrors;
static int gSubStop;

static void RcdSubScanResult(unsigned family,ULONG stride,int compressed,
                             int kind,ULONG read,ULONG errors,ULONG matches)
{
    unsigned i;
    RCD_SUBSCAN_GROUP *g;
    ++gSubTrackResults;
    if(kind==1 || kind==2)++gSubTrackKnown;
    if(errors)++gSubTrackErrors;
    for(i=0;i<4;++i)if(gSubStride[i]==stride)break;
    if(i==4 || family>=4 || kind<0 || kind>=4)return;
    g=&gSubGroups[family][i][compressed?1:0][kind];
    if(!g->Tracks || (!errors && !g->Complete)){
        strcpy(g->Example,gSubImage);g->Complete=errors==0;
    }
    ++g->Tracks;g->Read+=read;g->Errors+=errors;g->Matches+=matches;
}
static void RcdSubScanFlush(void)
{
    if(fflush(stdout)==EOF || ferror(stdout)){
        if(!gSubStop)fputs("SUBSCAN: log write failed; stopping.\n",stderr);
        gSubStop=1;
    }
}
static void RcdSubScanOne(const char *path,int fmt)
{
    int rc;
    ++gSubImages;
    fprintf(stderr,"[%lu] %s\n",gSubImages,path);
    printf("\n============================================================\nIMAGE %lu: %s\n",gSubImages,path);
    gSubImage=path;
    gSubObserver.Family=fmt==RCD_IMAGE_FORMAT_MDX?3:fmt==RCD_IMAGE_FORMAT_CCD?0:1;
    gSubObserver.Candidates=0;
    gSubTrackResults=gSubTrackKnown=gSubTrackErrors=0;
    gRcdSubMetaObserver=&gSubObserver;
    rc=CmdSubMeta(path);
    gRcdSubMetaObserver=NULL;
    if(gSubObserver.Candidates)++gSubCandidates;
    if(gSubTrackKnown)++gSubIdentified;
    if(rc || gSubTrackErrors || gSubTrackKnown!=gSubObserver.Candidates){
        ++gSubIncomplete;
        printf("IMAGE RESULT: INCOMPLETE (identified %lu/%lu candidate tracks, analyzed %lu)\n",
               gSubTrackKnown,gSubObserver.Candidates,gSubTrackResults);
    }else if(!gSubObserver.Candidates){
        ++gSubNoSub;puts("IMAGE RESULT: NO PW96 IN SUPPORTED MAP");
    }else printf("IMAGE RESULT: IDENTIFIED (%lu tracks)\n",gSubTrackKnown);
    gSubImage=NULL;
    RcdSubScanFlush();
}
static int RcdSubScanJoin(const char *dir,const char *name,char *out)
{
    size_t n=strlen(dir),m=strlen(name);
    int sep=n && dir[n-1]!='\\' && dir[n-1]!='/';
    if(n+(sep?1:0)+m>=MAX_PATH)return 0;
    strcpy(out,dir);
    if(sep)out[n++]='\\';
    strcpy(out+n,name);return 1;
}
static void RcdSubScanTree(const char *dir)
{
    WIN32_FIND_DATAA data;
    HANDLE h;
    DWORD error,attr;
    char full[MAX_PATH],pattern[MAX_PATH],descriptor[MAX_PATH],*ext;
    int fmt;
    if(gSubStop)return;
    ++gSubDirs;
    if(!RcdSubScanJoin(dir,"*.*",pattern)){
        printf("SKIP directory (path too long): %s\n",dir);
        ++gSubTreeErrors;RcdSubScanFlush();return;
    }
    h=FindFirstFileA(pattern,&data);
    if(h==INVALID_HANDLE_VALUE){
        error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND){
            printf("SKIP directory (Win32 error %lu): %s\n",error,dir);
            ++gSubTreeErrors;RcdSubScanFlush();
        }
        return;
    }
    for(;;){
        if(strcmp(data.cFileName,".") && strcmp(data.cFileName,"..")){
            if(!RcdSubScanJoin(dir,data.cFileName,full)){
                printf("SKIP long path: %s / %s\n",dir,data.cFileName);
                ++gSubTreeErrors;RcdSubScanFlush();
            }else if(data.dwFileAttributes&RCD_SUBSCAN_REPARSE){
                printf("SKIP reparse point: %s\n",full);
                ++gSubReparse;RcdSubScanFlush();
            }else if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){
                RcdSubScanTree(full);
            }else{
                fmt=RcdDetectImageFormat(full);
                if(fmt==RCD_IMAGE_FORMAT_MDS || fmt==RCD_IMAGE_FORMAT_MDX ||
                   fmt==RCD_IMAGE_FORMAT_CCD)RcdSubScanOne(full,fmt);
                else if(fmt==RCD_IMAGE_FORMAT_MDF || fmt==RCD_IMAGE_FORMAT_IMG){
                    strcpy(descriptor,full);ext=strrchr(descriptor,'.');
                    strcpy(ext,fmt==RCD_IMAGE_FORMAT_MDF?".mds":".ccd");
                    attr=GetFileAttributesA(descriptor);
                    if(attr==0xFFFFFFFFUL || (attr&FILE_ATTRIBUTE_DIRECTORY)){
                        printf("UNPAIRED backing file (no same-name descriptor): %s\n",full);
                        ++gSubOrphan;RcdSubScanFlush();
                    }
                }
            }
        }
        if(gSubStop)break;
        if(!FindNextFileA(h,&data)){
            error=GetLastError();
            if(error!=ERROR_NO_MORE_FILES){
                printf("Enumeration error %lu: %s\n",error,dir);
                ++gSubTreeErrors;RcdSubScanFlush();
            }
            break;
        }
    }
    FindClose(h);
}
static int RcdDiagOpenLog(char *path,const char *initial,const char *numbered)
{
    char name[16],full[MAX_PATH];
    HANDLE h;
    DWORD n,error;
    unsigned i;
    int fd;
    for(i=0;i<=9999;++i){
        if(!i)strcpy(name,initial);
        else sprintf(name,numbered,i);
        n=GetFullPathNameA(name,sizeof(full),full,NULL);
        if(!n || n>=sizeof(full))return 0;
        h=CreateFileA(full,GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL,NULL);
        if(h!=INVALID_HANDLE_VALUE)break;
        error=GetLastError();
        if(error!=ERROR_FILE_EXISTS && error!=ERROR_ALREADY_EXISTS)return 0;
    }
    if(i>9999)return 0;
    fd=_open_osfhandle((long)h,_O_WRONLY|_O_TEXT);
    if(fd<0){CloseHandle(h);DeleteFileA(full);return 0;}
    fflush(stdout);
    if(_dup2(fd,_fileno(stdout))!=0){
        _close(fd);DeleteFileA(full);return 0;
    }
    if(fd!=_fileno(stdout))_close(fd);
    setvbuf(stdout,NULL,_IONBF,0);
    strcpy(path,full);
    return 1;
}
static void RcdSubScanSummary(void)
{
    unsigned f,s,c,k;
    RCD_SUBSCAN_GROUP *g;
    puts("\n======================= SUBSCAN SUMMARY =======================");
    printf("Directories visited: %lu\nImages scanned: %lu\n",gSubDirs,gSubImages);
    printf("Images with PW96 candidates: %lu\n",gSubCandidates);
    printf("Images with identified Q packing: %lu\n",gSubIdentified);
    printf("Images without PW96 in supported maps: %lu\n",gSubNoSub);
    printf("Images incomplete / unsupported / inconclusive: %lu\n",gSubIncomplete);
    printf("Unpaired backing files: %lu\n",gSubOrphan);
    printf("Directory/path errors: %lu; reparse points skipped: %lu\n",
           gSubTreeErrors,gSubReparse);
    puts("Candidate and identified images may overlap incomplete images.");
    puts("FORMAT | STRIDE | COMPRESSED | Q LAYOUT | TRACKS | FRAMES READ | READ ERRORS | MATCHES");
    for(f=0;f<4;++f)for(s=0;s<4;++s)for(c=0;c<2;++c)for(k=0;k<4;++k){
        g=&gSubGroups[f][s][c][k];
        if(!g->Tracks)continue;
        printf("%s | %lu | %s | %s | %lu | %lu | %lu | %lu\n",
               gSubFamily[f],gSubStride[s],c?"YES":"NO",gSubKind[k],
               g->Tracks,g->Read,g->Errors,g->Matches);
        printf("  Example%s: %s\n",g->Complete?"":" (read errors)",g->Example);
    }
    puts("CCD stride 2352 uses a separate 96-byte SUB sidecar.");
    puts("Summary contains analyzed tracks only; setup failures are listed above.");
    puts("END OF SUBSCAN");
    RcdSubScanFlush();
}
static int CmdSubScan(const char *root)
{
    char full[MAX_PATH],log[MAX_PATH];
    DWORD n,attr;
    n=GetFullPathNameA(root,sizeof(full),full,NULL);
    if(!n || n>=sizeof(full)){
        fputs("SUBSCAN: invalid or too long directory path.\n",stderr);return 1;
    }
    attr=GetFileAttributesA(full);
    if(attr==0xFFFFFFFFUL || !(attr&FILE_ATTRIBUTE_DIRECTORY)){
        fprintf(stderr,"SUBSCAN: directory not found or inaccessible: %s\n",full);return 1;
    }
    if(!RcdDiagOpenLog(log,"SUB_SCAN.LOG","SUB%05u.LOG")){
        fputs("SUBSCAN: cannot create log in current directory.\n",stderr);return 1;
    }
    gSubObserver.Result=RcdSubScanResult;
    fprintf(stderr,"SUBSCAN: recursive scan of %s\nLog: %s\n",full,log);
    printf("SUBSCAN v1\nRoot: %s\nLog: %s\n",full,log);
    puts("Read-only scan; MDS/MDX/CCD descriptors, including subdirectories.");
    puts("Only sampled sectors are read; no image mounting.");
    RcdSubScanFlush();
    RcdSubScanTree(full);
    if(!gSubStop)RcdSubScanSummary();
    fprintf(stderr,"SUBSCAN: %lu images; %lu with identified Q; %lu incomplete.\n",
            gSubImages,gSubIdentified,gSubIncomplete);
    fprintf(stderr,"Log: %s\n",log);
    return (gSubStop || gSubTreeErrors || gSubIncomplete)?1:0;
}
