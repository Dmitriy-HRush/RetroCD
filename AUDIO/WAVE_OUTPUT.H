/* NT4 waveOut output. Included by CDDA_PLAYER.C after
 * the shared PCM source/route functions. No independent parser/player.
 * All calls on the existing user-mode audio worker thread.
 * Only WHDR_DONE permits reuse; no inferred DirectSound laps.
 * Dynamic imports preserve Win9x EXE import table. */
#ifndef RCD_WAVE_OUTPUT_H
#define RCD_WAVE_OUTPUT_H
#define RCD_WAVE_BLOCKS 8UL
typedef MMRESULT (WINAPI *RCD_WAVE_OPEN)(LPHWAVEOUT,UINT,WAVEFORMATEX *,DWORD,DWORD,DWORD);
typedef MMRESULT (WINAPI *RCD_WAVE_HEADER)(HWAVEOUT,LPWAVEHDR,UINT);
typedef MMRESULT (WINAPI *RCD_WAVE_SIMPLE)(HWAVEOUT);
static struct {
    HMODULE dll;
    HWAVEOUT handle;
    RCD_WAVE_OPEN open;
    RCD_WAVE_HEADER prepare,write,unprepare;
    RCD_WAVE_SIMPLE pause,restart,reset,close;
    WAVEHDR hdr[RCD_WAVE_BLOCKS];
    BYTE *data;
    BYTE prepared[RCD_WAVE_BLOCKS];
    DWORD head,queued,submitted,completed,underruns;
} gw;

#if !RCD_RELEASE_BUILD
static void RcdWaveLog(const char *event,MMRESULT rc)
{
    FILE *f;
    if(!gWaveTracePath[0])return;
    f=fopen(gWaveTracePath,"a");
    if(!f)return;
    fprintf(f,"wave=1 tick=%lu event=%s mmresult=%u submitted=%lu completed=%lu queued=%lu underruns=%lu\n",
        GetTickCount(),event,(unsigned)rc,gw.submitted,gw.completed,gw.queued,gw.underruns);
    fclose(f);
}
#else
#define RcdWaveLog(event,rc) ((void)0)
#endif

/* Never free submitted memory until the driver returns it. If reset,
 * unprepare or close fails, retain state for a later cleanup attempt. */
static int RcdWaveClose(void)
{
    DWORD i;
    MMRESULT rc;
    if(gw.handle){
        rc=gw.reset(gw.handle);
        if(rc){RcdWaveLog("RESET_FAIL",rc);return 0;}
        for(i=0;i<RCD_WAVE_BLOCKS;++i)if(gw.prepared[i]){
            rc=gw.unprepare(gw.handle,&gw.hdr[i],sizeof(WAVEHDR));
            if(rc){RcdWaveLog("UNPREPARE_FAIL",rc);return 0;}
            gw.prepared[i]=0;
        }
        rc=gw.close(gw.handle);
        if(rc){RcdWaveLog("CLOSE_FAIL",rc);return 0;}
        gw.handle=NULL;
    }
    if(gw.data)free(gw.data);
    if(gw.dll)FreeLibrary(gw.dll);
    memset(&gw,0,sizeof(gw));return 1;
}

/* Per-stream gain, not waveOutSetVolume (may change global mixer).
 * Already queued audio retains its previous route/volume. */
static void RcdWaveGain(BYTE *data,DWORD bytes)
{
    SHORT *p=(SHORT*)data;
    DWORD i;
    LONG l=gp.volumes[0],r=gp.volumes[1];
    if(l==255 && r==255)return;
    for(i=0;i<bytes/4UL;++i){
        p[2*i]=(SHORT)(((LONG)p[2*i]*l)/255);
        p[2*i+1]=(SHORT)(((LONG)p[2*i+1]*r)/255);
    }
}
static int RcdWaveSubmit(DWORD i)
{
    WAVEHDR *h=&gw.hdr[i];
    DWORD n=gp.remaining<RCD_CDDA_BLOCK_SECTORS?gp.remaining:RCD_CDDA_BLOCK_SECTORS;
    MMRESULT rc;
    if(!n || gw.prepared[i])return 0;
    memset(h,0,sizeof(*h));
    h->lpData=(LPSTR)(gw.data+i*RCD_CDDA_BLOCK_BYTES);
    h->dwBufferLength=n*RCD_CDDA_SECTOR_BYTES;
    if(!RcdAudioReadRegion(h->lpData,h->dwBufferLength)){RcdWaveLog("PCM_FAIL",0);return 0;}
    RcdAudioRoute(h->lpData,h->dwBufferLength);
    RcdWaveGain((BYTE*)h->lpData,h->dwBufferLength);
    rc=gw.prepare(gw.handle,h,sizeof(*h));
    if(rc){RcdWaveLog("PREPARE_FAIL",rc);return 0;}
    gw.prepared[i]=1;
    rc=gw.write(gw.handle,h,sizeof(*h));
    if(rc){RcdWaveLog("WRITE_FAIL",rc);return 0;}
    ++gw.queued;gw.submitted+=n;
    return 1;
}
static int RcdWaveStart(void)
{
    WAVEFORMATEX fmt;
    MMRESULT rc;
    DWORD i;
    if(!RcdWaveClose())return 0;
    gw.dll=LoadLibraryA("WINMM.DLL");
    if(!gw.dll){RcdWaveLog("LOAD_FAIL",GetLastError());goto fail;}
    gw.open=(RCD_WAVE_OPEN)GetProcAddress(gw.dll,"waveOutOpen");
    gw.prepare=(RCD_WAVE_HEADER)GetProcAddress(gw.dll,"waveOutPrepareHeader");
    gw.write=(RCD_WAVE_HEADER)GetProcAddress(gw.dll,"waveOutWrite");
    gw.unprepare=(RCD_WAVE_HEADER)GetProcAddress(gw.dll,"waveOutUnprepareHeader");
    gw.pause=(RCD_WAVE_SIMPLE)GetProcAddress(gw.dll,"waveOutPause");
    gw.restart=(RCD_WAVE_SIMPLE)GetProcAddress(gw.dll,"waveOutRestart");
    gw.reset=(RCD_WAVE_SIMPLE)GetProcAddress(gw.dll,"waveOutReset");
    gw.close=(RCD_WAVE_SIMPLE)GetProcAddress(gw.dll,"waveOutClose");
    if(!gw.open || !gw.prepare || !gw.write || !gw.unprepare ||
       !gw.pause || !gw.restart || !gw.reset || !gw.close){
        RcdWaveLog("EXPORT_FAIL",0);goto fail;
    }
    gw.data=(BYTE*)malloc(RCD_WAVE_BLOCKS*RCD_CDDA_BLOCK_BYTES);
    if(!gw.data){RcdWaveLog("ALLOC_FAIL",0);goto fail;}
    memset(&fmt,0,sizeof(fmt));
    fmt.wFormatTag=WAVE_FORMAT_PCM;fmt.nChannels=2;
    fmt.nSamplesPerSec=44100UL;fmt.nAvgBytesPerSec=176400UL;
    fmt.nBlockAlign=4;fmt.wBitsPerSample=16;
    rc=gw.open(&gw.handle,WAVE_MAPPER,&fmt,0,0,CALLBACK_NULL);
    if(rc){gw.handle=NULL;RcdWaveLog("OPEN_FAIL",rc);goto fail;}
    rc=gw.pause(gw.handle);
    if(rc){RcdWaveLog("PAUSE_FAIL",rc);goto fail;}
    for(i=0;i<RCD_WAVE_BLOCKS && gp.remaining;++i)
        if(!RcdWaveSubmit(i))goto fail;
    rc=gw.restart(gw.handle);
    if(rc){RcdWaveLog("RESTART_FAIL",rc);goto fail;}
    gp.status=RCD_DS_PLAYING;RcdWaveLog("START",0);return 1;
fail:
    RcdWaveClose();return 0;
}
static DWORD RcdWavePump(DWORD *playedSectors)
{
    WAVEHDR *h;
    MMRESULT rc;
    DWORD i,n;
    if(gp.status!=RCD_DS_PLAYING)return gp.status;
    /* Retire in FIFO order. Bounded by eight outstanding headers. */
    while(gw.queued){
        i=gw.head;h=&gw.hdr[i];
        if(!(*(volatile DWORD*)&h->dwFlags&WHDR_DONE))break;
        n=h->dwBufferLength/RCD_CDDA_SECTOR_BYTES;
        rc=gw.unprepare(gw.handle,h,sizeof(*h));
        if(rc){RcdWaveLog("UNPREPARE_FAIL",rc);goto fail;}
        gw.prepared[i]=0;
        gw.completed+=n;gp.playedBytes=gw.completed*RCD_CDDA_SECTOR_BYTES;
        gw.head=(gw.head+1)%RCD_WAVE_BLOCKS;--gw.queued;
    }
    if(playedSectors)*playedSectors=gw.completed;
    if(!gw.queued){
        if(!gp.remaining){gp.status=RCD_DS_COMPLETE;RcdWaveLog("COMPLETE",0);return gp.status;}
        ++gw.underruns;RcdWaveLog("QUEUE_EMPTY",0);
    }
    while(gw.queued<RCD_WAVE_BLOCKS && gp.remaining){
        i=(gw.head+gw.queued)%RCD_WAVE_BLOCKS;
        if(!RcdWaveSubmit(i))goto fail;
    }
#if !RCD_RELEASE_BUILD
    if(gWaveTracePath[0]){
        DWORD now=GetTickCount();
        if(!gWaveLastLogTick || now-gWaveLastLogTick>=500){
            gWaveLastLogTick=now;RcdWaveLog("PUMP",0);
        }
    }
#endif
    return gp.status;
fail:
    gp.status=RCD_DS_ERROR;RcdWaveClose();return gp.status;
}
#endif
