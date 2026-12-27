/* Diagnostic CDB builder, no transport or driver dependencies.
 * Keep range/field encoding independent of the host buffer length so
 * the caller can deliberately test a short buffer or rejected range. */
#ifndef RCD_MMC_READ_PROBE_H
#define RCD_MMC_READ_PROBE_H
#include "../../../GENERAL/SCSI_BYTES.H"
static unsigned RcdMmcReadProbe(UCHAR *c,unsigned op,ULONG lba,ULONG blocks)
{
    UCHAR msf[4];
    unsigned i,len;
    switch(op){
    case 8:
        if(lba>0x1FFFFFUL || !blocks || blocks>256)return 0;
        len=6;break;
    case 0x28:
        if(blocks>0xFFFFUL)return 0;
        len=10;break;
    case 0xA8:len=12;break;
    case 0xBE:
        if(blocks>0xFFFFFFUL)return 0;
        len=12;break;
    case 0xB9:
        if(lba>449849UL || blocks>449849UL-lba)return 0;
        len=12;break;
    default:return 0;
    }
    for(i=0;i<16;++i)c[i]=0;
    c[0]=(UCHAR)op;
    if(op==8){
        c[1]=(UCHAR)(lba>>16);RcdPutBe16(c+2,(USHORT)lba);
        c[4]=(UCHAR)blocks;
    }else if(op==0xB9){
        RcdLbaToMsf(lba,msf);c[3]=msf[1];c[4]=msf[2];c[5]=msf[3];
        RcdLbaToMsf(lba+blocks,msf);c[6]=msf[1];c[7]=msf[2];c[8]=msf[3];c[9]=0x10;
    }else{
        RcdPutBe32(c+2,lba);
        if(op==0x28)RcdPutBe16(c+7,(USHORT)blocks);
        else if(op==0xA8)RcdPutBe32(c+6,blocks);
        else{c[6]=(UCHAR)(blocks>>16);c[7]=(UCHAR)(blocks>>8);c[8]=(UCHAR)blocks;c[9]=0x10;}
    }
    return len;
}
#endif
