#ifndef RCD_BUS_CPU_PROFILE_H
#define RCD_BUS_CPU_PROFILE_H
/* Diagnostic helpers shared by the x86 Win9x backends.
 * Preserve CPUID availability check before RDTSC (486 support).
 * Profile only CUE/NRG/CCD maps, excluding MDS. */
static BOOLEAN
RcdCpuIsProfiledMap(PRCD_UNIT_STATE Unit)
{
    PRCD_DISC_MAP_HEADER hdr;
    ULONG pathBytes;
    if (Unit == NULL || Unit->MountedImageType != RCD_IMAGE_TYPE_CUE_BIN ||
        Unit->DiscMap == NULL ||
        Unit->DiscMapBytes < sizeof(RCD_DISC_MAP_HEADER))
        return FALSE;
    hdr = (PRCD_DISC_MAP_HEADER)Unit->DiscMap;
    if (hdr->Signature != RCD_DISC_MAP_SIGNATURE ||
        hdr->Version == RCD_DISC_MAP_VERSION_MDS_ERR)
        return FALSE;
    if (hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN) {
        pathBytes = 0;
        while (pathBytes < RCD_DISC_MAP_PATH &&
               hdr->CuePath[pathBytes] != 0)
            ++pathBytes;
        if (pathBytes >= 4 &&
            hdr->CuePath[pathBytes - 4] == '.' &&
            (hdr->CuePath[pathBytes - 3] & ~0x20) == 'M' &&
            (hdr->CuePath[pathBytes - 2] & ~0x20) == 'D' &&
            (hdr->CuePath[pathBytes - 1] & ~0x20) == 'S')
            return FALSE;
    }
    return (hdr->ImageType == RCD_IMAGE_TYPE_CUE_BIN ||
            hdr->ImageType == RCD_IMAGE_TYPE_NRG ||
            hdr->ImageType == RCD_IMAGE_TYPE_CCD) ? TRUE : FALSE;
}

static BOOLEAN
RcdCpuHasTsc(VOID)
{
    ULONG oldFlags = 0;
    ULONG testFlags = 0;
    ULONG features = 0;
    __asm {
        pushfd
        pop eax
        mov oldFlags, eax
        xor eax, 0200000h
        push eax
        popfd
        pushfd
        pop eax
        mov testFlags, eax
        mov eax, oldFlags
        push eax
        popfd
    }
    if (((oldFlags ^ testFlags) & 0x00200000UL) == 0)
        return FALSE;
    __asm {
        push ebx
        push ecx
        mov eax, 1
        _emit 00Fh
        _emit 0A2h
        mov features, edx
        pop ecx
        pop ebx
    }
    return (features & 0x10UL) != 0 ? TRUE : FALSE;
}

static ULONGLONG
RcdCpuReadTsc(VOID)
{
    ULONG tscLowBits = 0;
    ULONG tscHighBits = 0;
    __asm {
        _emit 00Fh
        _emit 031h
        mov tscLowBits, eax
        mov tscHighBits, edx
    }
    return (((ULONGLONG)tscHighBits) << 32) |
           (ULONGLONG)tscLowBits;
}

static VOID
RcdCpuAddWords(PULONG Low, PULONG High, ULONGLONG Delta)
{
    ULONGLONG total = (((ULONGLONG)*High) << 32) | *Low;
    total += Delta;
    *Low = (ULONG)total;
    *High = (ULONG)(total >> 32);
}

#endif
