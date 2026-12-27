#ifndef RCD_MDX_MULTI_METADATA_H
#define RCD_MDX_MULTI_METADATA_H
/* Single extra-block list in the decoded mixed-mode descriptor. A valid
 * type-2 error map is not DPM. Keep DPM validation unchanged for all
 * other cases, including malformed/unknown metadata. User-mode only. */
#include "MULTITRACK.H"
#include "DPM_DESCRIPTOR.H"

static int RcdMdxMultiMetadata(const RCD_MDX_U8 *desc,RCD_MDX_U32 bytes,
                        const RCD_MDX_MULTI_DISC *disc,
                        RCD_MDX_U32 *errorOffset,RCD_MDX_U32 *errorCount,
                        RCD_MDX_DPM_VIEW *dpm,int *dpmStatus)
{
    int rc;
    *errorOffset=0;*errorCount=0;*dpmStatus=0;
    memset(dpm,0,sizeof(*dpm));
    rc=RcdMdxMultiErrorMap(desc,bytes,disc,errorOffset,errorCount);
    if(rc!=RCD_MDX_OK)return rc;
    if(!*errorCount)
        *dpmStatus=RcdMdxDpmExtract(desc,bytes,disc->LeadOutLba,dpm);
    return RCD_MDX_OK;
}
#endif
