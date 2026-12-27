/* NT06e fixed buffered mapped-image ABI; no pointers. ISO ABI2 unchanged.
 * Fixed on wire; only active path prefix retained in resident pool. */
#ifndef RCD_NT06_CUE_CONTROL_H
#define RCD_NT06_CUE_CONTROL_H
#include "../DRIVER/CONTROL_ABI.H"
#include "MULTI_CUE.H"
#define RCD06_CUE_ABI 7UL
#include "../../FORMATS/MDS/ERROR_MAP.H"
#include "../../GENERAL/DPM_PROFILE_VALID.H"
#include "../../SECTOR/SUBCHANNEL.H"
#define RCD06_CUE_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN,0x802,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
typedef struct _RCD06_CUE_REQUEST {
    ULONG Abi,TotalBytes;
    RCD06_MULTI_GEOMETRY Geometry;
    WCHAR DescriptorPath[RCD04_PATH_CHARS];
    WCHAR BackingPath[RCD_DISC_MAP_MAX_FILES][RCD04_PATH_CHARS];
} RCD06_CUE_REQUEST;
typedef char RCD06_CUE_REQUEST_59152[(sizeof(RCD06_CUE_REQUEST)==59152)?1:-1];
#define RCD06_CUE_USED_BYTES(n) (sizeof(RCD06_CUE_REQUEST)- \
    (RCD_DISC_MAP_MAX_FILES-(n))*RCD04_PATH_CHARS*sizeof(WCHAR))

/* Format-specific suffix after the unchanged 59152-byte base.
 * TotalBytes in the base still describes the base; IOCTL length describes
 * the complete request. Audio-map replies intentionally contain base only. */
typedef struct _RCD06_CCD_META {
    WCHAR SubPath[RCD04_PATH_CHARS];
    ULONG SubBytes,IndexCount;
} RCD06_CCD_META;
#define RCD06_CCD_META_BYTES(n) (sizeof(RCD06_CCD_META)+(n)*sizeof(RCD_DISC_CCD_INDEX))
#define RCD06_CCD_WIRE_MAX (sizeof(RCD06_CUE_REQUEST)+RCD06_CCD_META_BYTES(RCD_CCD_MAX_INDEX_RECORDS))
/* For MDS preserve the original RMAP variant as well as an optional
 * authoritative sorted read-error list. No pointers on wire. */
typedef struct _RCD06_MDS_META {
    ULONG SourceVersion,ErrorCount;
    /* ErrorCount ULONG LBAs, or one RCD_DPM_PROFILE and its samples, follow. */
} RCD06_MDS_META;
#define RCD06_MDS_META_BYTES(n) (sizeof(RCD06_MDS_META)+(n)*sizeof(ULONG))
#define RCD06_MDS_DPM_MAX_BYTES (sizeof(RCD_DPM_PROFILE)+RCD_MDS_DPM_MAX_ENTRIES*sizeof(ULONG))
#define RCD06_MDS_ERROR_MAX_BYTES (RCD_MDS_MAX_ERROR_LBAS*sizeof(ULONG))
#define RCD06_MDS_WIRE_MAX (sizeof(RCD06_CUE_REQUEST)+sizeof(RCD06_MDS_META)+ \
    ((RCD06_MDS_ERROR_MAX_BYTES>RCD06_MDS_DPM_MAX_BYTES)?RCD06_MDS_ERROR_MAX_BYTES:RCD06_MDS_DPM_MAX_BYTES))
/* Call only after Rcd06MdsMetaValid: the suffix is bounded and owned. */
static ULONG Rcd06MdsStoredBytes(const RCD06_MDS_META *m)
{
    const RCD_DPM_PROFILE *dpm;
    if(RCD_DISC_HAS_DPM(m->SourceVersion)){
        dpm=(const RCD_DPM_PROFILE*)(m+1);
        return sizeof(*m)+sizeof(*dpm)+dpm->EntryCount*sizeof(ULONG);
    }
    return RCD06_MDS_META_BYTES(m->ErrorCount);
}
#define RCD06_CUE_WIRE_MAX ((RCD06_CCD_WIRE_MAX>RCD06_MDS_WIRE_MAX)?RCD06_CCD_WIRE_MAX:RCD06_MDS_WIRE_MAX)
static int Rcd06MdsMetaValid(const RCD06_MULTI_GEOMETRY *g,
                             const RCD06_MDS_META *m,ULONG bytes)
{
    ULONG v;
    if(!g || !m || bytes<sizeof(*m) || m->ErrorCount>RCD_MDS_MAX_ERROR_LBAS ||
       bytes>RCD06_MDS_WIRE_MAX-sizeof(RCD06_CUE_REQUEST))return 0;
    v=m->SourceVersion;
    if(g->Layout==RCD06_LAYOUT_MDS_REL){
        if(v!=RCD_DISC_MAP_VERSION && v!=RCD_DISC_MAP_VERSION_MDS_ERR &&
           v!=RCD_DISC_MAP_VERSION_MDS_DPM)return 0;
    }else if(g->Layout==RCD06_LAYOUT_MDS_ABS){
        if(!RCD_DISC_IS_MDS_V2(v))return 0;
        if(!RCD_DISC_IS_MDS_V2_MULTI(v) &&
           (g->TrackCount!=1 || g->FileCount!=1 ||
            g->Tracks[0].Mode!=RCD_TRACK_MODE_MODE1_2048 ||
            g->Tracks[0].SectorSize!=2144UL ||
            g->Offsets[0].Index1ByteLow || g->Offsets[0].Index1ByteHigh ||
            g->Files[0].FrameCount!=g->LeadOutLba ||
            g->Files[0].FileBytes%2144UL))return 0;
    }else return 0;
    if(RCD_DISC_HAS_DPM(v))
        return !m->ErrorCount && bytes>=sizeof(*m)+sizeof(RCD_DPM_PROFILE) &&
            RcdDpmProfileValid((PRCD_DPM_PROFILE)(m+1),bytes-sizeof(*m),g->LeadOutLba);
    if(bytes!=RCD06_MDS_META_BYTES(m->ErrorCount))return 0;
    if(v==RCD_DISC_MAP_VERSION_MDS_ERR)
        return RcdMdsErrorListValid((const ULONG*)(m+1),m->ErrorCount,g->LeadOutLba);
    return m->ErrorCount==0;
}
static int Rcd06CueRequestValid(const RCD06_CUE_REQUEST *q)
{
    ULONG i,j;
    if(!q || q->Abi!=RCD06_CUE_ABI || q->TotalBytes!=sizeof(*q) ||
       !q->DescriptorPath[0] || q->DescriptorPath[RCD04_PATH_CHARS-1] ||
       !Rcd06MultiValid(&q->Geometry,18,RCD04_MAX_SECTORS))return 0;
    for(i=0;i<q->Geometry.FileCount;++i){
        if(!q->BackingPath[i][0] || q->BackingPath[i][RCD04_PATH_CHARS-1])
            return 0;
        /* NRG is one physical file, with one map entry per stride.
         * All entries must identify the descriptor/container itself. */
        if(q->Geometry.Layout==RCD06_LAYOUT_NRG_ABS){
            for(j=0;j<RCD04_PATH_CHARS;++j){
                if(q->BackingPath[i][j]!=q->DescriptorPath[j])return 0;
                if(!q->DescriptorPath[j])break;
            }
        }
    }
    return 1;
}
static int Rcd06CueWireValid(const RCD06_CUE_REQUEST *q,ULONG bytes)
{
    const RCD06_CCD_META *m;
    const RCD_DISC_CCD_INDEX *index;
    if(!q || bytes<sizeof(*q) || !Rcd06CueRequestValid(q))return 0;
    if(q->Geometry.Layout==RCD06_LAYOUT_MDS_REL || q->Geometry.Layout==RCD06_LAYOUT_MDS_ABS)
        return Rcd06MdsMetaValid(&q->Geometry,(const RCD06_MDS_META*)(q+1),
                                  bytes-sizeof(*q));
    if(q->Geometry.Layout!=RCD06_LAYOUT_CCD)return bytes==sizeof(*q);
    if(bytes<sizeof(*q)+sizeof(*m) || bytes>RCD06_CCD_WIRE_MAX)return 0;
    m=(const RCD06_CCD_META*)(q+1);
    if(m->IndexCount>RCD_CCD_MAX_INDEX_RECORDS ||
       bytes!=sizeof(*q)+RCD06_CCD_META_BYTES(m->IndexCount) ||
       m->SubPath[RCD04_PATH_CHARS-1] ||
       (m->SubPath[0] ? m->SubBytes!=q->Geometry.LeadOutLba*96UL : m->SubBytes!=0))
        return 0;
    index=(const RCD_DISC_CCD_INDEX*)(m+1);
    return RcdCcdIndexRecordsValid(index,m->IndexCount,
                      q->Geometry.TrackCount,q->Geometry.LeadOutLba);
}
#endif
