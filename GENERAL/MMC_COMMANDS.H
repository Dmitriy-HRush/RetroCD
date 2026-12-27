/* NT08g.3 common CDB and sense policy; transport and media generation
 * consumption remain in the platform adapter. */
#ifndef RCD_MMC_COMMANDS_H
#define RCD_MMC_COMMANDS_H
#include "SCSI_BYTES.H"
#include "AUDIO_MESSAGE_CORE.H"

#define RCD_MMC_NO_MEDIA 0x3A
#define RCD_MMC_MEDIA_CHANGED 0x28
#define RCD_MMC_BAD_FIELD 0x24
#define RCD_MMC_ILLEGAL_OPCODE 0x20
#define RCD_MMC_ILLEGAL_TRACK 0x64

/* The adapter decides when UA may be consumed. Common priority and
 * sense values apply once it has decided to check media readiness. */
static UCHAR RcdMmcMediaAsc(int changed,int present)
{
    return changed?RCD_MMC_MEDIA_CHANGED:present?0:RCD_MMC_NO_MEDIA;
}

/* 0 = valid range, 1 = zero-block PLAY10 no-op, otherwise ASC. */
static unsigned int RcdMmcPlayRange(const UCHAR *c,ULONG len,
                                     ULONG *start,ULONG *end)
{
    ULONG a,b;
    if(len<10)return RCD_MMC_BAD_FIELD;
    if(c[0]==0x45){
        b=RcdGetBe16(c+7);
        if(!b)return 1;
        a=RcdGetBe32(c+2);
        if(a>0xFFFFFFFFUL-b)return RCD_MMC_BAD_FIELD;
        b+=a;
    }else if(c[0]==0x47){
        if(!RcdAudioMsfToLba(c,3,&a) || !RcdAudioMsfToLba(c,6,&b) || a>=b)
            return RCD_MMC_BAD_FIELD;
    }else return RCD_MMC_ILLEGAL_OPCODE;
    *start=a;*end=b;
    return 0;
}
/* These commands do not dereference the retiring image or its map. */
static int RcdMmcDuringMediaUpdate(UCHAR op)
{
    return op==0x12 || op==0x03 || op==0x4E;
}
/* Only subpage zero is implemented by either backend. */
static int RcdMmcModeCdbValid(const UCHAR *c, ULONG len)
{
    if(len<6)return 0;
    if(c[0]!=0x1A && (c[0]!=0x5A || len<10))return 0;
    return c[3]==0;
}
/* Only supported, media-dependent NT commands see the generation gate.
 * Unsupported opcodes must not become NOT READY just because empty. */
static int RcdMmcNtNeedsMedia(UCHAR op)
{
    switch(op){
    case 0x00:case 0x08:case 0x0A:case 0x15:case 0x25:
    case 0x28:case 0x2A:case 0x2B:case 0x42:case 0x43:case 0x44:
    case 0x45:case 0x47:case 0x48:case 0x4B:case 0xA8:case 0xAA:
    case 0xB9:case 0xBB:case 0xBE:return 1;
    default:return 0;
    }
}
#endif
