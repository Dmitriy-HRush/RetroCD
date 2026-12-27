/* NT08g.1: capture comparable CDB replies without modifying drivers.
 * VC5 x86, NT4 SPT / Win9x ASPI. Baseline is read-only. */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <ctype.h>
#define RCD_TEST_BUFFER_BYTES 4096
#include "../../SCSI/SPT_TRANSPORT.H"
#include "../DPM/DPM_ASPI.H"
#include "MMC_READ_PROBE.H"

static HANDLE drive=INVALID_HANDLE_VALUE;
static unsigned records,good,checks,other;
static const char *phase="baseline";
static int lastGood,lastCheck;
static unsigned lastKey,lastAsc,lastAscq;
static ULONG lastBytes; /* bounded SPT bytes, or ASPI buffer size */
static int knownLength;
static unsigned rawType;
static ULONG rawLba=16;
static ULONG HashMore(ULONG h,const UCHAR *q,ULONG n)
{
    while(n--)h=(h^*q++)*16777619UL;
    return h;
}
static ULONG Hash(const UCHAR *q,ULONG n)
{
    return HashMore(2166136261UL,q,n);
}
static void Hex(const UCHAR *q,ULONG n)
{
    while(n--)printf("%02X",(unsigned)*q++);
}
static void Command(unsigned op,unsigned len,ULONG bytes,unsigned dir)
{
    Init(len,bytes);p.Spt.Cdb[0]=(UCHAR)op;p.Spt.DataIn=(UCHAR)dir;
}
static int Capture(const char *id,long alloc)
{
    UCHAR cdb[16],*sense;
    ULONG n=p.Spt.DataTransferLength,dir=p.Spt.DataIn,sl=0,limit,logical;
    unsigned len=p.Spt.CdbLength,target=0;
    int targetKnown=0;
    memcpy(cdb,p.Spt.Cdb,len);
    printf("CASE phase=%s id=%s cdb=",phase,id);Hex(cdb,len);
    printf(" len=%u dir=%s requested=%lu allocation=",len,
           dir==0?"OUT":dir==1?"IN":"NONE",n);
    if(alloc<0)printf("NA");else printf("%ld",alloc);
    if(dir==0 && n){printf(" sent=");Hex(p.Data,n);}
    putchar('\n');fflush(stdout);
    lastBytes=0;knownLength=0;lastCheck=0;
    lastKey=lastAsc=lastAscq=256;
    if(aspiModule){
        lastGood=AspiExchange(n,(unsigned)dir,0xA5);
        target=aspiRequest.TargStatus;
        targetKnown=(aspiRequest.HaStatus==0 &&
            (aspiRequest.Status==1 || target==2));
        sense=aspiRequest.Sense;sl=aspiRequest.SenseLen;
        if(sl>14)sl=14;
        printf("RESULT aspi_return=%08lX aspi_status=%02X host=%02X",
            aspiResult,(unsigned)aspiRequest.Status,(unsigned)aspiRequest.HaStatus);
        if(dir==1)lastBytes=n;
    }else{
        if(dir==1)memset(p.Data,0xA5,n);
        lastGood=SptExchange(drive,n);
        targetKnown=sptIo && sptGot>=sizeof(SPT);
        target=p.Spt.ScsiStatus;sense=p.Sense;
        if(targetKnown && sptGot>offsetof(PACKET,Sense)){
            sl=sptGot-(ULONG)offsetof(PACKET,Sense);
            if(sl>sizeof(p.Sense))sl=sizeof(p.Sense);
            if(sl>p.Spt.SenseInfoLength)sl=p.Spt.SenseInfoLength;
        }
        printf("RESULT ioctl=%d winerr=%lu ioctl_bytes=%lu",sptIo,sptError,sptGot);
        if(targetKnown){
            knownLength=1;
            printf(" reported_transfer=%lu",p.Spt.DataTransferLength);
            if(dir==1 && sptGot>offsetof(PACKET,Data)){
                lastBytes=sptGot-(ULONG)offsetof(PACKET,Data);
                if(lastBytes>n)lastBytes=n;
                if(lastBytes>p.Spt.DataTransferLength)lastBytes=p.Spt.DataTransferLength;
            }
        }
    }
    printf(" target=");
    if(targetKnown)printf("%02X",target);else printf("UNKNOWN");
    printf(" result=%s length=",lastGood?"GOOD":targetKnown && target==2?"CHECK":"OTHER");
    if(knownLength)printf("%lu",p.Spt.DataTransferLength);else printf("UNKNOWN");
    /* SPT returns a sense buffer capacity, not necessarily actual sense
     * length. Never dump a GOOD reply's tail or bytes past additional
     * sense length (the fixed RetroCD response is at most 18 bytes). */
    lastCheck=targetKnown && target==2;
    if(!lastCheck)sl=0;
    if(sl){
        unsigned format=sense[0]&0x7F;
        if(format!=0x70 && format!=0x71 && format!=0x72 && format!=0x73)sl=0;
        else if(sl>=8 && sl>8UL+sense[7])sl=8UL+sense[7];
    }
    if(sl>=3 && ((sense[0]&0x7F)==0x70 || (sense[0]&0x7F)==0x71)){
        lastKey=sense[2]&15;
        printf(" sense_key=%02X",lastKey);
        if(sl>=14){lastAsc=sense[12];lastAscq=sense[13];printf(" asc=%02X ascq=%02X",lastAsc,lastAscq);}
        printf(" valid=%u",(unsigned)((sense[0]&0x80)!=0));
        if(sl>=7 && (sense[0]&0x80))printf(" information=%08lX",RcdGetBe32(sense+3));
    }
    if(sl){printf(" sense_bytes=");Hex(sense,sl);}
    if(dir==1 && lastBytes){
        limit=cdb[0]==0x43?lastBytes:(lastBytes>128?128:lastBytes);
        printf(" %s_bytes=%lu %s_hash=%08lX prefix=",
            knownLength?"captured":"buffer",lastBytes,
            knownLength?"captured":"buffer",Hash(p.Data,lastBytes));
        Hex(p.Data,limit);
        /* Declared protocol length is not an ASPI residual. For fixed reads
         * use the requested length as a candidate, never as proof. */
        logical=lastBytes;
        if(cdb[0]==0x12 && lastBytes>=5)logical=5UL+p.Data[4];
        else if((cdb[0]==0x43 || cdb[0]==0x5A) && lastBytes>=2)
            logical=2UL+RcdGetBe16(p.Data);
        else if(cdb[0]==0x46 && lastBytes>=4){
            logical=RcdGetBe32(p.Data);logical=logical>0xFFFFFFFBUL?0:logical+4;
        }else if(cdb[0]==0x1A)logical=1UL+p.Data[0];
        else if(cdb[0]==0x42 && lastBytes>=4)logical=4UL+RcdGetBe16(p.Data+2);
        else if(cdb[0]==3 && lastBytes>=8)logical=8UL+p.Data[7];
        if(alloc>=0 && logical>(ULONG)alloc)logical=(ULONG)alloc;
        if(lastGood && logical && logical<=lastBytes)
            printf(" candidate_bytes=%lu candidate_hash=%08lX",logical,Hash(p.Data,logical));
    }
    putchar('\n');fflush(stdout);
    ++records;if(lastGood)++good;else if(targetKnown && target==2)++checks;else ++other;
    return lastGood;
}
static int Have(ULONG n)
{
    return lastGood && lastBytes>=n;
}
static int Inquiry(void)
{
    Command(0x12,6,36,1);p.Spt.Cdb[4]=36;
    return Capture("inquiry.identity",36) && Have(36) && (p.Data[0]&31)==5;
}
static int Tur(const char *id)
{
    Command(0,6,0,2);return Capture(id,-1);
}
static void Sense(const char *id,unsigned n)
{
    Command(3,6,n,n?1:2);p.Spt.Cdb[4]=(UCHAR)n;Capture(id,n);
}
static int Capacity(const char *id,ULONG *last,ULONG *block)
{
    Command(0x25,10,8,1);
    if(!Capture(id,-1) || !Have(8))return 0;
    *last=RcdGetBe32(p.Data);*block=RcdGetBe32(p.Data+4);
    printf("CAPACITY last=%lu block=%lu\n",*last,*block);
    return 1;
}
static void Alloc6(const char *id,unsigned op,unsigned flags,unsigned page,
                   unsigned alloc,ULONG bytes)
{
    Command(op,6,bytes,bytes?1:2);
    p.Spt.Cdb[1]=(UCHAR)flags;p.Spt.Cdb[2]=(UCHAR)page;p.Spt.Cdb[4]=(UCHAR)alloc;
    Capture(id,alloc);
}
static void Alloc10(const char *id,unsigned op,unsigned flags,unsigned page,
                    unsigned alloc,ULONG bytes)
{
    Command(op,10,bytes,bytes?1:2);
    p.Spt.Cdb[1]=(UCHAR)flags;p.Spt.Cdb[2]=(UCHAR)page;
    RcdPutBe16(p.Spt.Cdb+7,(USHORT)alloc);Capture(id,alloc);
}
static void Toc(const char *id,unsigned format,unsigned msf,unsigned track,
                unsigned alloc,ULONG bytes)
{
    Command(0x43,10,bytes,bytes?1:2);p.Spt.Cdb[1]=(UCHAR)(msf?2:0);
    p.Spt.Cdb[2]=(UCHAR)format;p.Spt.Cdb[6]=(UCHAR)track;
    RcdPutBe16(p.Spt.Cdb+7,(USHORT)alloc);Capture(id,alloc);
}
static void Sub(const char *id,unsigned msf,unsigned format,unsigned alloc)
{
    Command(0x42,10,alloc,alloc?1:2);p.Spt.Cdb[1]=(UCHAR)(msf?2:0);
    p.Spt.Cdb[2]=(UCHAR)(format?0x40:0);p.Spt.Cdb[3]=(UCHAR)format;
    RcdPutBe16(p.Spt.Cdb+7,(USHORT)alloc);Capture(id,alloc);
}
static int ReadBlocks(const char *id,unsigned op,ULONG lba,ULONG blocks,ULONG bytes)
{
    UCHAR cdb[16];
    unsigned len=RcdMmcReadProbe(cdb,op,lba,blocks);
    if(!len || bytes>sizeof(p.Data)){
        printf("READ_PROBE invalid diagnostic input id=%s\n",id);return 0;
    }
    Command(op,len,bytes,bytes?1:2);
    memcpy(p.Spt.Cdb,cdb,len);
    return Capture(id,-1);
}
static int ReadBlock(const char *id,unsigned op,ULONG lba,ULONG bytes)
{
    return ReadBlocks(id,op,lba,1,bytes);
}
static ULONG Pvd(ULONG *fingerprint)
{
    ULONG n;
    if(!ReadBlock("pvd.read10",0x28,16,2048) || !Have(2048))return 0;
    if(p.Data[0]!=1 || memcmp(p.Data+1,"CD001",5) || p.Data[6]!=1)return 0;
    n=RcdGetBe32(p.Data+84);
    if(n<17 || p.Data[80]!=(UCHAR)n || p.Data[81]!=(UCHAR)(n>>8) ||
       p.Data[82]!=(UCHAR)(n>>16) || p.Data[83]!=(UCHAR)(n>>24) ||
       p.Data[128]!=0 || p.Data[129]!=8 || p.Data[130]!=8 || p.Data[131]!=0)return 0;
    *fingerprint=Hash(p.Data,2048);
    printf("MEDIA extent=%lu PVD=%08lX volume=%.32s\n",n,*fingerprint,p.Data+40);
    return n;
}
static void ReadHeader(const char *id,ULONG lba,unsigned msf)
{
    Command(0x44,10,8,1);p.Spt.Cdb[1]=(UCHAR)(msf?2:0);
    RcdPutBe32(p.Spt.Cdb+2,lba);RcdPutBe16(p.Spt.Cdb+7,8);Capture(id,8);
}
static void BasicReplies(void)
{
    unsigned i;
    static const unsigned shortLen[]={0,1,4,8,36,64};
    for(i=0;i<sizeof(shortLen)/sizeof(shortLen[0]);++i){
        Alloc6("inquiry.alloc",0x12,0,0,shortLen[i],64);
        Alloc10("configuration.alloc",0x46,0,0,shortLen[i],64);
        Alloc6("mode6.2a.alloc",0x1A,8,0x2A,shortLen[i],64);
        Alloc10("mode10.2a.alloc",0x5A,8,0x2A,shortLen[i],64);
        Toc("toc.alloc",0,0,0,shortLen[i],64);
    }
    Alloc6("inquiry.host_short",0x12,0,0,36,4);
    Alloc10("configuration.host_short",0x46,0,0,64,4);
    Alloc6("inquiry.cmddt",0x12,2,0,36,36);
    Alloc6("inquiry.evpd",0x12,1,0,36,36);
    Alloc6("inquiry.page",0x12,0,1,36,36);
    Alloc10("configuration.rt1",0x46,1,0,64,64);
    Alloc10("configuration.rt2",0x46,2,0,64,64);
    for(i=0;i<4;++i){
        Alloc6("mode6.2a.pc",0x1A,0,0x2A|(i<<6),64,64);
        Alloc10("mode10.2a.pc",0x5A,0,0x2A|(i<<6),64,64);
        Alloc6("mode6.audio.pc",0x1A,0,0x0E|(i<<6),64,64);
        Alloc10("mode10.audio.pc",0x5A,0,0x0E|(i<<6),64,64);
    }
    Alloc6("mode6.all",0x1A,0,0x3F,64,64);
    Alloc10("mode10.all",0x5A,0,0x3F,64,64);
    Alloc6("mode6.block",0x1A,0,0,64,64);
    Alloc10("mode10.block",0x5A,0,0,64,64);
    for(i=0;i<=5;++i){
        Toc("toc.lba",i,0,0,4096,4096);
        if(i<=2)Toc("toc.msf",i,1,0,4096,4096);
    }
    Toc("toc.leadout",0,0,0xAA,64,64);
    Sub("sub.status",0,0,4);Sub("sub.lba",0,1,16);Sub("sub.msf",1,1,16);
    Command(0x42,10,64,1);p.Spt.Cdb[2]=0x40;p.Spt.Cdb[3]=1;
    Capture("sub.zero_host64",0);
    Sub("sub.short",0,1,4);Sub("sub.unsupported",0,2,24);
    Command(0x51,10,16,1);RcdPutBe16(p.Spt.Cdb+7,16);Capture("disc_information",16);
    Sense("sense.after.unsupported",18);Sense("sense.second",18);
    Sense("sense.zero",0);Sense("sense.short",4);
}
static void Baseline(ULONG backing,int empty)
{
    ULONG last=0,block=0,extent=0,fp=0,tmp=0;
    Tur("tur.first");Sense("sense.first",18);Tur("tur.second");
    Capacity("capacity.standard",&last,&block);
    Command(0x25,10,8,1);p.Spt.Cdb[8]=1;Capture("capacity.pmi",-1);
    Command(0x25,10,8,1);p.Spt.Cdb[5]=1;Capture("capacity.lba1",-1);
    BasicReplies();
    if(!empty && block==2048){
        extent=Pvd(&fp);
        if(extent){
            ReadBlock("read6.lba16",8,16,2048);
            ReadBlock("read12.lba16",0xA8,16,2048);
            ReadBlock("readcd.cooked",0xBE,16,2048);
            if(rawType && rawLba<extent){
                Command(0xBE,12,2352,1);p.Spt.Cdb[1]=(UCHAR)rawType;
                RcdPutBe32(p.Spt.Cdb+2,rawLba);p.Spt.Cdb[8]=1;p.Spt.Cdb[9]=0xF8;
                Capture("readcd.raw",-1);
            }
            ReadBlock("readmsf.cooked",0xB9,16,2048);
            ReadHeader("header.lba",16,0);ReadHeader("header.msf",16,1);
            ReadBlock("boundary.pvd_last",0x28,extent-1,2048);
            ReadBlock("boundary.pvd_end",0x28,extent,2048);
            if(backing){
                ReadBlock("boundary.backing_last",0x28,backing-1,2048);
                ReadBlock("boundary.backing_end",0x28,backing,2048);
                ReadBlocks("boundary.read10.cross",0x28,backing-1,2,4096);
                ReadBlock("boundary.read12.last",0xA8,backing-1,2048);
                ReadBlock("boundary.read12.end",0xA8,backing,2048);
                ReadBlocks("boundary.read12.cross",0xA8,backing-1,2,4096);
                ReadBlock("boundary.msf.last",0xB9,backing-1,2048);
                ReadBlock("boundary.msf.end",0xB9,backing,2048);
                ReadBlocks("boundary.msf.cross",0xB9,backing-1,2,4096);
            }
            if(last!=0xFFFFFFFFUL){
                ReadBlock("boundary.capacity_last",0x28,last,2048);
                ReadBlock("boundary.capacity_end",0x28,last+1,2048);
            }
            Sense("sense.after.boundary",18);
            Command(0x28,10,0,2);Capture("read10.zero",-1);
            Command(0xA8,12,0,2);Capture("read12.zero",-1);
            Capacity("capacity.after",&tmp,&block);
        }else puts("SKIP data suite: no verified ISO9660 PVD (audio/non-ISO/transport error).");
    }else puts("SKIP data suite: empty requested or block size not 2048.");
}
static int Number(const char *s,ULONG *out)
{
    ULONG n=0,d;
    if(!*s)return 0;
    while(*s){
        if(*s<'0' || *s>'9')return 0;
        d=(ULONG)(*s++-'0');if(n>(0xFFFFFFFFUL-d)/10UL)return 0;n=n*10+d;
    }
    *out=n;return 1;
}
static int Address(const char *s)
{
    char buf[32],*b,*c;
    ULONG ha,target,lun;
    if(strlen(s)>=sizeof(buf))return 0;
    strcpy(buf,s);b=strchr(buf,':');if(!b)return 0;*b++=0;
    c=strchr(b,':');if(!c)return 0;*c++=0;
    if(!Number(buf,&ha) || !Number(b,&target) || !Number(c,&lun) ||
       ha>255 || target>255 || lun>7)return 0;
    aspiHa=(UCHAR)ha;aspiTarget=(UCHAR)target;aspiLun=(UCHAR)lun;return 1;
}
static int SelectBlock(ULONG block,const char *id)
{
    Command(0x15,6,12,0);p.Spt.Cdb[1]=0x10;p.Spt.Cdb[4]=12;
    p.Data[3]=8;RcdPutBe32(p.Data+8,block);return Capture(id,12);
}
static int Prevent(unsigned value,const char *id)
{
    Command(0x1E,6,0,2);p.Spt.Cdb[4]=(UCHAR)value;return Capture(id,-1);
}
static int ExpectedCheck(unsigned key,unsigned asc,unsigned ascq)
{
    return lastCheck && lastKey==key && lastAsc==asc && lastAscq==ascq;
}
static int Eject(const char *id)
{
    Command(0x1B,6,0,2);p.Spt.Cdb[4]=2;return Capture(id,-1);
}
static int Stateful(int eject)
{
    ULONG last,block,fp;
    int restored,unlocked,ok=1,i,empty=0;
    phase="stateful";
    Tur("state.tur.first");Tur("state.tur.second");
    if(!Capacity("state.capacity",&last,&block) || block!=2048 || !Pvd(&fp)){
        puts("Stateful suite needs mounted ISO9660 data media in default 2048 block mode.");return 0;
    }
    /* Never issue WRITE. Optional eject on an explicitly confirmed virtual drive. */
    if(SelectBlock(2352,"select.2352")){
        Capacity("capacity.2352",&last,&block);
        if(lastGood && block==2352)ReadBlock("read10.2352",0x28,16,2352);
    }
    restored=SelectBlock(2048,"restore.2048");
    if(!restored)restored=SelectBlock(2048,"restore.2048.retry");
    if(restored)restored=Capacity("restore.capacity",&last,&block) && block==2048;
    Command(0x45,10,0,2);RcdPutBe32(p.Spt.Cdb+2,16);
    RcdPutBe16(p.Spt.Cdb+7,1);Capture("play.data.track",-1);
    if(!ExpectedCheck(5,0x64,0))ok=0;
    Command(0x47,10,0,2);p.Spt.Cdb[4]=2;p.Spt.Cdb[7]=3;p.Spt.Cdb[8]=75;
    Capture("play.invalid.msf",-1);if(!ExpectedCheck(5,0x24,0))ok=0;
    if(Prevent(1,"prevent.lock")){
        if(eject){
            Eject("eject.locked");
            if(!ExpectedCheck(5,0x53,2))ok=0;
            Tur("eject.locked.tur");if(!lastGood)ok=0;
        }
    }else ok=0;
    Prevent(2,"prevent.invalid");if(!ExpectedCheck(5,0x24,0))ok=0;
    unlocked=Prevent(0,"restore.unlock");
    if(!unlocked)unlocked=Prevent(0,"restore.unlock.retry");
    if(eject && ok && restored && unlocked){
        if(!Eject("eject.unlocked"))ok=0;
        else for(i=0;i<20;++i){
            Sleep(250);Tur("eject.poll");
            if(ExpectedCheck(2,0x3A,0)){empty=1;break;}
        }
        if(!empty)ok=0;
        if(empty){
            Command(0x4E,10,0,2);if(!Capture("stop.empty",-1))ok=0;
            Sleep(500);
            Command(0x4E,10,0,2);if(!Capture("stop.empty.settled",-1))ok=0;
        }
    }
    return restored && unlocked && ok;
}
/* Read current 0E ports, change one volume, check an invalid select
 * changes nothing, and restore the original settings on every path.
 * DBD removes the legacy optional block descriptor from the probe. */
static int AudioPorts(UCHAR *ports)
{
    Alloc6("audio.ports.current",0x1A,8,0x0E,20,20);
    if(!Have(20) || p.Data[0]!=19 || p.Data[3]!=0 ||
       p.Data[4]!=0x0E || p.Data[5]!=0x0E)return 0;
    memcpy(ports,p.Data+12,8);return 1;
}
static int SelectPorts(const UCHAR *ports,const char *id)
{
    Command(0x15,6,20,0);p.Spt.Cdb[1]=0x10;p.Spt.Cdb[4]=20;
    p.Data[4]=p.Data[5]=0x0E;p.Data[6]=4;p.Data[11]=75;
    memcpy(p.Data+12,ports,8);return Capture(id,20);
}
static int AudioPortTrial(void)
{
    UCHAR saved[8],changed[8],bad[8],got[8];
    int ok=1,restored;
    if(!AudioPorts(saved))return 0;
    memcpy(changed,saved,8);changed[1]=(saved[1]==127)?255:127;
    if(!SelectPorts(changed,"audio.ports.change"))ok=0;
    if(!AudioPorts(got) || memcmp(got,changed,8))ok=0;
    memcpy(bad,changed,8);bad[0]=4;bad[1]=0;
    SelectPorts(bad,"audio.ports.invalid");
    if(!ExpectedCheck(5,0x26,0))ok=0;
    if(!AudioPorts(got) || memcmp(got,changed,8))ok=0;
    restored=SelectPorts(saved,"audio.ports.restore");
    if(!restored)restored=SelectPorts(saved,"audio.ports.restore.retry");
    if(!AudioPorts(got) || memcmp(got,saved,8))restored=0;
    return ok && restored;
}
/* Use the first audio track in a valid formatted TOC. Play only a short
 * bounded range, then pause/resume/stop. Port test restores old values. */
static int AudioStatus(const char *id,unsigned msf,unsigned expected)
{
    Sub(id,msf,1,16);
    if(!Have(4)){
        printf("AUDIO_STATUS id=%s unavailable expected=%02X FAIL\n",id,expected);
        return 0;
    }
    printf("AUDIO_STATUS id=%s actual=%02X expected=%02X %s\n",
           id,(unsigned)p.Data[1],expected,p.Data[1]==expected?"PASS":"FAIL");
    return p.Data[1]==expected;
}
static int AudioSuite(void)
{
    ULONG n,i,start=0,end=0,blocks;
    UCHAR msf[4],track=0;
    int stopped,ok;
    phase="audio";
    Tur("audio.tur.first");Tur("audio.tur.second");
    Toc("audio.toc",0,0,0,4096,4096);
    if(!Have(12))return 0;
    n=2UL+RcdGetBe16(p.Data);
    if(n>lastBytes || n<20 || (n-4)%8)return 0;
    for(i=4;i+16<=n;i+=8){
        if(p.Data[i+2]>=1 && p.Data[i+2]<=99 && !(p.Data[i+1]&4)){
            start=RcdGetBe32(p.Data+i+4);end=RcdGetBe32(p.Data+i+12);
            track=p.Data[i+2];break;
        }
    }
    if(!track || end<=start || end>449849UL){puts("No bounded audio track.");return 0;}
    ok=AudioPortTrial();
    blocks=end-start;if(blocks>375)blocks=375;
    Sub("audio.before",0,1,16);
    Command(0x45,10,0,2);RcdPutBe32(p.Spt.Cdb+2,start);
    RcdPutBe16(p.Spt.Cdb+7,(USHORT)blocks);if(!Capture("audio.play10",-1))ok=0;
    if(!AudioStatus("audio.playing",0,0x11))ok=0;
    Command(0x4B,10,0,2);if(!Capture("audio.pause",-1))ok=0;
    if(!AudioStatus("audio.paused",1,0x12))ok=0;
    Sleep(200);if(!AudioStatus("audio.paused.settled",1,0x12))ok=0;
    Command(0x4B,10,0,2);p.Spt.Cdb[8]=1;if(!Capture("audio.resume",-1))ok=0;
    if(!AudioStatus("audio.resumed",0,0x11))ok=0;
    Command(0x47,10,0,2);RcdLbaToMsf(start,msf);memcpy(p.Spt.Cdb+3,msf+1,3);
    RcdLbaToMsf(start+blocks,msf);memcpy(p.Spt.Cdb+6,msf+1,3);if(!Capture("audio.playmsf",-1))ok=0;
    if(!AudioStatus("audio.msf.playing",1,0x11))ok=0;
    /* TRACK/INDEX may designate the whole track; stop immediately below. */
    Command(0x48,10,0,2);p.Spt.Cdb[4]=track;p.Spt.Cdb[5]=1;
    p.Spt.Cdb[7]=track;p.Spt.Cdb[8]=1;Capture("audio.playtrack",-1);
    Command(0x2B,10,0,2);RcdPutBe32(p.Spt.Cdb+2,start);if(!Capture("audio.seek",-1))ok=0;
    if(!AudioStatus("audio.seek.stopped",0,0x15))ok=0;
    /* Exercise STOP from active playback, not merely after SEEK. */
    Command(0x45,10,0,2);RcdPutBe32(p.Spt.Cdb+2,start);
    RcdPutBe16(p.Spt.Cdb+7,(USHORT)blocks);if(!Capture("audio.play.before.stop",-1))ok=0;
    Command(0x4E,10,0,2);stopped=Capture("audio.stop",-1);
    if(!stopped){ok=0;Command(0x1B,6,0,2);stopped=Capture("audio.stop.fallback",-1);}
    if(!AudioStatus("audio.after",0,0x15))ok=0;
    Sleep(200);if(!AudioStatus("audio.after.settled",0,0x15))ok=0;
    return stopped && ok;
}
/* Read-only native-file reference. C89 signed-long file limit on VC5:
 * intended for ordinary CD ISO images (not DVD or multi-track containers). */
static UCHAR isoReference[4096];
static int IsoCompare(FILE *f,const char *id,unsigned op,ULONG lba,ULONG blocks)
{
    ULONG bytes=blocks*2048UL,i;
    int equal;
    if(fseek(f,(long)(lba*2048UL),SEEK_SET) ||
       fread(isoReference,1,bytes,f)!=bytes){
        printf("ISO_REFERENCE read failure LBA=%lu\n",lba);return 0;
    }
    if(!ReadBlocks(id,op,lba,blocks,bytes) || !Have(bytes))return 0;
    equal=memcmp(isoReference,p.Data,bytes)==0;
    printf("ISO_COMPARE id=%s lba=%lu blocks=%lu file_hash=%08lX device_hash=%08lX %s",
           id,lba,blocks,Hash(isoReference,bytes),Hash(p.Data,bytes),equal?"PASS":"FAIL");
    if(!equal){
        for(i=0;i<bytes && isoReference[i]==p.Data[i];++i){}
        printf(" first_diff=%lu file=%02X device=%02X",i,(unsigned)isoReference[i],(unsigned)p.Data[i]);
    }
    puts("");return equal;
}
static int ModeSubpage(unsigned op)
{
    Command(op,op==0x1A?6:10,64,1);
    p.Spt.Cdb[2]=0x2A;p.Spt.Cdb[3]=1;
    if(op==0x1A)p.Spt.Cdb[4]=64;else p.Spt.Cdb[8]=64;
    Capture(op==0x1A?"mode6.subpage.invalid":"mode10.subpage.invalid",64);
    return ExpectedCheck(5,0x24,0);
}
static int ReadFailure(const char *id,unsigned op,ULONG lba,ULONG blocks,
                       ULONG bytes,unsigned asc)
{
    int ok;
    lastCheck=0;
    ReadBlocks(id,op,lba,blocks,bytes);
    ok=ExpectedCheck(5,asc,0);
    printf("READ_EXPECT id=%s sense=05/%02X/00 %s\n",id,asc,ok?"PASS":"FAIL");
    return ok;
}
static int ReadZero(const char *id,unsigned op,ULONG lba)
{
    int ok=ReadBlocks(id,op,lba,0,0) && (!knownLength || p.Spt.DataTransferLength==0);
    printf("READ_EXPECT id=%s zero %s\n",id,ok?"PASS":"FAIL");
    return ok;
}
static int HeaderProbe(unsigned msf)
{
    UCHAR expected[4];
    int ok;
    ReadHeader(msf?"iso.header.msf":"iso.header.lba",16,msf);
    if(aspiModule)ok=ExpectedCheck(5,0x20,0);
    else{
        if(msf)RcdLbaToMsf(16,expected);else RcdPutBe32(expected,16);
        ok=Have(8) && p.Data[0]==1 && !memcmp(p.Data+4,expected,4);
    }
    printf("READ_EXPECT id=iso.header.%s %s\n",msf?"msf":"lba",ok?"PASS":"FAIL");
    return ok;
}
static int ReferenceHash(FILE *f,ULONG remaining,ULONG *hash)
{
    ULONG n,h=2166136261UL;
    if(fseek(f,0,SEEK_SET))return 0;
    while(remaining){
        n=remaining>sizeof(isoReference)?sizeof(isoReference):remaining;
        if(fread(isoReference,1,n,f)!=n)return 0;
        h=HashMore(h,isoReference,n);remaining-=n;
    }
    *hash=h;return 1;
}
static int IsoVerify(const char *path)
{
    static const UCHAR defaults[8]={1,255,2,255,0,0,0,0};
    FILE *f;
    long size;
    ULONG n,h,last,block,sector;
    UCHAR ports[8];
    int ok=1;
    phase="iso.verify";
    f=fopen(path,"rb");
    if(!f){puts("ISO_REFERENCE open failed");return 0;}
    if(fseek(f,0,SEEK_END) || (size=ftell(f))<17L*2048L ||
       (size%2048L) || fseek(f,0,SEEK_SET)){
        puts("ISO_REFERENCE invalid size (requires aligned ISO below 2 GiB)");
        fclose(f);return 0;
    }
    fprintf(stderr,"Hashing local ISO file; please wait.\n");
    if(!ReferenceHash(f,(ULONG)size,&h)){puts("ISO_REFERENCE short file read");fclose(f);return 0;}
    sector=(ULONG)size/2048UL;
    if(sector>449848UL){puts("ISO_REFERENCE exceeds diagnostic MSF range");fclose(f);return 0;}
    printf("ISO_REFERENCE bytes=%lu sectors=%lu fnv1a=%08lX\n",(ULONG)size,sector,h);
    Tur("iso.tur.first");Tur("iso.tur.second");
    if(!Capacity("iso.capacity",&last,&block) || block!=2048 || last!=sector-1){
        puts("ISO_REFERENCE geometry mismatch; no tail probes");fclose(f);return 0;
    }
    if(!AudioPorts(ports) || memcmp(ports,defaults,8)){
        puts("ISO_AUDIO_DEFAULTS FAIL");ok=0;
    }else puts("ISO_AUDIO_DEFAULTS PASS");
    if(!ModeSubpage(0x1A))ok=0;
    if(!ModeSubpage(0x5A))ok=0;
    if(!IsoCompare(f,"iso.last.first",0x28,last,1))ok=0;
    if(!IsoCompare(f,"iso.pvd",0x28,16,1))ok=0;
    for(n=last-3;n<=last;++n)
        if(!IsoCompare(f,"iso.tail.read10",0x28,n,1))ok=0;
    if(!IsoCompare(f,"iso.tail.pair",0x28,last-1,2))ok=0;
    if(!IsoCompare(f,"iso.last.read12",0xA8,last,1))ok=0;
    if(!IsoCompare(f,"iso.last.msf",0xB9,last,1))ok=0;
    if(!IsoCompare(f,"iso.last.repeat",0x28,last,1))ok=0;
    if(!IsoCompare(f,"iso.tail.pair12",0xA8,last-1,2))ok=0;
    if(!IsoCompare(f,"iso.tail.pairmsf",0xB9,last-1,2))ok=0;
    if(aspiModule){
        if(!ReadFailure("iso.read6.unsupported",8,16,1,2048,0x20))ok=0;
        if(!ReadFailure("iso.readcd.unsupported",0xBE,16,1,2048,0x20))ok=0;
    }else{
        if(!IsoCompare(f,"iso.read6",8,16,1))ok=0;
        if(!IsoCompare(f,"iso.readcd",0xBE,16,1))ok=0;
    }
    if(!HeaderProbe(0))ok=0;
    if(!HeaderProbe(1))ok=0;
    if(!ReadFailure("iso.read10.end",0x28,last+1,1,2048,0x21))ok=0;
    if(!ReadFailure("iso.read10.cross",0x28,last,2,4096,0x21))ok=0;
    if(!ReadFailure("iso.read12.end",0xA8,last+1,1,2048,0x21))ok=0;
    if(!ReadFailure("iso.read12.cross",0xA8,last,2,4096,0x21))ok=0;
    if(!ReadFailure("iso.read12.overflow",0xA8,16,0xFFFFFFFFUL,2048,0x21))ok=0;
    if(!ReadFailure("iso.read10.short",0x28,16,1,1024,0x24))ok=0;
    if(!ReadFailure("iso.read12.short",0xA8,16,1,1024,0x24))ok=0;
    if(!ReadFailure("iso.msf.end",0xB9,last+1,1,2048,0x21))ok=0;
    if(!ReadFailure("iso.msf.cross",0xB9,last,2,4096,0x21))ok=0;
    if(!ReadZero("iso.read10.zero",0x28,0xFFFFFFFFUL))ok=0;
    if(!ReadZero("iso.read12.zero",0xA8,0xFFFFFFFFUL))ok=0;
    if(!ReadZero("iso.msf.zero",0xB9,16))ok=0;
    if(!IsoCompare(f,"iso.recovery",0x28,16,1))ok=0;
    fclose(f);puts(ok?"ISO_VERIFY PASS":"ISO_VERIFY FAIL");
    return ok;
}
/* Single-track MODE1/2352 CUE with INDEX 01 at zero, no gaps.
 * Use the existing clean NT08_OK.BIN fixture, not a damaged image. */
static int RawReference(FILE *f,ULONG lba)
{
    static const UCHAR sync[12]={0,255,255,255,255,255,255,255,255,255,255,0};
    return !fseek(f,(long)(lba*2352UL),SEEK_SET) &&
        fread(isoReference,1,2352,f)==2352 &&
        !memcmp(isoReference,sync,12) && isoReference[15]==1;
}
static int RawCompare(FILE *f,const char *id,unsigned op,ULONG lba,int cooked)
{
    ULONG bytes=cooked?2048UL:2352UL;
    const UCHAR *reference;
    int equal;
    if(!RawReference(f,lba)){puts("RAW_REFERENCE invalid frame");return 0;}
    reference=isoReference+(cooked?16:0);
    if(op==0xBE && !cooked){
        Command(op,12,bytes,1);p.Spt.Cdb[1]=8;
        RcdPutBe32(p.Spt.Cdb+2,lba);p.Spt.Cdb[8]=1;p.Spt.Cdb[9]=0xF8;
        Capture(id,-1);
    }else ReadBlock(id,op,lba,bytes);
    if(!Have(bytes))return 0;
    equal=!memcmp(reference,p.Data,bytes);
    printf("RAW_COMPARE id=%s lba=%lu bytes=%lu file_hash=%08lX device_hash=%08lX %s\n",
           id,lba,bytes,Hash(reference,bytes),Hash(p.Data,bytes),equal?"PASS":"FAIL");
    return equal;
}
static int RawVerify(const char *path)
{
    FILE *f;
    long size;
    ULONG extent,last,block,h,lba=rawLba;
    int ok=1,restored;
    phase="raw.verify";
    f=fopen(path,"rb");
    if(!f){puts("RAW_REFERENCE open failed");return 0;}
    if(fseek(f,0,SEEK_END) || (size=ftell(f))<17L*2352L || size%2352L){
        puts("RAW_REFERENCE requires aligned MODE1/2352 BIN below 2 GiB");fclose(f);return 0;
    }
    extent=(ULONG)size/2352UL;
    if(lba>=extent || extent>449848UL || !RawReference(f,16) ||
       memcmp(isoReference+16,"\1CD001\1",7)){
        puts("RAW_REFERENCE invalid LBA, extent or MODE1 PVD");fclose(f);return 0;
    }
    if(!ReferenceHash(f,(ULONG)size,&h)){puts("RAW_REFERENCE short file read");fclose(f);return 0;}
    printf("RAW_REFERENCE bytes=%lu sectors=%lu probe_lba=%lu fnv1a=%08lX\n",(ULONG)size,extent,lba,h);
    Tur("raw.tur.first");Tur("raw.tur.second");
    if(!Capacity("raw.capacity.initial",&last,&block) || block!=2048 || last!=extent-1 ||
       !RawCompare(f,"raw.pvd",0x28,16,1)){
        puts("RAW_REFERENCE media mismatch; no block mode change");fclose(f);return 0;
    }
    if(!RawCompare(f,"raw.cooked10",0x28,lba,1))ok=0;
    if(!RawCompare(f,"raw.cooked12",0xA8,lba,1))ok=0;
    if(!RawCompare(f,"raw.cookedmsf",0xB9,lba,1))ok=0;
    if(SelectBlock(2352,"raw.select2352")){
        if(Capacity("raw.capacity2352",&last,&block) && block==2352 && last==extent-1){
            if(!RawCompare(f,"raw.block10",0x28,lba,0))ok=0;
            if(!RawCompare(f,"raw.block12",0xA8,lba,0))ok=0;
            if(!RawCompare(f,"raw.last10",0x28,last,0))ok=0;
            if(!RawCompare(f,"raw.last12",0xA8,last,0))ok=0;
            if(!RawCompare(f,"raw.msf.stays2048",0xB9,lba,1))ok=0;
            if(!ReadFailure("raw.end",0x28,last+1,1,2352,0x21))ok=0;
            if(!ReadFailure("raw.short",0xA8,lba,1,2048,0x24))ok=0;
        }else ok=0;
    }else ok=0;
    restored=SelectBlock(2048,"raw.restore2048");
    if(!restored)restored=SelectBlock(2048,"raw.restore2048.retry");
    if(!restored || !Capacity("raw.capacity.restored",&last,&block) || block!=2048 || last!=extent-1){
        puts("RAW_RESTORE FAIL: unmount/remount before further tests");ok=0;
    }else{
        if(!RawCompare(f,"raw.cooked.restored",0x28,lba,1))ok=0;
        if(!aspiModule && !RawCompare(f,"raw.readcd.mode1",0xBE,lba,0))ok=0;
    }
    fclose(f);puts(ok?"RAW_VERIFY PASS":"RAW_VERIFY FAIL");return ok;
}
static int Prompt(const char *msg)
{
    char line[32];
    fprintf(stderr,"%s Press Enter here.\n",msg);fflush(stderr);
    return fgets(line,sizeof(line),stdin)!=NULL;
}
static void Usage(void)
{
    puts("NT08G_MMC_TEST --list-aspi | --aspi-info");
    puts("NT08G_MMC_TEST E: [--aspi A:T:L] [--baseline|--empty|--lifecycle|--stateful|--audio]");
    puts("  or E: [--aspi A:T:L] --iso-verify PATH [--wait-mount]");
    puts("  or E: [--aspi A:T:L] --raw-verify BIN --confirm-virtual [--raw-lba N] [--wait-mount]");
    puts("  [--backing-sectors N] [--raw mode1|xa1|xa2] [--raw-lba N] [--confirm-virtual] [--wait-mount] [--eject]");
    puts("--wait-mount: open empty target first; --eject: stateful locked/unlocked eject trial.");
    puts("Use only a RetroCD virtual target; stateful/audio require --confirm-virtual.");
}
int main(int argc,char **argv)
{
    char device[]="\\\\.\\E:";
    const char *addr=NULL,*mode="--baseline",*isoPath=NULL,*rawPath=NULL;
    ULONG backing=0;int i,confirm=0,ok=1,selected=0,waitMount=0,eject=0;
    if(argc==2 && !_stricmp(argv[1],"--list-aspi"))return ListAspi();
    if(argc==2 && !_stricmp(argv[1],"--aspi-info"))return AspiInfo();
    if(argc<2 || strlen(argv[1])!=2 || !isalpha((unsigned char)argv[1][0]) ||
       argv[1][1]!=':'){Usage();return 2;}
    for(i=2;i<argc;++i){
        if(!_stricmp(argv[i],"--aspi") && i+1<argc && !addr)addr=argv[++i];
        else if(!_stricmp(argv[i],"--backing-sectors") && i+1<argc && !backing){
            if(!Number(argv[++i],&backing) || !backing){Usage();return 2;}
        }else if(!_stricmp(argv[i],"--raw") && i+1<argc && !rawType){
            ++i;
            if(!_stricmp(argv[i],"mode1"))rawType=8;
            else if(!_stricmp(argv[i],"xa1"))rawType=16;
            else if(!_stricmp(argv[i],"xa2"))rawType=20;
            else{Usage();return 2;}
        }else if(!_stricmp(argv[i],"--raw-lba") && i+1<argc){
            if(!Number(argv[++i],&rawLba)){Usage();return 2;}
        }else if(!_stricmp(argv[i],"--confirm-virtual"))confirm=1;
        else if(!_stricmp(argv[i],"--wait-mount"))waitMount=1;
        else if(!_stricmp(argv[i],"--eject"))eject=1;
        else if(!selected && !_stricmp(argv[i],"--raw-verify") && i+1<argc){
            mode=argv[i];rawPath=argv[++i];selected=1;
        }
        else if(!selected && !_stricmp(argv[i],"--iso-verify") && i+1<argc){
            mode=argv[i];isoPath=argv[++i];selected=1;
        }
        else if(!selected && (!_stricmp(argv[i],"--baseline") ||
             !_stricmp(argv[i],"--empty") || !_stricmp(argv[i],"--lifecycle") ||
             !_stricmp(argv[i],"--stateful") || !_stricmp(argv[i],"--audio"))){mode=argv[i];selected=1;}
        else{Usage();return 2;}
    }
    if((rawPath || !_stricmp(mode,"--stateful") || !_stricmp(mode,"--audio")) && !confirm){Usage();return 2;}
    if((eject && _stricmp(mode,"--stateful")) ||
       (waitMount && (!_stricmp(mode,"--lifecycle") || !_stricmp(mode,"--empty")))){
        Usage();return 2;
    }
    if((GetVersion()&0x80000000UL) && !addr){puts("Win9x requires --aspi.");return 2;}
    if(addr){
        if(!Address(addr) || !OpenAspi() || !AspiSelect()){CloseAspi();return 2;}
        if(!aspiVirtualHost){
            puts("ASPI adapter identifier is not RCDPRT; refusing target.");CloseAspi();return 2;
        }
    }else{
        device[4]=(char)toupper((unsigned char)argv[1][0]);
        drive=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                          NULL,OPEN_EXISTING,0,NULL);
        if(drive==INVALID_HANDLE_VALUE){printf("Open %s failed: %lu\n",device,GetLastError());return 2;}
    }
    printf("NT08G MMC CAPTURE v4 transport=%s label=%.2s mode=%s\n",addr?"ASPI":"SPT",argv[1],mode);
    if(!Inquiry() || (!addr && (memcmp(p.Data+8,"RETROCD ",8) ||
                                 memcmp(p.Data+16,"Virtual CD-ROM",14)))){
        puts("Cannot verify RetroCD CD-ROM identity.");ok=0;
    }else if(!_stricmp(mode,"--lifecycle")){
        phase="before";Tur("tur.before");Sense("sense.before",18);
        if(Prompt("Mount or replace the virtual image from another console.")){
            phase="mounted";Baseline(backing,0);
            if(Prompt("Unmount the virtual image from another console.")){
                phase="unmounted";Baseline(0,1);
            }else ok=0;
        }else ok=0;
    }else if(waitMount && !Prompt("Mount the virtual image from another console."))ok=0;
    else if(!_stricmp(mode,"--stateful"))ok=Stateful(eject);
    else if(!_stricmp(mode,"--audio"))ok=AudioSuite();
    else if(isoPath)ok=IsoVerify(isoPath);
    else if(rawPath)ok=RawVerify(rawPath);
    else Baseline(backing,!_stricmp(mode,"--empty"));
    if(drive!=INVALID_HANDLE_VALUE)CloseHandle(drive);
    CloseAspi();
    printf("SUMMARY records=%u good=%u check=%u other=%u\n",records,good,checks,other);
    puts(ok?"NT08G MMC CAPTURE COMPLETE (not parity PASS)":"NT08G MMC CAPTURE INCOMPLETE");
    return ok?0:1;
}
