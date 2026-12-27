/* NT08a.2: use existing validated relative/absolute DATA spans. */
#ifndef RCD08_RAW_MAP_H
#define RCD08_RAW_MAP_H
#include "../FORMATS/MULTI_CUE.H"
#include "RAW_READ.H"
static int Rcd08RawSpanMode(const RCD06_MULTI_GEOMETRY *g,
                    unsigned long lba,unsigned int type,unsigned long *off,
                    unsigned long *available,unsigned long *stride,
                    unsigned long *fi,unsigned long *modeOut)
{
    unsigned long mode;
    if(!g || !modeOut || !Rcd06MultiDataSpan(g,lba,off,available,stride,&mode,fi) ||
       (*stride!=2352UL && *stride!=2448UL))return 0;
    *modeOut=mode;
    /* Untyped block mode: original DATA main channel, not typed READ CD. */
    if(!type)return mode==RCD_TRACK_MODE_MODE1_2352 || mode==RCD_TRACK_MODE_MODE2_2352;
    if(type==RCD08_RAW_TYPE_MODE1)return mode==RCD_TRACK_MODE_MODE1_2352;
    return (type==RCD08_RAW_TYPE_XA1 || type==RCD08_RAW_TYPE_XA2) &&
           mode==RCD_TRACK_MODE_MODE2_2352;
}
static int Rcd08RawSpan(const RCD06_MULTI_GEOMETRY *g,
                    unsigned long lba,unsigned int type,unsigned long *off,
                    unsigned long *available,unsigned long *stride,
                    unsigned long *fi)
{
    unsigned long mode;
    return Rcd08RawSpanMode(g,lba,type,off,available,stride,fi,&mode);
}
/* Check the entire exposed DATA extent in track-sized spans, not per sector. */
static int Rcd08RawBlockAvailable(const RCD06_MULTI_GEOMETRY *g,unsigned long count)
{
    unsigned long lba=0,off,available,stride,fi;
    if(!g || !count || count>g->LeadOutLba)return 0;
    while(lba<count){
        if(!Rcd08RawSpan(g,lba,0,&off,&available,&stride,&fi) || !available)
            return 0;
        if(available>=count-lba)return 1;
        lba+=available;
    }
    return 1;
}
static int Rcd08RawMode1Span(const RCD06_MULTI_GEOMETRY *g,
                    unsigned long lba,unsigned long *off,
                    unsigned long *available,unsigned long *fi)
{
    unsigned long stride;
    return Rcd08RawSpan(g,lba,RCD08_RAW_TYPE_MODE1,off,available,&stride,fi);
}
#endif
