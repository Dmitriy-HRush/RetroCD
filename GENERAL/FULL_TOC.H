#ifndef RCD_FULL_TOC_CORE_H
#define RCD_FULL_TOC_CORE_H

/* One-session Full TOC encoder, generalized from the existing CCD encoder.
 * Input track starts are normalized INDEX01 LBAs.
 * No SRB, WDM, file I/O, or format-specific transport code is involved.
 * Output is MMC Full TOC: 4-byte header and 11-byte descriptors for
 * A0, A1, A2 and each track in ascending order. */

#include "RCDDISC.H"

#define RCD_FULL_TOC_DESCRIPTOR_BYTES 11UL
#define RCD_FULL_TOC_MAX_MSF_LBA     449849UL

static unsigned long
RcdFullTocRequired(unsigned long TrackCount)
{
    if (TrackCount == 0 || TrackCount > RCD_DISC_MAP_MAX_TRACKS)
        return 0;
    return 4UL + (TrackCount + 3UL) * RCD_FULL_TOC_DESCRIPTOR_BYTES;
}

static int
RcdFullTocMsf(unsigned long Lba, unsigned char *Out)
{
    unsigned long frames, minutes, seconds;
    if (Out == 0 || Lba > RCD_FULL_TOC_MAX_MSF_LBA)
        return 0;
    frames = Lba + 150UL;
    minutes = frames / 4500UL;
    frames %= 4500UL;
    seconds = frames / 75UL;
    Out[0] = (unsigned char)minutes;
    Out[1] = (unsigned char)seconds;
    Out[2] = (unsigned char)(frames % 75UL);
    return 1;
}

/* Return encoded bytes on success, zero on inconsistent track map.
 * A0/A1/A2 use the lead data/audio control of the first track;
 * actual track descriptors retain their own data/audio control. */
static unsigned long
RcdFullTocEncode(const RCD_DISC_TRACK_DESC *Tracks,
                    unsigned long TrackCount,
                    unsigned long LeadOutLba,
                    unsigned char *Out,
                    unsigned long Capacity)
{
    unsigned long bytes, i, off;
    unsigned char control;

    bytes = RcdFullTocRequired(TrackCount);
    if (bytes == 0 || Tracks == 0 || Out == 0 || Capacity < bytes ||
        LeadOutLba == 0 || LeadOutLba > RCD_FULL_TOC_MAX_MSF_LBA)
        return 0;
    for (i = 0; i < TrackCount; ++i) {
        if (Tracks[i].Number != i + 1UL ||
            Tracks[i].DiscStartLba >= LeadOutLba ||
            Tracks[i].DiscStartLba > RCD_FULL_TOC_MAX_MSF_LBA ||
            (i != 0 && Tracks[i].DiscStartLba <=
                       Tracks[i - 1].DiscStartLba))
            return 0;
    }

    for (i = 0; i < bytes; ++i)
        Out[i] = 0;
    Out[0] = (unsigned char)((bytes - 2UL) >> 8);
    Out[1] = (unsigned char)(bytes - 2UL);
    Out[2] = 1; /* First session. */
    Out[3] = 1; /* Last session: single-session geometry only. */

    control = (Tracks[0].Flags & RCD_TRACK_FLAG_AUDIO) ? 0x10 : 0x14;
    for (i = 0; i < 3UL; ++i) {
        off = 4UL + i * RCD_FULL_TOC_DESCRIPTOR_BYTES;
        Out[off + 0] = 1; /* Session. */
        Out[off + 1] = control;
        Out[off + 3] = (unsigned char)(0xA0U + (unsigned int)i);
    }
    Out[4UL + 8UL] = (unsigned char)Tracks[0].Number; /* A0 PMin. */
    Out[4UL + 11UL + 8UL] =
        (unsigned char)Tracks[TrackCount - 1].Number; /* A1 PMin. */
    off = 4UL + 2UL * RCD_FULL_TOC_DESCRIPTOR_BYTES;
    if (!RcdFullTocMsf(LeadOutLba, Out + off + 8UL))
        return 0;

    for (i = 0; i < TrackCount; ++i) {
        off = 4UL + (3UL + i) * RCD_FULL_TOC_DESCRIPTOR_BYTES;
        Out[off + 0] = 1;
        Out[off + 1] =
            (Tracks[i].Flags & RCD_TRACK_FLAG_AUDIO) ? 0x10 : 0x14;
        Out[off + 3] = (unsigned char)Tracks[i].Number;
        if (!RcdFullTocMsf(Tracks[i].DiscStartLba, Out + off + 8UL))
            return 0;
    }
    return bytes;
}

#endif
