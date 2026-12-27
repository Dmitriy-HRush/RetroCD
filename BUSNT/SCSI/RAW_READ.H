/* NT08a.2: explicitly typed full main-channel DATA reads. */
#ifndef RCD08_RAW_READ_H
#define RCD08_RAW_READ_H
#include "../../SECTOR/XA_HEADER.H"
#define RCD08_RAW_MODE1_BYTES 2352UL
#define RCD08_RAW_TYPE_MODE1 8U
#define RCD08_RAW_TYPE_XA1 16U
#define RCD08_RAW_TYPE_XA2 20U
static unsigned int Rcd08RawCdbType(const unsigned char *c,unsigned long len)
{
    if(!c || len<12 || c[0]!=0xBE || c[9]!=0xF8 || c[10]!=0)return 0;
    return c[1]==8U || c[1]==16U || c[1]==20U ? c[1]:0;
}
static int Rcd08RawMode1Cdb(const unsigned char *c,unsigned long len)
{
    return Rcd08RawCdbType(c,len)==RCD08_RAW_TYPE_MODE1;
}
static unsigned long Rcd08RawMode1Blocks(const unsigned char *c)
{
    return ((unsigned long)c[6]<<16)|((unsigned long)c[7]<<8)|c[8];
}
static unsigned int Rcd08RawSectorType(const unsigned char *raw)
{
    unsigned int i;
    int form;
    if(raw[0] || raw[11])return 0;
    for(i=1;i<11;++i)if(raw[i]!=0xFF)return 0;
    if(raw[15]==1)return RCD08_RAW_TYPE_MODE1;
    form=RcdXaHeaderForm(raw);
    return form==1?RCD08_RAW_TYPE_XA1:form==2?RCD08_RAW_TYPE_XA2:0;
}
#endif
