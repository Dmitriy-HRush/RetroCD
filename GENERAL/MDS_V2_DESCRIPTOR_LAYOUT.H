#ifndef RCDMDS_V2_LAYOUT_H
#define RCDMDS_V2_LAYOUT_H
#include "../FORMATS/MDX/BYTES.H"

/* Portable, bounded layout reader for the DECRYPTED Alcohol MDS v2
 * descriptor.  No file I/O, Win32 API or game/protection signatures.
 * File resolution and packet construction remain in RCDMDS.C. */
#define RCD_MDS_V2_MAX_TRACKS 99UL

typedef struct _RCD_MDS_V2_TRACK {
    RCD_MDX_U32 Number;
    RCD_MDX_U32 ModeCode;
    RCD_MDX_U32 SectorBytes;
    RCD_MDX_U32 DataOffset;
    RCD_MDX_U32 StoredLba;
    RCD_MDX_U32 Index01Lba;
    RCD_MDX_U32 SectorCount;
    RCD_MDX_U32 NameOffset;
} RCD_MDS_V2_TRACK;

typedef struct _RCD_MDS_V2_LAYOUT {
    RCD_MDX_U32 TrackCount;
    RCD_MDX_U32 LeadOutLba;
    RCD_MDS_V2_TRACK Tracks[RCD_MDS_V2_MAX_TRACKS];
} RCD_MDS_V2_LAYOUT;

static int RcdMdsV2Msf(const RCD_MDX_U8 *p, RCD_MDX_U32 *lba)
{
    RCD_MDX_U32 frames;
    if (p[0]>99U || p[1]>=60U || p[2]>=75U) return 0;
    frames=((RCD_MDX_U32)p[0]*60UL+p[1])*75UL+p[2];
    if (frames<150UL) return 0;
    *lba=frames-150UL;
    return 1;
}

static int RcdMdsV2LayoutParse(const RCD_MDX_U8 *desc,
                               RCD_MDX_U32 bytes,
                               RCD_MDS_V2_LAYOUT *out)
{
    RCD_MDX_U32 session,table,records,i,first,leadOut;
    RCD_MDX_U32 prevEnd=0,prevFileEnd=0;
    const RCD_MDX_U8 *record;
    if (!desc || !out || bytes<0x80UL ||
        RcdMdxLe16(desc+0x14)!=1UL) return 0;
    session=RcdMdxLe32(desc+0x50);
    if (session>bytes || bytes-session<24UL) return 0;
    records=desc[session+10];
    table=RcdMdxLe32(desc+session+0x14);
    if (records<4UL || records>RCD_MDS_V2_MAX_TRACKS+3UL ||
        table>bytes || records>(bytes-table)/80UL) return 0;
    first=records-3UL;
    if (!RcdMdsV2Msf(desc+table+2UL*80UL+9UL,&leadOut))
        return 0;
    out->TrackCount=first;
    out->LeadOutLba=leadOut;
    for (i=0;i<first;i++) {
        RCD_MDS_V2_TRACK *t=&out->Tracks[i];
        RCD_MDX_U32 footer,storage,index01,count,stride,offset;
        record=desc+table+(i+3UL)*80UL;
        footer=RcdMdxLe32(record+0x34);
        storage=RcdMdxLe32(record+0x38);
        stride=RcdMdxLe16(record+0x10);
        offset=RcdMdxLe32(record+0x28);
        if (footer>bytes || bytes-footer<0x20UL ||
            RcdMdxLe32(record+0x2C)!=0UL ||
            (record[0]!=0x02 && record[0]!=0xE9) ||
            record[4]!=i+1UL ||
            (record[0]==0x02 && stride==2144UL && record[1]!=8U) ||
            (record[0]==0xE9 && stride==2448UL && record[1]!=8U) ||
            (record[1]!=0U &&
             !(record[0]==0x02 && stride==2144UL && record[1]==8U) &&
             !(record[0]==0xE9 && stride==2448UL && record[1]==8U)) ||
            RcdMdxLe32(record+0x30)!=1UL ||
            RcdMdxLe32(record+0x3C)!=0UL ||
            (stride!=2048UL && stride!=2352UL && stride!=2144UL &&
             stride!=2448UL) ||
            (record[0]==0xE9 && stride!=2352UL && stride!=2448UL) ||
            !RcdMdsV2Msf(record+9,&index01)) return 0;
        count=RcdMdxLe32(desc+footer+0x10);
        if (count<1UL || storage>=leadOut ||
            count>leadOut-storage || index01<storage ||
            index01>=storage+count ||
            (i==0 && storage!=0UL) ||
            (i!=0 && storage!=prevEnd) ||
            count>(0xFFFFFFFFUL-offset)/stride ||
            (i!=0 && offset<prevFileEnd) ||
            desc[footer+4]!=0 ||
            RcdMdxLe32(desc+footer+0x0C)!=0UL ||
            RcdMdxLe32(desc+footer+0x18)!=0UL) return 0;
        t->Number=i+1UL;
        t->ModeCode=record[0];
        t->SectorBytes=stride;
        t->DataOffset=offset;
        t->StoredLba=storage;
        t->Index01Lba=index01;
        t->SectorCount=count;
        t->NameOffset=RcdMdxLe32(desc+footer);
        if (t->NameOffset>=bytes ||
            (bytes-t->NameOffset)<4UL) return 0;
        prevEnd=storage+count;
        prevFileEnd=offset+count*stride;
    }
    if (prevEnd!=leadOut) return 0;
    return 1;
}

#endif
