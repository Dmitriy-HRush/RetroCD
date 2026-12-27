/* RetroCD 0.79-dev2: CloneCD CCD/IMG/SUB, with arbitrary valid index points.
 * IMG still uses the stable CUE 2352-byte sector reader. */

typedef struct _RCD_CCD_METADATA {
    RCD_DISC_CCD_INDEX *Entries;
    DWORD Count;
    DWORD Capacity;
} RCD_CCD_METADATA;

static int RcdCcdAddIndex(RCD_CCD_METADATA *meta,
                          DWORD track, DWORD index, DWORD lba)
{
    RCD_DISC_CCD_INDEX *entries;
    DWORD i, capacity;
    for (i = 0; i < meta->Count; ++i)
        if (meta->Entries[i].Track == track &&
            meta->Entries[i].Index == index)
            return 0;
    if (meta->Count == meta->Capacity) {
        capacity = meta->Capacity ? meta->Capacity * 2 : 32;
        if (capacity > RCD_CCD_MAX_INDEX_RECORDS)
            capacity = RCD_CCD_MAX_INDEX_RECORDS;
        if (capacity <= meta->Count) return 0;
        entries = (RCD_DISC_CCD_INDEX *)realloc(meta->Entries,
                    capacity * sizeof(*entries));
        if (entries == NULL) return 0;
        meta->Entries = entries;
        meta->Capacity = capacity;
    }
    meta->Entries[meta->Count].Track = track;
    meta->Entries[meta->Count].Index = index;
    meta->Entries[meta->Count].Lba = lba;
    ++meta->Count;
    return 1;
}

typedef struct _RCD_CCD_TRACK_INFO {
    DWORD Seen;
    DWORD ModeSeen;
    DWORD Mode;
    DWORD Index00Seen;
    DWORD Index00;
    DWORD Index01Seen;
    DWORD Index01;
    DWORD EntrySeen;
    DWORD EntryLba;
    DWORD EntryControl;
    DWORD EntryControlSeen;
} RCD_CCD_TRACK_INFO;

static int RcdCcdUnsigned(const char *text, DWORD *value)
{
    char *end;
    unsigned long n;
    int radix;

    if (*text == 0 || *text == '-' || *text == '+')
        return 0;
    /* CCD commonly uses 0xNN for POINT/CONTROL; allow decimal '09' too. */
    radix = (text[0] == '0' &&
             (text[1] == 'x' || text[1] == 'X')) ? 16 : 10;
    n = strtoul(text, &end, radix);
    while (*end != 0 && isspace((unsigned char)*end))
        ++end;
    if (*end != 0 || n > 0xFFFFFFFFUL)
        return 0;
    *value = (DWORD)n;
    return 1;
}

static int RcdCcdDecimal(const char *text, DWORD *value)
{
    char *end;
    unsigned long n;

    if (*text == 0 || *text == '-' || *text == '+')
        return 0;
    n = strtoul(text, &end, 10);
    while (*end != 0 && isspace((unsigned char)*end))
        ++end;
    if (*end != 0 || n > 0xFFFFFFFFUL)
        return 0;
    *value = (DWORD)n;
    return 1;
}

static int RcdCcdParseSection(const char *line, int *section, DWORD *number)
{
    char label[64];
    char *space;
    char *end;
    size_t length;

    end = strchr(line, ']');
    if (line[0] != '[' || end == NULL || end[1] != 0)
        return 0;
    length = (size_t)(end - line - 1);
    if (length == 0 || length >= sizeof(label))
        return 0;
    memcpy(label, line + 1, length);
    label[length] = 0;
    space = strchr(label, ' ');
    *number = 0;
    if (space != NULL) {
        *space++ = 0;
        if (!RcdCcdDecimal(space, number))
            return 0;
    }
    if (_stricmp(label, "CloneCD") == 0 && space == NULL) *section = 1;
    else if (_stricmp(label, "Disc") == 0 && space == NULL) *section = 2;
    else if (_stricmp(label, "CDText") == 0 && space == NULL) *section = 3;
    else if (_stricmp(label, "Session") == 0 && space != NULL) *section = 4;
    else if (_stricmp(label, "Entry") == 0 && space != NULL) *section = 5;
    else if (_stricmp(label, "TRACK") == 0 && space != NULL) *section = 6;
    else *section = 0;
    return *section != 0;
}

static int RcdParseCcdEx(const char *ccdPath, RCD_CUE_DISC *disc,
                         RCD_CCD_METADATA *metadata)
{
    RCD_CCD_TRACK_INFO info[100];
    RCD_CCD_METADATA indexes;
    FILE *fp;
    char ccdFull[MAX_PATH];
    char imgFull[MAX_PATH];
    char line[RCD_CUE_LINE_MAX];
    char *p;
    char *eq;
    char *extension;
    DWORD pathLength;
    DWORD lineNo;
    DWORD version;
    DWORD sessions;
    DWORD scrambled;
    DWORD leadOut;
    DWORD tocEntries;
    DWORD entriesSeen;
    DWORD trackCount;
    DWORD sectionNo;
    DWORD entryPoint;
    DWORD firstTrack;
    DWORD lastTrack;
    DWORD i;
    DWORD j;
    DWORD value;
    int section;
    int seenVersion;
    int seenSessions;
    int seenLeadOut;
    int seenTocEntries;
    int seenScrambled;
    int seenFirstTrack;
    int seenLastTrack;
    int ok;
    RCD_CCD_TRACK_INFO *entry;

    ZeroMemory(disc, sizeof(*disc));
    ZeroMemory(info, sizeof(info));
    ZeroMemory(&indexes, sizeof(indexes));
    version = sessions = scrambled = leadOut = tocEntries = 0;
    entriesSeen = trackCount = 0;
    seenVersion = seenSessions = seenLeadOut = 0;
    seenTocEntries = seenScrambled = 0;
    seenFirstTrack = seenLastTrack = 0;
    entryPoint = firstTrack = lastTrack = 0;
    section = 0;
    sectionNo = 0;
    lineNo = 0;
    ok = 1;

    pathLength = GetFullPathNameA(ccdPath, sizeof(ccdFull), ccdFull, NULL);
    if (pathLength == 0 || pathLength >= sizeof(ccdFull)) {
        printf("CCD path is too long or invalid.\n");
        return 0;
    }
    strcpy(disc->CuePath, ccdFull);
    strcpy(imgFull, ccdFull);
    extension = strrchr(imgFull, '.');
    if (extension == NULL || _stricmp(extension, ".ccd") != 0) {
        printf("Expected a .ccd descriptor.\n");
        return 0;
    }
    strcpy(extension, ".img");

    fp = fopen(ccdFull, "rt");
    if (fp == NULL) {
        RcdPrintImageOpenFailure(ccdFull);
        return 0;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        ++lineNo;
        RcdCueTrimRight(line);
        p = RcdCueSkipSpace(line);
        if (lineNo == 1 &&
            (unsigned char)p[0] == 0xEF &&
            (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF)
            p += 3;
        if (*p == 0 || *p == ';')
            continue;
        if (*p == '[') {
            if (!RcdCcdParseSection(p, &section, &sectionNo)) {
                ok = 0;
                break;
            }
            if ((section == 4 && sectionNo != 1) ||
                (section == 6 && (sectionNo < 1 || sectionNo > 99))) {
                ok = 0;
                break;
            }
            if (section == 6) {
                if (info[sectionNo].Seen) {
                    ok = 0;
                    break;
                }
                info[sectionNo].Seen = 1;
                ++trackCount;
            } else if (section == 5) {
                ++entriesSeen;
                entryPoint = 0;
            }
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL || section == 0) {
            ok = 0;
            break;
        }
        *eq++ = 0;
        RcdCueTrimRight(p);
        eq = RcdCueSkipSpace(eq);
        if (section == 1 && _stricmp(p, "Version") == 0) {
            if (!RcdCcdDecimal(eq, &version)) { ok = 0; break; }
            seenVersion = 1;
        } else if (section == 2 && _stricmp(p, "Sessions") == 0) {
            if (!RcdCcdDecimal(eq, &sessions)) { ok = 0; break; }
            seenSessions = 1;
        } else if (section == 2 && _stricmp(p, "DataTracksScrambled") == 0) {
            if (!RcdCcdDecimal(eq, &scrambled)) { ok = 0; break; }
            seenScrambled = 1;
        } else if (section == 2 && _stricmp(p, "TocEntries") == 0) {
            if (!RcdCcdDecimal(eq, &tocEntries)) { ok = 0; break; }
            seenTocEntries = 1;
        } else if (section == 5 && _stricmp(p, "Point") == 0) {
            if (!RcdCcdUnsigned(eq, &value)) { ok = 0; break; }
            /* POINT is often hex (0xA0..0xA2, 0x01..0x63). */
            if (!(value >= 1UL && value <= 99UL) &&
                value != 0xA0UL && value != 0xA1UL && value != 0xA2UL) {
                ok = 0;
                break;
            }
            entryPoint = value;
        } else if (section == 5 && _stricmp(p, "PMin") == 0) {
            if (entryPoint == 0xA0UL || entryPoint == 0xA1UL) {
                if (!RcdCcdDecimal(eq, &value)) { ok = 0; break; }
                if (entryPoint == 0xA0UL) {
                    firstTrack = value;
                    seenFirstTrack = 1;
                } else {
                    lastTrack = value;
                    seenLastTrack = 1;
                }
            }
        } else if (section == 5 && _stricmp(p, "PLBA") == 0) {
            if (!RcdCcdDecimal(eq, &value)) {
                /* A0/A1 PLBA may be nonzero, but negative values are
                 * irrelevant; only actual track/lead-out PLBA matters. */
                if (entryPoint == 0xA0UL || entryPoint == 0xA1UL) continue;
                ok = 0;
                break;
            }
            if (entryPoint == 0xA2UL) {
                leadOut = value;
                seenLeadOut = 1;
            } else if (entryPoint >= 1UL && entryPoint <= 99UL) {
                entry = &info[entryPoint];
                if (entry->EntrySeen) { ok = 0; break; }
                entry->EntryLba = value;
                entry->EntrySeen = 1;
            }
        } else if (section == 5 && _stricmp(p, "Control") == 0) {
            if (!RcdCcdUnsigned(eq, &value)) { ok = 0; break; }
            if (entryPoint >= 1UL && entryPoint <= 99UL) {
                info[entryPoint].EntryControl = value;
                info[entryPoint].EntryControlSeen = 1;
            }
        } else if (section == 6 && _stricmp(p, "MODE") == 0) {
            if (!RcdCcdDecimal(eq, &value) || value > 2) { ok = 0; break; }
            info[sectionNo].Mode = value;
            info[sectionNo].ModeSeen = 1;
        } else if (section == 6 && _strnicmp(p, "INDEX ", 6) == 0) {
            DWORD indexNo;
            if (!RcdCcdDecimal(RcdCueSkipSpace(p + 6), &indexNo) ||
                !RcdCcdDecimal(eq, &value)) { ok = 0; break; }
            if (indexNo > 99 || !RcdCcdAddIndex(&indexes, sectionNo,
                                                  indexNo, value)) {
                ok = 0;
                break;
            }
            if (indexNo == 0) {
                info[sectionNo].Index00Seen = 1;
                info[sectionNo].Index00 = value;
            } else if (indexNo == 1) {
                info[sectionNo].Index01Seen = 1;
                info[sectionNo].Index01 = value;
            }
        }
    }
    fclose(fp);

    if (!ok) {
        printf("CCD parse error at line %lu: unsupported or malformed entry.\n", lineNo);
        free(indexes.Entries);
        return 0;
    }
    if (!seenVersion || version != 3 ||
        !seenSessions || sessions != 1 ||
        !seenLeadOut || !seenFirstTrack || !seenLastTrack ||
        !seenTocEntries || !seenScrambled || scrambled != 0 ||
        firstTrack != 1 || lastTrack != trackCount ||
        trackCount == 0 || trackCount > 99 || tocEntries != entriesSeen) {
        printf("Unsupported CCD: requires CloneCD v3, one session, "
               "unscrambled tracks and a complete TOC.\n");
        free(indexes.Entries);
        return 0;
    }
    if (leadOut == 0) {
        printf("Invalid CCD: empty lead-out.\n");
        free(indexes.Entries);
        return 0;
    }
    disc->TrackCount = trackCount;
    disc->FileCount = 1;
    strcpy(disc->Files[0].Name, imgFull);
    strcpy(disc->Files[0].FullPath, imgFull);
    strcpy(disc->Files[0].Type, "BINARY");
    if (!RcdCueReadFileInfo(&disc->Files[0])) {
        RcdPrintImageOpenFailure(imgFull);
        free(indexes.Entries);
        return 0;
    }
    if (disc->Files[0].SizeHigh != 0 ||
        disc->Files[0].SizeLow % 2352UL != 0 ||
        disc->Files[0].SizeLow / 2352UL != leadOut) {
        printf("CCD/IMG size mismatch: expected %lu raw sectors of 2352 bytes.\n", leadOut);
        free(indexes.Entries);
        return 0;
    }
    for (i = 1; i <= trackCount; ++i) {
        RCD_CUE_TRACK *dst;
        entry = &info[i];
        if (!entry->Seen || !entry->ModeSeen ||
            !entry->Index01Seen || !entry->EntrySeen ||
            !entry->EntryControlSeen ||
            /* A CloneCD TOC PLBA may point either at INDEX 01 or at
             * an in-file INDEX 00. Tyrian 2000 has track 2:
             * PLBA=7613, INDEX 0=7613, INDEX 1=7624.
             * Keep INDEX 01 for the physical IMG data map: substituting
             * PLBA here would shift all following sector reads. */
            (entry->EntryLba != entry->Index01 &&
             (!entry->Index00Seen || entry->EntryLba != entry->Index00)) ||
            entry->Index01 >= leadOut ||
            (entry->Index00Seen && entry->Index00 > entry->Index01) ||
            (i > 1 && entry->Index01 <= info[i - 1].Index01) ||
            (((entry->EntryControl & 4UL) != 0) != (entry->Mode != 0))) {
            printf("Invalid CCD: inconsistent MODE/INDEX/TOC for track %lu.\n", i);
            free(indexes.Entries);
            return 0;
        }
        dst = &disc->Tracks[i - 1];
        dst->Number = i;
        dst->FileIndex = 0;
        dst->Index00 = entry->Index00Seen ? entry->Index00 : RCD_CUE_TIME_NONE;
        dst->HaveIndex00 = entry->Index00Seen;
        dst->Index01 = entry->Index01;
        dst->HaveIndex01 = 1;
        if (entry->Mode == 0) strcpy(dst->Mode, "AUDIO");
        else if (entry->Mode == 1) strcpy(dst->Mode, "MODE1/2352");
        else strcpy(dst->Mode, "MODE2/2352");
    }

    /* Every declared INDEX (including INDEX 02..99) is a disc-sector
     * position. Order is determined by INDEX number, not source line order.
     * No fixed 11-/12-sector gap assumptions are made. */
    for (i = 0; i < indexes.Count; ++i) {
        const RCD_DISC_CCD_INDEX *a = &indexes.Entries[i];
        DWORD endLba = a->Track < trackCount ?
                        (info[a->Track + 1].Index00Seen ?
                         info[a->Track + 1].Index00 :
                         info[a->Track + 1].Index01) : leadOut;
        if (a->Lba >= leadOut ||
            (a->Index >= 2 &&
             (a->Lba <= info[a->Track].Index01 || a->Lba >= endLba))) {
            printf("Invalid CCD: INDEX boundary for track %lu.\n", a->Track);
            free(indexes.Entries);
            return 0;
        }
        for (j = 0; j < indexes.Count; ++j) {
            const RCD_DISC_CCD_INDEX *b = &indexes.Entries[j];
            if (a->Track == b->Track &&
                ((a->Index < b->Index &&
                  (a->Lba > b->Lba ||
                   (a->Lba == b->Lba && !(a->Index == 0 && b->Index == 1)))) ||
                 (a->Index > b->Index &&
                  (a->Lba < b->Lba ||
                   (a->Lba == b->Lba && !(a->Index == 1 && b->Index == 0)))))) {
                printf("Invalid CCD: overlapping INDEX points in track %lu.\n", a->Track);
                free(indexes.Entries);
                return 0;
            }
        }
    }
    if (metadata != NULL) *metadata = indexes;
    else free(indexes.Entries);
    return 1;
}

static int RcdParseCcd(const char *ccdPath, RCD_CUE_DISC *disc)
{
    return RcdParseCcdEx(ccdPath, disc, NULL);
}

#ifndef RCD_CCD_PARSER_ONLY
static int RcdCcdIndexCompare(const void *left, const void *right)
{
    const RCD_DISC_CCD_INDEX *a = (const RCD_DISC_CCD_INDEX *)left;
    const RCD_DISC_CCD_INDEX *b = (const RCD_DISC_CCD_INDEX *)right;
    if (a->Track != b->Track) return a->Track < b->Track ? -1 : 1;
    if (a->Index != b->Index) return a->Index < b->Index ? -1 : 1;
    return 0;
}

/* v3 is strictly v1's working IMG layout plus a small appended descriptor.
 * On-demand SUB streaming uses a separate ring-0 file handle, never a RAM
 * image or a second input file in the CUE sector map. */
static int RcdBuildCcdDiscMap(const RCD_CUE_DISC *disc,
                             const RCD_CCD_METADATA *metadata, DWORD target,
                             BYTE **packetOut, DWORD *bytesOut)
{
    BYTE *base, *packet;
    RCD_DISC_MAP_HEADER *hdr;
    RCD_DISC_CCD_EXTRA *extra;
    RCD_CUE_FILE subInfo;
    char *extension;
    DWORD baseBytes, totalBytes, expectedSub;

    *packetOut = NULL;
    *bytesOut = 0;
    if (metadata == NULL || metadata->Count > RCD_CCD_MAX_INDEX_RECORDS ||
        !RcdBuildDiscMap(disc, target, &base, &baseBytes))
        return 0;
    if (disc->Files[0].SizeLow / 2352UL > 0xFFFFFFFFUL / 96UL) {
        free(base);
        puts("CCD: SUB offset exceeds the Win9x 32-bit file interface.");
        return 0;
    }
    expectedSub = (disc->Files[0].SizeLow / 2352UL) * 96UL;
    totalBytes = baseBytes + sizeof(RCD_DISC_CCD_EXTRA) +
                 metadata->Count * sizeof(RCD_DISC_CCD_INDEX);
    packet = (BYTE *)malloc(totalBytes);
    if (packet == NULL) {
        free(base);
        return 0;
    }
    memcpy(packet, base, baseBytes);
    free(base);
    ZeroMemory(packet + baseBytes, totalBytes - baseBytes);
    hdr = (RCD_DISC_MAP_HEADER *)packet;
    hdr->Version = RCD_DISC_MAP_VERSION_CCD;
    hdr->ImageType = RCD_IMAGE_TYPE_CCD;
    hdr->TotalBytes = totalBytes;
    extra = (RCD_DISC_CCD_EXTRA *)(packet + baseBytes);
    extra->IndexCount = metadata->Count;
    if (metadata->Count != 0)
        memcpy(extra + 1, metadata->Entries,
               metadata->Count * sizeof(RCD_DISC_CCD_INDEX));
    qsort(extra + 1, metadata->Count, sizeof(RCD_DISC_CCD_INDEX),
          RcdCcdIndexCompare);

    ZeroMemory(&subInfo, sizeof(subInfo));
    strcpy(subInfo.FullPath, disc->CuePath);
    extension = strrchr(subInfo.FullPath, '.');
    if (extension == NULL || _stricmp(extension, ".ccd") != 0) {
        free(packet);
        return 0;
    }
    strcpy(extension, ".sub");
    /* 98DDK's older Win32 headers do not define INVALID_FILE_ATTRIBUTES.
     * GetFileAttributesA still returns (DWORD)-1 on failure on Win95/98. */
    if (GetFileAttributesA(subInfo.FullPath) != 0xFFFFFFFFUL) {
        if (!RcdCueReadFileInfo(&subInfo) || subInfo.SizeHigh != 0 ||
            subInfo.SizeLow != expectedSub) {
            printf("Invalid CCD/SUB pair: SUB must contain %lu frames of 96 bytes.\n",
                   expectedSub / 96UL);
            free(packet);
            return 0;
        }
        strcpy(extra->SubPath, subInfo.FullPath);
        extra->SubBytes = expectedSub;
    }
    *packetOut = packet;
    *bytesOut = totalBytes;
    return 1;
}
#endif
