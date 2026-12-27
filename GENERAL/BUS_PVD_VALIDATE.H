/* Shared ISO9660 PVD identification, sector-count parsing and plain
 * ISO backing extent policy.  Mapped formats retain their own geometry. */
#ifndef RCD_GENERAL_BUS_PVD_VALIDATE_H
#define RCD_GENERAL_BUS_PVD_VALIDATE_H

static BOOLEAN
RcdPvdPrimaryIdValid(const UCHAR *Pvd)
{
    return Pvd[0] == 1 && Pvd[1] == 'C' && Pvd[2] == 'D' &&
           Pvd[3] == '0' && Pvd[4] == '0' && Pvd[5] == '1';
}

static ULONG
RcdPvdVolumeSectors(const UCHAR *Pvd)
{
    return *((const ULONG *)(Pvd + 80));
}

static BOOLEAN
RcdPvdMinimumVolumeValid(ULONG Sectors)
{
    return Sectors >= 17;
}

/* For plain ISO only. PVD describes the filesystem, not the disc.
 * Preserve the Win9x Quake3 exception: up to two missing complete
 * sectors, but never accept a partially missing final sector.
 * A trailing partial sector beyond the declared volume is not readable.
 * Callers retain their own format validation (NT map size/MSF limit).
 * Division rather than PVD * 2048 prevents 32-bit overflow.
 * On failure leave the output untouched. */
static BOOLEAN
RcdIsoPvdExtent(ULONG PvdSectors, ULONG BackingBytes, PULONG Extent)
{
    ULONG complete = BackingBytes >> 11;
    if (!Extent || !RcdPvdMinimumVolumeValid(PvdSectors) ||
        !RcdPvdMinimumVolumeValid(complete))
        return FALSE;
    if (PvdSectors > complete &&
        (PvdSectors - complete > 2 || (BackingBytes & 2047UL)))
        return FALSE;
    *Extent = complete;
    return TRUE;
}

#endif /* RCD_GENERAL_BUS_PVD_VALIDATE_H */
