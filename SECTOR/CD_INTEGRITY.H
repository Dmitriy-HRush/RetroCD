#ifndef RCD_CD_INTEGRITY_CORE_H
#define RCD_CD_INTEGRITY_CORE_H

/* RetroCD 0.80 DEV6: fast raw-sector integrity, C89/98DDK compatible.
 * Works on a 2352-byte main-channel frame already loaded by the caller.
 * No heap, writable globals or temporary 2352-byte allocations.
 * Fixed read-only lookup tables: EDC 1024 bytes + ECC 256 bytes on Win9x.
 * The full checker retains the dev4 bitwise classification. DEV15 adds an
 * EDC-only checker for cooked 2048-byte reads; parity-only anomalies are
 * not failures on that path, and raw reads retain the full checker.
 * No image names, protection identifiers or LBA special cases.
 *
 * A malformed header is UNCHECKED, not evidence of a damaged sector:
 * some legitimate images contain synthetic or nonstandard raw frames.
 * MODE2 Form 2 is deliberately left unchecked in this first revision.
 */

#define RCD_CD_UNCHECKED  0
#define RCD_CD_GOOD       1
#define RCD_CD_BAD_EDC    2
#define RCD_CD_BAD_ECC    3

/* Multiplication by 2 in GF(2^8), reduced by 0x1D on carry.
 * The lookup avoids a branch/function call in each parity iteration. */
static const unsigned char gRcdCdEccDouble[256] = {
    0x00, 0x02, 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x0E, 0x10, 0x12, 0x14, 0x16,
    0x18, 0x1A, 0x1C, 0x1E, 0x20, 0x22, 0x24, 0x26, 0x28, 0x2A, 0x2C, 0x2E,
    0x30, 0x32, 0x34, 0x36, 0x38, 0x3A, 0x3C, 0x3E, 0x40, 0x42, 0x44, 0x46,
    0x48, 0x4A, 0x4C, 0x4E, 0x50, 0x52, 0x54, 0x56, 0x58, 0x5A, 0x5C, 0x5E,
    0x60, 0x62, 0x64, 0x66, 0x68, 0x6A, 0x6C, 0x6E, 0x70, 0x72, 0x74, 0x76,
    0x78, 0x7A, 0x7C, 0x7E, 0x80, 0x82, 0x84, 0x86, 0x88, 0x8A, 0x8C, 0x8E,
    0x90, 0x92, 0x94, 0x96, 0x98, 0x9A, 0x9C, 0x9E, 0xA0, 0xA2, 0xA4, 0xA6,
    0xA8, 0xAA, 0xAC, 0xAE, 0xB0, 0xB2, 0xB4, 0xB6, 0xB8, 0xBA, 0xBC, 0xBE,
    0xC0, 0xC2, 0xC4, 0xC6, 0xC8, 0xCA, 0xCC, 0xCE, 0xD0, 0xD2, 0xD4, 0xD6,
    0xD8, 0xDA, 0xDC, 0xDE, 0xE0, 0xE2, 0xE4, 0xE6, 0xE8, 0xEA, 0xEC, 0xEE,
    0xF0, 0xF2, 0xF4, 0xF6, 0xF8, 0xFA, 0xFC, 0xFE, 0x1D, 0x1F, 0x19, 0x1B,
    0x15, 0x17, 0x11, 0x13, 0x0D, 0x0F, 0x09, 0x0B, 0x05, 0x07, 0x01, 0x03,
    0x3D, 0x3F, 0x39, 0x3B, 0x35, 0x37, 0x31, 0x33, 0x2D, 0x2F, 0x29, 0x2B,
    0x25, 0x27, 0x21, 0x23, 0x5D, 0x5F, 0x59, 0x5B, 0x55, 0x57, 0x51, 0x53,
    0x4D, 0x4F, 0x49, 0x4B, 0x45, 0x47, 0x41, 0x43, 0x7D, 0x7F, 0x79, 0x7B,
    0x75, 0x77, 0x71, 0x73, 0x6D, 0x6F, 0x69, 0x6B, 0x65, 0x67, 0x61, 0x63,
    0x9D, 0x9F, 0x99, 0x9B, 0x95, 0x97, 0x91, 0x93, 0x8D, 0x8F, 0x89, 0x8B,
    0x85, 0x87, 0x81, 0x83, 0xBD, 0xBF, 0xB9, 0xBB, 0xB5, 0xB7, 0xB1, 0xB3,
    0xAD, 0xAF, 0xA9, 0xAB, 0xA5, 0xA7, 0xA1, 0xA3, 0xDD, 0xDF, 0xD9, 0xDB,
    0xD5, 0xD7, 0xD1, 0xD3, 0xCD, 0xCF, 0xC9, 0xCB, 0xC5, 0xC7, 0xC1, 0xC3,
    0xFD, 0xFF, 0xF9, 0xFB, 0xF5, 0xF7, 0xF1, 0xF3, 0xED, 0xEF, 0xE9, 0xEB,
    0xE5, 0xE7, 0xE1, 0xE3
};

/* Check a Reed-Solomon P or Q parity block directly against the bytes
 * stored on disc. The two equalities are algebraically equivalent to
 * the usual forward/reverse lookup-table encoder. MODE2 Form 1
 * supplies zeroes in the four header bytes. */
static int RcdCdEccBlockMatches(const unsigned char *raw,
                                unsigned long majors,
                                unsigned long minors,
                                unsigned long majorMult,
                                unsigned long minorInc,
                                unsigned long storedOffset,
                                int mode2)
{
    unsigned long major, minor, index, size;
    unsigned char a, b, x, p0, p1;
    size = majors * minors;
    for (major = 0; major < majors; ++major) {
        index = (major >> 1) * majorMult + (major & 1UL);
        a = 0;
        b = 0;
        for (minor = 0; minor < minors; ++minor) {
            x = (mode2 && index < 4UL) ? 0 : raw[12UL + index];
            index += minorInc;
            if (index >= size)
                index -= size;
            a = (unsigned char)(a ^ x);
            b = (unsigned char)(b ^ x);
            a = gRcdCdEccDouble[a];
        }
        p0 = raw[storedOffset + major];
        p1 = raw[storedOffset + major + majors];
        if ((unsigned char)(p0 ^ p1) != b ||
            (unsigned char)(p0 ^ gRcdCdEccDouble[p0]) !=
                (unsigned char)(gRcdCdEccDouble[a] ^ b))
            return 0;
    }
    return 1;
}

/* ECMA-130 reflected CD-ROM EDC: polynomial D8018001h, zero seed,
 * four-byte little-endian checksum. */
static const unsigned long gRcdCdEdcTable[256] = {
    0x00000000UL, 0x90910101UL, 0x91210201UL, 0x01B00300UL, 0x92410401UL, 0x02D00500UL,
    0x03600600UL, 0x93F10701UL, 0x94810801UL, 0x04100900UL, 0x05A00A00UL, 0x95310B01UL,
    0x06C00C00UL, 0x96510D01UL, 0x97E10E01UL, 0x07700F00UL, 0x99011001UL, 0x09901100UL,
    0x08201200UL, 0x98B11301UL, 0x0B401400UL, 0x9BD11501UL, 0x9A611601UL, 0x0AF01700UL,
    0x0D801800UL, 0x9D111901UL, 0x9CA11A01UL, 0x0C301B00UL, 0x9FC11C01UL, 0x0F501D00UL,
    0x0EE01E00UL, 0x9E711F01UL, 0x82012001UL, 0x12902100UL, 0x13202200UL, 0x83B12301UL,
    0x10402400UL, 0x80D12501UL, 0x81612601UL, 0x11F02700UL, 0x16802800UL, 0x86112901UL,
    0x87A12A01UL, 0x17302B00UL, 0x84C12C01UL, 0x14502D00UL, 0x15E02E00UL, 0x85712F01UL,
    0x1B003000UL, 0x8B913101UL, 0x8A213201UL, 0x1AB03300UL, 0x89413401UL, 0x19D03500UL,
    0x18603600UL, 0x88F13701UL, 0x8F813801UL, 0x1F103900UL, 0x1EA03A00UL, 0x8E313B01UL,
    0x1DC03C00UL, 0x8D513D01UL, 0x8CE13E01UL, 0x1C703F00UL, 0xB4014001UL, 0x24904100UL,
    0x25204200UL, 0xB5B14301UL, 0x26404400UL, 0xB6D14501UL, 0xB7614601UL, 0x27F04700UL,
    0x20804800UL, 0xB0114901UL, 0xB1A14A01UL, 0x21304B00UL, 0xB2C14C01UL, 0x22504D00UL,
    0x23E04E00UL, 0xB3714F01UL, 0x2D005000UL, 0xBD915101UL, 0xBC215201UL, 0x2CB05300UL,
    0xBF415401UL, 0x2FD05500UL, 0x2E605600UL, 0xBEF15701UL, 0xB9815801UL, 0x29105900UL,
    0x28A05A00UL, 0xB8315B01UL, 0x2BC05C00UL, 0xBB515D01UL, 0xBAE15E01UL, 0x2A705F00UL,
    0x36006000UL, 0xA6916101UL, 0xA7216201UL, 0x37B06300UL, 0xA4416401UL, 0x34D06500UL,
    0x35606600UL, 0xA5F16701UL, 0xA2816801UL, 0x32106900UL, 0x33A06A00UL, 0xA3316B01UL,
    0x30C06C00UL, 0xA0516D01UL, 0xA1E16E01UL, 0x31706F00UL, 0xAF017001UL, 0x3F907100UL,
    0x3E207200UL, 0xAEB17301UL, 0x3D407400UL, 0xADD17501UL, 0xAC617601UL, 0x3CF07700UL,
    0x3B807800UL, 0xAB117901UL, 0xAAA17A01UL, 0x3A307B00UL, 0xA9C17C01UL, 0x39507D00UL,
    0x38E07E00UL, 0xA8717F01UL, 0xD8018001UL, 0x48908100UL, 0x49208200UL, 0xD9B18301UL,
    0x4A408400UL, 0xDAD18501UL, 0xDB618601UL, 0x4BF08700UL, 0x4C808800UL, 0xDC118901UL,
    0xDDA18A01UL, 0x4D308B00UL, 0xDEC18C01UL, 0x4E508D00UL, 0x4FE08E00UL, 0xDF718F01UL,
    0x41009000UL, 0xD1919101UL, 0xD0219201UL, 0x40B09300UL, 0xD3419401UL, 0x43D09500UL,
    0x42609600UL, 0xD2F19701UL, 0xD5819801UL, 0x45109900UL, 0x44A09A00UL, 0xD4319B01UL,
    0x47C09C00UL, 0xD7519D01UL, 0xD6E19E01UL, 0x46709F00UL, 0x5A00A000UL, 0xCA91A101UL,
    0xCB21A201UL, 0x5BB0A300UL, 0xC841A401UL, 0x58D0A500UL, 0x5960A600UL, 0xC9F1A701UL,
    0xCE81A801UL, 0x5E10A900UL, 0x5FA0AA00UL, 0xCF31AB01UL, 0x5CC0AC00UL, 0xCC51AD01UL,
    0xCDE1AE01UL, 0x5D70AF00UL, 0xC301B001UL, 0x5390B100UL, 0x5220B200UL, 0xC2B1B301UL,
    0x5140B400UL, 0xC1D1B501UL, 0xC061B601UL, 0x50F0B700UL, 0x5780B800UL, 0xC711B901UL,
    0xC6A1BA01UL, 0x5630BB00UL, 0xC5C1BC01UL, 0x5550BD00UL, 0x54E0BE00UL, 0xC471BF01UL,
    0x6C00C000UL, 0xFC91C101UL, 0xFD21C201UL, 0x6DB0C300UL, 0xFE41C401UL, 0x6ED0C500UL,
    0x6F60C600UL, 0xFFF1C701UL, 0xF881C801UL, 0x6810C900UL, 0x69A0CA00UL, 0xF931CB01UL,
    0x6AC0CC00UL, 0xFA51CD01UL, 0xFBE1CE01UL, 0x6B70CF00UL, 0xF501D001UL, 0x6590D100UL,
    0x6420D200UL, 0xF4B1D301UL, 0x6740D400UL, 0xF7D1D501UL, 0xF661D601UL, 0x66F0D700UL,
    0x6180D800UL, 0xF111D901UL, 0xF0A1DA01UL, 0x6030DB00UL, 0xF3C1DC01UL, 0x6350DD00UL,
    0x62E0DE00UL, 0xF271DF01UL, 0xEE01E001UL, 0x7E90E100UL, 0x7F20E200UL, 0xEFB1E301UL,
    0x7C40E400UL, 0xECD1E501UL, 0xED61E601UL, 0x7DF0E700UL, 0x7A80E800UL, 0xEA11E901UL,
    0xEBA1EA01UL, 0x7B30EB00UL, 0xE8C1EC01UL, 0x7850ED00UL, 0x79E0EE00UL, 0xE971EF01UL,
    0x7700F000UL, 0xE791F101UL, 0xE621F201UL, 0x76B0F300UL, 0xE541F401UL, 0x75D0F500UL,
    0x7460F600UL, 0xE4F1F701UL, 0xE381F801UL, 0x7310F900UL, 0x72A0FA00UL, 0xE231FB01UL,
    0x71C0FC00UL, 0xE151FD01UL, 0xE0E1FE01UL, 0x7070FF00UL
};

/* DEV25: Win98/Pentium-only 4-byte EDC. Three extra 1-KiB read-only
 * tables permit four independent lookups per DWORD, instead of a
 * serial lookup dependency for each of the four individual bytes.
 * The original byte-at-a-time implementation below is compiled unchanged
 * on Win95 and for non-DEV25/native baseline builds. */
#ifdef RCD_FAST_EDC_SLICE4
#include "CD_EDC_SLICE4.H"
#endif

static int RcdCdEdcMatches(const unsigned char *raw,
                           unsigned long first, unsigned long length,
                           unsigned long checkOffset)
{
    unsigned long crc, i, expected;
    crc = 0;
#ifdef RCD_FAST_EDC_SLICE4
    for (i = 0; i + 4UL <= length; i += 4UL) {
        crc ^= (unsigned long)raw[first + i] |
               ((unsigned long)raw[first + i + 1UL] << 8) |
               ((unsigned long)raw[first + i + 2UL] << 16) |
               ((unsigned long)raw[first + i + 3UL] << 24);
        crc = gRcdCdEdcSlice3[crc & 0xFFUL] ^
              gRcdCdEdcSlice2[(crc >> 8) & 0xFFUL] ^
              gRcdCdEdcSlice1[(crc >> 16) & 0xFFUL] ^
              gRcdCdEdcTable[(crc >> 24) & 0xFFUL];
    }
    /* Rare non-four-byte lengths keep exactly the old update rule. */
    for (; i < length; ++i)
        crc = (crc >> 8) ^
              gRcdCdEdcTable[(crc ^ raw[first + i]) & 0xFFUL];
#else
    for (i = 0; i < length; ++i)
        crc = (crc >> 8) ^
              gRcdCdEdcTable[(crc ^ raw[first + i]) & 0xFFUL];
#endif
    expected = (unsigned long)raw[checkOffset] |
               ((unsigned long)raw[checkOffset + 1UL] << 8) |
               ((unsigned long)raw[checkOffset + 2UL] << 16) |
               ((unsigned long)raw[checkOffset + 3UL] << 24);
    return (crc & 0xFFFFFFFFUL) == expected;
}

/* DEV15: cooked 2048-byte reads in DEV14 reject only BAD_EDC. Checking
 * P/Q for all 2048-byte requests wastes CPU on a 486/Pentium and cannot
 * change the SCSI result. The light variant preserves every DEV14
 * header / mode / XA Form 1 and EDC decision but omits P/Q entirely.
 * Raw 2352-byte requests and armed SCSI diagnostics still use the full
 * validator below. */
static int RcdCdCheckRaw2352Edc(const unsigned char *raw, int expectedMode2)
{
    unsigned long i;
    int mode2;
    if (raw == 0 || raw[0] != 0 || raw[11] != 0)
        return RCD_CD_UNCHECKED;
    for (i = 1; i < 11UL; ++i)
        if (raw[i] != 0xFF)
            return RCD_CD_UNCHECKED;
    mode2 = (raw[15] == 2);
    if ((raw[15] != 1 && raw[15] != 2) ||
        mode2 != (expectedMode2 != 0))
        return RCD_CD_UNCHECKED;
    if (mode2) {
        /* MODE2 Form 1 requires a duplicated XA subheader. */
        for (i = 0; i < 4UL; ++i)
            if (raw[16UL + i] != raw[20UL + i])
                return RCD_CD_UNCHECKED;
        if (raw[18] & 0x20U)
            return RCD_CD_UNCHECKED; /* Form 2 has no ECC P/Q. */
        if (!RcdCdEdcMatches(raw, 16UL, 2056UL, 2072UL))
            return RCD_CD_BAD_EDC;
    } else if (!RcdCdEdcMatches(raw, 0UL, 2064UL, 2064UL)) {
        return RCD_CD_BAD_EDC;
    }

    return RCD_CD_GOOD;
}

/* expectedMode2 is determined by the validated track map. Preserve the
 * exact dev14 BAD_EDC / BAD_ECC / UNCHECKED classifications for raw reads
 * and for an explicitly armed Win98 SCISTATUS diagnostic session. */
static int RcdCdCheckRaw2352(const unsigned char *raw, int expectedMode2)
{
    int integrity = RcdCdCheckRaw2352Edc(raw, expectedMode2);
    int mode2;
    if (integrity != RCD_CD_GOOD)
        return integrity;
    mode2 = (raw[15] == 2);
    if (!RcdCdEccBlockMatches(raw, 86UL, 24UL, 2UL, 86UL,
                              2076UL, mode2) ||
        !RcdCdEccBlockMatches(raw, 52UL, 43UL, 86UL, 88UL,
                              2248UL, mode2))
        return RCD_CD_BAD_ECC;
    return RCD_CD_GOOD;
}

#endif
