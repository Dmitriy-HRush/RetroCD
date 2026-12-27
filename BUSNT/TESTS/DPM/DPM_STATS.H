#ifndef NT08F_DPM_STATS_H
#define NT08F_DPM_STATS_H
/* C89 statistics and deterministic patterns, shared with the host self-test.
 * ULONG is 32 bits on Win32; explicitly mask the generator on LP64 hosts. */
typedef struct _DPM_STATS {
    ULONG n,hash;
    double mean,m2,min,max;
} DPM_STATS;
static void StatsInit(DPM_STATS *s)
{
    memset(s,0,sizeof(*s));s->hash=2166136261UL;
}
static void StatsAdd(DPM_STATS *s,double ms,const UCHAR *data,ULONG bytes)
{
    double delta;
    ULONG i;
    if(!s->n || ms<s->min)s->min=ms;
    if(!s->n || ms>s->max)s->max=ms;
    ++s->n;delta=ms-s->mean;s->mean+=delta/s->n;
    s->m2+=delta*(ms-s->mean);
    for(i=0;i<bytes;++i)s->hash=((s->hash^data[i])*16777619UL)&0xFFFFFFFFUL;
}
static double StatsSd(const DPM_STATS *s)
{
    return s->n?sqrt(s->m2>0?s->m2/s->n:0):0;
}
static ULONG NextRandom(ULONG *seed)
{
    *seed=(*seed*1664525UL+1013904223UL)&0xFFFFFFFFUL;
    return *seed;
}
/* Alternate distant quarters; no successive adjacent LBAs. */
static ULONG RandomLba(ULONG start,ULONG count,ULONG index,ULONG *seed)
{
    ULONG off=(NextRandom(seed)>>8)%(count/4);
    return start+(index&1?count-count/4:0)+off;
}
static int ResetLatencyOk(double before,double after,double dpm)
{
    double tolerance=before*0.5;
    if(tolerance<10.0)tolerance=10.0;
    return after<=before+tolerance && after+10.0<=dpm;
}
#endif
