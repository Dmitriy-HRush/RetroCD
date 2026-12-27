/* Portable C89 checks for the shared NT08f policy and SET CD SPEED core. */
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
typedef unsigned char UCHAR;
typedef unsigned char BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned long ULONG;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
typedef struct _RCD_UNIT_STATE {
    int DpmEnabled;
    ULONG SectorCount;
    ULONG DpmReadLastEndLba,DpmReadLinearStreak;
    int DpmReadSeen;
} RCD_UNIT_STATE,*PRCD_UNIT_STATE;
#include "../../../GENERAL/CD_SPEED.H"
#include "../../../GENERAL/DPM_PHASE_CORE.H"
#include "../../../GENERAL/DPM_READ_POLICY.H"
#include "DPM_STATS.H"
static void Speed(void)
{
    UCHAR cdb[12];ULONG selected=0;
    memset(cdb,0,sizeof(cdb));cdb[0]=0xBB;cdb[2]=0x05;cdb[3]=0x83;
    assert(RcdMmcSetCdSpeed(cdb,12,&selected) && selected==1411UL);
    assert(RcdMmcCurrentReadSpeedKbps(selected,2880UL)==1411U);
    cdb[2]=cdb[3]=0xFF;
    assert(RcdMmcSetCdSpeed(cdb,12,&selected) && selected==0);
    assert(RcdMmcCurrentReadSpeedKbps(selected,2880UL)==2880U);
    assert(!RcdMmcSetCdSpeed(cdb,10,&selected));
}
static void Policy(void)
{
    RCD_UNIT_STATE u;ULONG i;
    memset(&u,0,sizeof(u));u.DpmEnabled=1;u.SectorCount=1000;
    for(i=0;i<4;++i)assert(RcdDpmReadNeedsTiming(&u,100+i,1));
    assert(!RcdDpmReadNeedsTiming(&u,104,1));
    assert(!RcdDpmReadNeedsTiming(&u,105,1));
    assert(RcdDpmReadNeedsTiming(&u,77,1));
    assert(!RcdDpmReadNeedsTiming(&u,200,2));
    u.DpmEnabled=0;assert(!RcdDpmReadNeedsTiming(&u,1,1));
}
static void Phase(void)
{
    ULONG wait;
    assert(RcdDpmReadyRemainingTicks(100,100)==RCD_DPM_READY_TICKS);
    assert(RcdDpmReadyRemainingTicks(131,100)==0);
    wait=RcdDpmPhaseWaitTicks(100,0,100,100,0,0);
    assert(wait==RCD_DPM_TICKS_PER_TURN);
    assert(wait<=2UL*RCD_DPM_TICKS_PER_TURN);
}
static void RealStats(void)
{
    DPM_STATS s,t;
    ULONG i,seed=0x524344UL,seed2=seed,lba,prev=0;
    UCHAR data[2]={1,2};
    StatsInit(&s);StatsInit(&t);
    StatsAdd(&s,10.0,data,2);StatsAdd(&s,20.0,data,2);
    StatsAdd(&t,20.0,data,2);StatsAdd(&t,10.0,data,2);
    assert(s.n==2 && s.min==10 && s.max==20 && s.mean==15 && StatsSd(&s)==5);
    assert(s.hash==t.hash);
    data[1]=3;StatsAdd(&t,10,data,2);assert(s.hash!=t.hash);
    for(i=0;i<200;++i){
        lba=RandomLba(32,32,i,&seed);
        assert(lba>=32 && lba<64 && (!i || (lba!=prev && lba!=prev+1)));
        assert(lba==RandomLba(32,32,i,&seed2));prev=lba;
    }
    assert(ResetLatencyOk(2,5,45));
    assert(!ResetLatencyOk(2,42,45));
    assert(!ResetLatencyOk(40,42,45));
}
int main(void)
{
    Speed();Policy();Phase();
    RealStats();puts("NT08F CORE 4/4 PASS");return 0;
}
