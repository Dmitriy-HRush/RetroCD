#ifndef RCD_MMC_CD_SPEED_H
#define RCD_MMC_CD_SPEED_H

/* Shared MMC SET CD SPEED state.  The selected read speed is reported by
 * MODE SENSE page 2Ah but does not alter the DPM spindle phase model. */
static USHORT
RcdMmcCurrentReadSpeedKbps(ULONG selectedKbps,ULONG maximumKbps)
{
    if(selectedKbps==0 || selectedKbps>maximumKbps)
        selectedKbps=maximumKbps;
    return (USHORT)selectedKbps;
}

static int
RcdMmcSetCdSpeed(const UCHAR *cdb,ULONG cdbLength,ULONG *selectedKbps)
{
    ULONG speed;
    if(!cdb || !selectedKbps || cdbLength<12 || cdb[0]!=0xBB)
        return 0;
    speed=((ULONG)cdb[2]<<8)|cdb[3];
    *selectedKbps=speed==0xFFFFUL?0UL:speed;
    return 1;
}
#endif
