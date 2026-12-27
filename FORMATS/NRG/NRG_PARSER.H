#ifndef RCDNRG_CORE_H
#define RCDNRG_CORE_H

/* Standalone C89 Nero CD image metadata parser.  No Win32 dependencies.
 * All offsets in this first-stage Win9x implementation must fit in 31 bits.
 * The physical data remains in the original NRG and is never decompressed. */
#define RCD_NRG_MAX_TRACKS 99
#define RCD_NRG_OK 0
#define RCD_NRG_BAD_FORMAT 1
#define RCD_NRG_UNSUPPORTED 2
#define RCD_NRG_IO_ERROR 3

#define RCD_NRG_TRACK_MODE1_2048 1
#define RCD_NRG_TRACK_MODE1_2352 2
#define RCD_NRG_TRACK_MODE2_2352 3
#define RCD_NRG_TRACK_AUDIO 4

typedef struct RCD_NRG_TRACK {
    unsigned long Number;
    unsigned long Control;
    unsigned long Mode;
    unsigned long SectorBytes;
    unsigned long PayloadOffset;
    unsigned long PayloadSize;
    long Index0Lba;
    unsigned long Index1Lba;
    unsigned long EndLba;
    unsigned long Index0Byte;
    unsigned long Index1Byte;
    unsigned long EndByte;
    unsigned long HaveIndex0;
} RCD_NRG_TRACK;

typedef struct RCD_NRG_DISC {
    unsigned long Format; /* 1=NERO/DAOI, 2=NER5/DAOX */
    unsigned long ImageBytes;
    unsigned long PayloadBytes;
    unsigned long TrackCount;
    unsigned long LeadOutLba;
    RCD_NRG_TRACK Tracks[RCD_NRG_MAX_TRACKS];
} RCD_NRG_DISC;

/* Return code names are stable for standalone native test binaries. */
int RcdNrgParseFile(const char *path, RCD_NRG_DISC *out);
const char *RcdNrgError(int code);
/* Read-only diagnostic: footer and bounded directory summary, no mount. */
int RcdNrgMeta(const char *path);

#endif
