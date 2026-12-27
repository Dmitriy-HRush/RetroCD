/* Included by RetroCD.c after its shared console helpers. */
#ifndef RCD_NT_CLIENT_H
#define RCD_NT_CLIENT_H

#include "../BUSNT/DRIVER/CONTROL_ABI.H"
#include "../BUSNT/FORMATS/CUE_CONTROL.H"
#include "../BUSNT/FORMATS/CCD_MAP.H"
#include "../BUSNT/FORMATS/MDS_MAP.H"
#include "../BUSNT/FORMATS/NRG_MAP.H"

#include "NT_PRIVILEGE.H"

#include "NT_DRIVE_ID.H"
#include "../GENERAL/TRAY_STARTUP.H"

/* Translate native statuses to the common CLI's Win32 error vocabulary. */
static DWORD RcdNtImageError(ULONG status)
{
    switch (status) {
    case 0xC000000FUL: /* STATUS_NO_SUCH_FILE */
    case 0xC0000034UL: /* STATUS_OBJECT_NAME_NOT_FOUND */
        return ERROR_FILE_NOT_FOUND;
    case 0xC000003AUL: /* STATUS_OBJECT_PATH_NOT_FOUND */
        return ERROR_PATH_NOT_FOUND;
    case 0xC000000DUL: /* STATUS_INVALID_PARAMETER */
        return ERROR_INVALID_PARAMETER;
    case 0xC0000011UL: return ERROR_HANDLE_EOF;
    case 0xC0000022UL: return ERROR_ACCESS_DENIED;
    case 0xC0000043UL: return ERROR_SHARING_VIOLATION;
    default: return 0;
    }
}

static int RcdNtExchangeRaw(HANDLE control, DWORD code, void *request,
                            DWORD requestBytes,RCD04_REPLY *reply,
                            const char *image)
{
    DWORD got, error;
    BOOL ok;
    ok = DeviceIoControl(control, code, request, requestBytes,
                         reply, sizeof(*reply), &got, NULL);
    error = ok ? ERROR_SUCCESS : GetLastError();
    if (!ok) {
        printf("RetroCD NT control failed: error %lu\n", error);
        return 3;
    }
    if (got != sizeof(*reply) || reply->Abi != RCD04_ABI) {
        puts("RetroCD NT control protocol mismatch.");
        return 3;
    }
    if (reply->NativeStatus != 0) {
        error = image != NULL ? RcdNtImageError(reply->NativeStatus) : 0;
        if (error && (code==RCD06_CUE_IOCTL || (code==RCD06_MDX_IOCTL || code==RCD06_MDX_MULTI_IOCTL))) {
            if(error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND)
                RcdPrintImageNotFound(image);
            else {
                SetLastError(error);
                PrintWinError((code==RCD06_MDX_IOCTL || code==RCD06_MDX_MULTI_IOCTL)?"mount MDX image":
                              RcdDetectImageFormat(image)==RCD_IMAGE_FORMAT_CCD?
                              "mount CCD/IMG image":
                              RcdDetectImageFormat(image)==RCD_IMAGE_FORMAT_MDS?
                              "mount MDF/MDS image":
                              RcdDetectImageFormat(image)==RCD_IMAGE_FORMAT_NRG?
                              "mount NRG image":"mount CUE/BIN image");
            }
        } else if (error)
            RcdPrintIsoMountError(error, image);
        else
            printf("RetroCD NT operation failed: NTSTATUS 0x%08lX\n",
                   reply->NativeStatus);
        return 3;
    }
    return 0;
}

static int RcdNtExchange(HANDLE control,RCD04_REQUEST *request,
                         RCD04_REPLY *reply,const char *image)
{
    return RcdNtExchangeRaw(control,RCD04_IOCTL,request,sizeof(*request),reply,image);
}

#include "NT_POOL.H"
#include "NT_POOL_BOOT.H"
#include "NT_ADD_AUTORUN.H"
#include "NT_CLI_MEDIA.H"

/* Reuse the existing parsers and RMAP builders. The validated base
 * mapped-image ABI4 transport and audio worker are shared. */
static int RcdNtMountMapped(HANDLE control,const char *path,int format,RCD04_REPLY *reply)
{
    RCD_CUE_DISC *disc;
    RCD_CCD_METADATA metadata;
    BYTE *packet=NULL;
    DWORD bytes=0,i,wireBytes=sizeof(RCD06_CUE_REQUEST);
    RCD06_CUE_REQUEST *req,*larger;
    PRCD_DISC_CCD_EXTRA extra;
    const RCD_DISC_MAP_HEADER *hdr;
    const RCD_DISC_FILE_DESC *file;
    int ok,result=2;
    disc=(format==RCD_IMAGE_FORMAT_CUE || format==RCD_IMAGE_FORMAT_CCD)?
         (RCD_CUE_DISC*)malloc(sizeof(*disc)):NULL;
    req=(RCD06_CUE_REQUEST*)malloc(sizeof(*req));
    if((!disc && (format==RCD_IMAGE_FORMAT_CUE || format==RCD_IMAGE_FORMAT_CCD)) || !req){
        puts("Not enough memory for disc map.");
        free(disc);free(req);return 2;
    }
    if(format==RCD_IMAGE_FORMAT_NRG){
        ok=RcdBuildNrgDiscMap(path,0,&packet,&bytes);
    }else if(format==RCD_IMAGE_FORMAT_MDS){
        ok=RcdBuildMdsDiscMap(path,0,&packet,&bytes);
    }else if(format==RCD_IMAGE_FORMAT_CCD){
        ZeroMemory(&metadata,sizeof(metadata));
        ok=RcdParseCcdEx(path,disc,&metadata);
        if(ok)ok=RcdBuildCcdDiscMap(disc,&metadata,0,&packet,&bytes);
        free(metadata.Entries);
    }else{
        ok=RcdParseCue(path,disc);
        if(ok)ok=RcdBuildDiscMap(disc,0,&packet,&bytes);
    }
    if(ok){
        ZeroMemory(req,sizeof(*req));
        req->Abi=RCD06_CUE_ABI;req->TotalBytes=sizeof(*req);
        if(format==RCD_IMAGE_FORMAT_NRG)
            ok=Rcd06NrgFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,&req->Geometry);
        else if(format==RCD_IMAGE_FORMAT_MDS)
            ok=Rcd06MdsFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,&req->Geometry);
        else if(format==RCD_IMAGE_FORMAT_CCD)
            ok=Rcd06CcdFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,&req->Geometry);
        else
            ok=Rcd06MultiFromPacket(packet,bytes,18,RCD04_MAX_SECTORS,&req->Geometry);
        if(!ok){
            puts(format==RCD_IMAGE_FORMAT_NRG?"Unsupported NRG track or file geometry.":
                 format==RCD_IMAGE_FORMAT_MDS?"Unsupported MDF/MDS track or file geometry.":
                 format==RCD_IMAGE_FORMAT_CCD?"Unsupported CCD/IMG track or file geometry.":
                 "Unsupported CUE/BIN track or file geometry.");
        }else{
            hdr=(const RCD_DISC_MAP_HEADER*)packet;
            file=(const RCD_DISC_FILE_DESC*)(hdr+1);
            ok=MultiByteToWideChar(CP_ACP,0,hdr->CuePath,-1,req->DescriptorPath,RCD04_PATH_CHARS)!=0;
            for(i=0;ok && i<hdr->FileCount;++i)
                ok=MultiByteToWideChar(CP_ACP,0,file[i].Path,-1,req->BackingPath[i],RCD04_PATH_CHARS)!=0;
            if(ok && format==RCD_IMAGE_FORMAT_CCD){
                extra=RcdCcdExtraAt((PRCD_DISC_MAP_HEADER)packet,bytes);
                if(!extra)ok=0;
                else{
                    wireBytes=sizeof(*req)+RCD06_CCD_META_BYTES(extra->IndexCount);
                    larger=(RCD06_CUE_REQUEST*)realloc(req,wireBytes);
                    if(!larger)ok=0;
                    else{
                        req=larger;
                        ok=Rcd06CcdFillMeta(extra,(RCD06_CCD_META*)(req+1),
                                            wireBytes-sizeof(*req));
                    }
                }
            }
            if(ok && format==RCD_IMAGE_FORMAT_MDS){
                ULONG metaBytes=Rcd06MdsMetaSize(hdr,bytes);
                if(!metaBytes)ok=0;
                else{
                    wireBytes=sizeof(*req)+metaBytes;
                    larger=(RCD06_CUE_REQUEST*)realloc(req,wireBytes);
                    if(!larger)ok=0;
                    else{
                        req=larger;
                        ok=Rcd06MdsFillMeta(hdr,bytes,(RCD06_MDS_META*)(req+1),metaBytes);
                    }
                }
            }
            if(!ok)puts("Cannot prepare image path or format metadata.");
            else if(!Rcd06CueWireValid(req,wireBytes))
                puts("Invalid mapped-image metadata.");
            else result=RcdNtExchangeRaw(control,RCD06_CUE_IOCTL,req,wireBytes,reply,path);
        }
    }
    if(!result){
        for(i=0;i<req->Geometry.TrackCount;++i)
            if(req->Geometry.Tracks[i].Flags&RCD_TRACK_FLAG_AUDIO){
                if(!RcdStartAudioWorker())puts("Cannot start CD Audio worker.");
                break;
            }
        RcdD24NotifyUnitsChanged();
    }
    free(req);free(packet);free(disc);return result;
}

static int RcdNtQueryPool(void)
{
    if (RcdPoolSnapshot(&RcdPoolBefore)) return 1;
    puts("Cannot query RetroCD drives: NT pool inventory or drive mapping verification failed.");
    return 0;
}

static int RcdNtCommand(ULONG operation, DWORD letter, const char *image,
                        int expectedTarget)
{
    RCD04_REQUEST request;
    RCD04_REPLY reply;
    HANDLE control;
    char full[MAX_PATH], drive[3], path[RCD04_PATH_CHARS * 2];
    int result,target,wasMounted=0,format=RCD_IMAGE_FORMAT_UNKNOWN;

    ZeroMemory(&request, sizeof(request));
    request.Abi = RCD04_ABI;
    request.Operation = operation;
    if (image != NULL) {
        if(!RcdPrepareMountImage(image,full,sizeof(full),&format))return 2;
        if (!MultiByteToWideChar(CP_ACP, 0, full, -1, request.Path,
                                 RCD04_PATH_CHARS)) {
            puts("Invalid or too long image path.");
            return 2;
        }
    }

    if (!RcdNtEnableLoadPrivilege()) {
        puts("RetroCD NT requires SeLoadDriverPrivilege (Administrator).");
        return 2;
    }
    if(letter==RCD_LETTER_AUTO){
        if(!RcdNtQueryPool())return 3;
        for(letter=4;letter<26;++letter)
            if(RcdPoolBefore.SlotAtLetter[letter]>=0)break;
        if(letter==26){puts("No RetroCD drives are present.");return 2;}
        expectedTarget=RcdPoolBefore.SlotAtLetter[letter];
    }
    target=RcdNtTargetOfDrive(letter);
    if(target<0){
        FormatDrive(letter,drive);
        printf("RetroCD drive %s not found.\n",drive);
        return 2;
    }
    if(expectedTarget>=0 && target!=expectedTarget){
        puts("RetroCD drive mapping changed; retry the command.");return 3;
    }
    control = CreateFileA(RcdNtControlPath((DWORD)target), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                          OPEN_EXISTING, 0, NULL);
    if (control == INVALID_HANDLE_VALUE) {
        PrintWinError("open RetroCD NT control device");
        return 2;
    }

    if (operation == RCD04_UNMOUNT)
        result = RcdNtUnmountOnControl(control,&request,&reply,&wasMounted);
    else if(operation==RCD04_MOUNT && image &&
       format==RCD_IMAGE_FORMAT_MDX)
        result=RcdMountMdxImage(control,0,RCD_LETTER_AUTO,full,1,(DWORD)target);
    else if(operation==RCD04_MOUNT && image &&
       (format==RCD_IMAGE_FORMAT_CUE || format==RCD_IMAGE_FORMAT_CCD ||
        format==RCD_IMAGE_FORMAT_MDS || format==RCD_IMAGE_FORMAT_NRG))
        result=RcdNtMountMapped(control,full,format,&reply);
    else
        result = RcdNtExchange(control, &request, &reply,
                               image != NULL ? full : NULL);
    CloseHandle(control);
    if (result)
        return result;

    if(operation!=RCD04_STATUS)RcdD24NotifyUnitsChanged();
    FormatDrive(letter, drive);
    if (operation == RCD04_STATUS) {
        reply.Path[RCD04_PATH_CHARS - 1] = 0;
        if (!reply.Mounted)
            strcpy(path, "<empty>");
        else if (!reply.Path[0] || !WideCharToMultiByte(CP_ACP, 0, reply.Path, -1,
                                     path, sizeof(path), NULL, NULL))
            strcpy(path, "<mounted>");
        printf("  %s  %s\n", drive, path);
    } else if (operation == RCD04_MOUNT) {
        if (letter < 26)
            printf("Image mounted in %s %s\n", drive, full);
        else
            printf("Image mounted: %s\n", full);
    } else {
        if (!wasMounted) RcdPrintNoMountedImage();
        else if (letter < 26)
            printf("Image unmounted from %s.\n", drive);
        else
            puts("Image unmounted.");
    }
    return 0;
}

/* Keep the existing status format; identify every visible unit by SCSI target. */
static int RcdNtStatusAll(void)
{
    DWORD letter,count=0;
    int result=0,rc;
    if(!RcdNtQueryPool())return 3;
    for(letter=0;letter<26;++letter)if(RcdPoolBefore.SlotAtLetter[letter]>=0)++count;
    printf("RetroCD " RCD_VERSION_STRING " - drives: %lu\n",count);
    for(letter=0;letter<26;++letter)if(RcdPoolBefore.SlotAtLetter[letter]>=0){
        rc=RcdNtCommand(RCD04_STATUS,letter,NULL,RcdPoolBefore.SlotAtLetter[letter]);if(rc)result=3;
    }
    return result;
}
static int RcdNtAddRemove(int add,DWORD letter)
{
    unsigned int t,i;DWORD occupied=0;int selected,target=-1,hadActive=0;RCD04_REPLY reply;RCD_CDA_ADD_CONTEXT cdaCtx;
    if(!RcdNtQueryPool())return 3;
    if(add){
        ZeroMemory(&cdaCtx,sizeof(cdaCtx));
        for(t=0;t<RCD04_SLOT_COUNT;++t)if(RcdPoolBefore.LetterAtSlot[t]>=0)hadActive=1;
        RcdCdaBeforeAddEx(&cdaCtx,hadActive,1);
        if(letter==RCD_LETTER_AUTO){
            for(i=0;i<26;++i)if(RcdPoolBefore.Links[i].Bit || RcdPoolBefore.Links[i].Bytes)occupied|=1UL<<i;
            selected=RcdPoolFirstFree(occupied);
            if(selected<0){puts("No free drive letter is available in E:..Z:.");return 2;}letter=(DWORD)selected;
        }
        if(RcdPoolBefore.Links[letter].Bit || RcdPoolBefore.Links[letter].Bytes){
            printf("Drive %c: is already in use.\n",(int)('A'+letter));return 2;
        }
        target=RcdPoolFirstHidden(RcdPoolBefore.LetterAtSlot,RCD04_SLOT_COUNT);
        if(target<0){puts("Maximum number of RetroCD drives (4) reached.");return 2;}
        if(!RcdPoolStatus((DWORD)target,&reply)){
            puts("Cannot query RetroCD drive status.");return 3;
        }
        if(reply.Mounted){puts("Hidden RetroCD drive still contains an image.");return 3;}
    }else{
        if(letter==RCD_LETTER_AUTO){
            selected=RcdPoolLastVisible(RcdPoolBefore.SlotAtLetter);if(selected>=0)letter=(DWORD)selected;
        }
        if(letter>=26 || (target=RcdPoolBefore.SlotAtLetter[letter])<0){
            if(letter<26)printf("RetroCD drive %c: not found.\n",(int)('A'+letter));
            else puts("No RetroCD drives are present.");
            return 2;
        }
        /* Even an empty target may have a failed-close bank. Confirm
         * cleanup through the worker before any DOS alias mutation. */
        if(RcdNtCommand(RCD04_UNMOUNT,letter,NULL,target))return 3;
    }
    if(!(add ? RcdPoolChange(1,(unsigned int)target,(unsigned int)letter) :
               RcdPoolChangeEx(0,(unsigned int)target,(unsigned int)letter,1))){
        puts("RetroCD drive letter change failed.");return 3;
    }
    if(add && !RcdNtDefaultAutoRun((unsigned int)target,letter))return 3;
    if(add)printf("RetroCD drive %c: added.\n",(int)('A'+letter));
    else printf("RetroCD drive %c: removed (target %d).\n",(int)('A'+letter),target);
    if(add)RcdCdaAfterAdd(&cdaCtx,letter);
    else if(RcdTrayForgetStartup(letter)!=ERROR_SUCCESS)
        puts("WARNING: drive removed but startup preference could not be cleared.");
    RcdD24NotifyUnitsChanged();return 0;
}
static DWORD RcdNtAutoRunMask(int *queried)
{
    DWORD mask=0,i;
    for(i=0;i<26;++i)if(RcdPoolBefore.SlotAtLetter[i]>=0)mask|=1UL<<i;
    *queried=1;return mask;
}
static int RcdNtAutoRun(const char *action,DWORD letter)
{
    DWORD mask=0,owner,i;
    int off=!_stricmp(action,"off"),on=!_stricmp(action,"on");
    if(!_stricmp(action,"status") && letter==RCD_LETTER_AUTO)return RcdArStatus()?0:3;
    if((!_stricmp(action,"scan") || !_stricmp(action,"auto")) && letter==RCD_LETTER_AUTO){
        DWORD planned,protectedMask;int rc;
        RcdArRetroLettersOverride=RcdNtAutoRunMask;
        if(!_stricmp(action,"scan"))rc=RcdArScan(&planned,&protectedMask,1);
        else{
            rc=RcdArAutoConfigure(0);
            if(rc)RcdNtArNotify();
        }
        RcdArRetroLettersOverride=NULL;return rc?0:3;
    }
    if(!off && !on)return 1;
    if(letter<26){
        if(off && RcdPoolBefore.SlotAtLetter[letter]<0){
            printf("AutoRun: %c: is not an active RetroCD drive.\n",(int)('A'+letter));return 2;
        }
        mask=1UL<<letter;
    }else if(off){
        for(i=0;i<26;++i)if(RcdPoolBefore.SlotAtLetter[i]>=0)mask|=1UL<<i;
        if(!mask){puts("AutoRun: no active RetroCD drives found.");return 2;}
    }else{
        if(!RcdArReadValue(RCD_AR_OWNER_KEY,RCD_AR_OWNER_VAL,&owner,NULL))return 3;
        mask=owner;
    }
    return RcdNtArChange(mask,off)?0:3;
}

#if !RCD_RELEASE_BUILD
static int RcdNtQCommand(int clear)
{
    RCD_Q_STATUS q;
    HANDLE h;
    DWORD got,err,letter,attempt;
    BOOL ok=FALSE;
    char drive[3];
    if(!RcdNtEnableLoadPrivilege()){
        puts("RetroCD NT requires SeLoadDriverPrivilege (Administrator).");
        return 2;
    }
    h=CreateFileA(RCD04_WIN32,GENERIC_READ|GENERIC_WRITE,
                  FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){PrintWinError("open RetroCD NT control");return 2;}
    err=ERROR_SUCCESS;
    for(attempt=0;attempt<20;++attempt){
        ZeroMemory(&q,sizeof(q));q.Version=RCD_Q_STATUS_VERSION;got=0;
        ok=DeviceIoControl(h,clear?IOCTL_RCD_Q_CLEAR:IOCTL_RCD_Q_STATUS,
                &q,sizeof(q),clear?NULL:&q,clear?0:sizeof(q),&got,NULL);
        if(ok)break;
        err=GetLastError();
        if(err!=ERROR_BUSY)break;
        Sleep(25);
    }
    CloseHandle(h);
    if(!ok){
        printf("NT %s failed: error %lu (requires diagnostic NT4 drivers)\n",
               clear?"qclear":"qstatus",err);
        return 3;
    }
    if(clear){puts("Q-channel diagnostics cleared.");return 0;}
    if(got!=sizeof(q)||q.Version!=RCD_Q_STATUS_VERSION||q.Target!=0){
        puts("NT QSTATUS protocol mismatch.");return 3;
    }
    for(letter=2;letter<26;++letter)if(RcdNtOwnsDrive(letter))break;
    FormatDrive(letter<26?letter:RCD_LETTER_AUTO,drive);
    RcdPrintQStatus(&q,drive,0);
    return 0;
}
#endif

static int RcdNtRunCliLocked(int argc,char **argv,const RCD_CLI_REQUEST *cli)
{
    DWORD letter=(DWORD)cli->Letter;
    const char *command=argv[1];
    int rc,expectedTarget=-1;
    if(argc==2 && !_stricmp(command,"nt-pool-reset")){
        if(RcdPoolReset()){puts("NT pool reset PASS (once per boot).");return 0;}
        puts("NT pool reset failed: four empty native RetroCD devices required.");return 3;
    }
    if(!RcdPoolReady()){
        puts("RetroCD NT pool is not initialized. Wait for the boot helper or run RETROCD nt-pool-reset.");return 3;
    }
#if !RCD_RELEASE_BUILD
    if(argc==2 && (!_stricmp(command,"qstatus") || !_stricmp(command,"qclear")))
        return RcdNtQCommand(!_stricmp(command,"qclear"));
#endif
    switch(cli->Command){
    case RCD_CLI_STATUS:
        return RcdNtStatusAll();
    case RCD_CLI_ADD:
    case RCD_CLI_REMOVE:
        return RcdNtAddRemove(cli->Command==RCD_CLI_ADD,letter);
    case RCD_CLI_AUTORUN:
        if(!RcdNtQueryPool())return 3;
        return RcdNtAutoRun(cli->Action,letter);
    case RCD_CLI_UNMOUNT:
        if(letter==RCD_LETTER_AUTO){
            if(!RcdNtQueryPool())return 3;
            rc=RcdNtSelectMounted(RcdPoolBefore.SlotAtLetter,&letter);
            if(rc){puts("Cannot query RetroCD drive status.");return rc;}
            if(letter==RCD_LETTER_AUTO){RcdPrintNoMountedImage();return 2;}
            expectedTarget=RcdPoolBefore.SlotAtLetter[letter];
        }
        return RcdNtCommand(RCD04_UNMOUNT,letter,NULL,expectedTarget);
    case RCD_CLI_MOUNT:
        return RcdNtCommand(RCD04_MOUNT,letter,cli->Image,-1);
    default:
        puts("Invalid command or arguments. Use RETROCD HELP.");return 1;
    }
}
static int RcdNtRunCli(int argc,char **argv,const RCD_CLI_REQUEST *cli)
{
    HANDLE mutex;int rc;
    if(argc==2 && !_stricmp(argv[1],"nt-boot-service"))return RcdNtBootService();
    if(argc==2 && !_stricmp(argv[1],"nt-boot-install"))return RcdNtBootInstallCurrent();
    if(!RcdNtEnableLoadPrivilege()){
        puts("RetroCD NT requires SeLoadDriverPrivilege (Administrator).");return 2;
    }
    if(!RcdPoolInit()){puts("Cannot initialize RetroCD NT native APIs.");return 2;}
    mutex=RcdPoolLock();if(!mutex){puts("RetroCD NT drive operation is busy.");return 3;}
    rc=RcdNtRunCliLocked(argc,argv,cli);RcdPoolUnlock(mutex);return rc;
}

#endif
