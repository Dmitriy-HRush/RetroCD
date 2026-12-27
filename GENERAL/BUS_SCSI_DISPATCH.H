/* RetroCD 0.82gd2 - common Win95/Win98 SCSI/MMC command dispatcher.
 * Extracted from the working 0.82b GENERAL dev1 with no behavior change.
 * OS-specific original statements remain behind compile-time branches,
 * including MODE SENSE(6), 2352-byte availability and diagnostic counters.
 * This file must be included at the original RcdHandleScsi definition site.
 * Never include it in a standalone translation unit or user-mode EXE. */
#ifndef RCD_GENERAL_BUS_SCSI_DISPATCH_H
#define RCD_GENERAL_BUS_SCSI_DISPATCH_H
#include "SCSI_REPLIES.H"
#include "MODE_BLOCK_SELECT.H"
#include "CD_SPEED.H"
#include "MMC_MODE.H"
#include "MMC_COMMANDS.H"
#if defined(RCD_GENERAL_BUS95) && defined(RCD_GENERAL_BUS98)
#error Both BUS95 and BUS98 selected
#endif
#if !defined(RCD_GENERAL_BUS95) && !defined(RCD_GENERAL_BUS98)
#error Select either RCD_GENERAL_BUS95 or RCD_GENERAL_BUS98
#endif

/* MMC current speed is per-drive, independent of DPM timing. */
static USHORT
RcdMode2aCurrentReadSpeedKbps(PRCD_UNIT_STATE unit, ULONG maxKbps)
{
    return RcdMmcCurrentReadSpeedKbps(unit->ReadSpeedKbps, maxKbps);
}

static NTSTATUS
RcdHandleScsi(PVOID Srb, UCHAR Target)
{
    static UCHAR inquiry[36] =
        RCD_CD_INQUIRY_BYTES("Generic ", "CD-ROM          ", "1.0 ");
    PUCHAR cdb;
    UCHAR opcode;
    PUCHAR data;
    ULONG alloc;
    ULONG lba;
    ULONG blocks;
    ULONG sectors;
    UCHAR response[64];
    ULONG length;
    UCHAR page;
    PRCD_UNIT_STATE unit;

    if (Target >= RCD_DT_UNIT_COUNT || !gRcdUnits[Target].Active) {
        return STATUS_NO_SUCH_DEVICE;
    }

    unit = &gRcdUnits[Target];
    cdb = (PUCHAR)Srb + RCD_SRB_CDB_OFFSET;
    opcode = cdb[0];

    gRcdBusContext.LastOpcode = opcode;
    gRcdBusContext.SeenOpcodeMask |= RcdOpcodeBit(opcode);
    unit->LastOpcode = opcode;
    unit->LastIrql = (ULONG)KeGetCurrentIrql();

    switch (opcode) {
    case 0x00:
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 6) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
        {
            UCHAR asc=RcdMmcMediaAsc(unit->UnitAttention,unit->MediaPresent);
            if(asc==RCD_MMC_MEDIA_CHANGED){
                unit->UnitAttention=0;
                RcdScsiCheckUnit(Srb,Target,0x06,asc,0);
                return STATUS_UNSUCCESSFUL;
            }
            if(asc){
                RcdScsiCheckUnit(Srb,Target,0x02,asc,0);
                return STATUS_DEVICE_NOT_READY;
            }
            RcdScsiSuccess(Srb,0);
            return STATUS_SUCCESS;
        }

    case 0x03:
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 6) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        data = (PUCHAR)RcdSrbDataBuffer(Srb);
        alloc = cdb[4];
        length = RcdSrbDataLength(Srb);
        length = RcdScsiReplyLength(RCD_MMC_SENSE_BYTES,length,alloc);
        if(length && !data){
            RcdScsiCheckUnit(Srb,Target,0x05,RCD_MMC_BAD_FIELD,0);
            return STATUS_INVALID_PARAMETER;
        }
        RcdFillSenseEx(data, length, unit->SenseKey, unit->SenseAsc,
                       unit->SenseAscq, unit->SenseInformationValid,
                       unit->SenseInformationLba);
        RcdScsiSuccess(Srb, length);
        RcdRememberUnitSense(Target, 0, 0, 0);
        return STATUS_SUCCESS;

    case 0x12:
        if (!RcdScsiInquiryValid(cdb, ((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET])) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        RcdCopyScsiData(Srb, inquiry, sizeof(inquiry), cdb[4]);
        return STATUS_SUCCESS;

#if defined(RCD_GENERAL_BUS95)
    case 0x15: /* MODE SELECT (6): block descriptor or audio ports */
#else /* RCD_GENERAL_BUS98 */
    case 0x15: /* MODE SELECT (6): legacy block descriptor or audio ports */
#endif
        {
            PUCHAR params;
            ULONG paramLength, offset;
            unsigned int asc;
            PUCHAR audioPage;
            /* PF must be set; saving parameters across resets (SP) isn't
             * implemented. Check list bounds before dereferencing. */
            if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 6 ||
                !(cdb[1] & 0x10) || (cdb[1] & 0x01)) {
                RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
                return STATUS_INVALID_PARAMETER;
            }
            if (!unit->MediaPresent) {
                RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
                return STATUS_DEVICE_NOT_READY;
            }
            params = (PUCHAR)RcdSrbDataBuffer(Srb);
            paramLength = cdb[4];
            if (!params || paramLength < 12 ||
                RcdSrbDataLength(Srb) < paramLength) {
                RcdScsiCheckUnit(Srb, Target, 0x05, 0x1A, 0);
                return STATUS_INVALID_PARAMETER;
            }
            if (paramLength == 12 && params[3] == 8) {
                ULONG blockLength;
                /* Preserve block-only vs audio-page distinction. Avoid
                 * querying raw geometry unless a valid 2352 request. */
                asc = RcdModeBlockSelect6(cdb[1], params, paramLength, 1, &blockLength);
                if (!asc && blockLength == 2352UL &&
                    !RcdRawBlockAvailable(unit))
                    asc = 0x26;
                if (asc) {
                    RcdScsiCheckUnit(Srb, Target, 0x05, (UCHAR)asc, 0);
                    return STATUS_INVALID_PARAMETER;
                }
                unit->ReadBlockBytes = blockLength;
                RcdScsiSuccess(Srb, 0);
                return STATUS_SUCCESS;
            }
            asc = RcdMmcAudioSelect6(params, paramLength, &offset);
            if (asc) {
                RcdScsiCheckUnit(Srb, Target, 0x05, (UCHAR)asc, 0);
                return STATUS_INVALID_PARAMETER;
            }
            audioPage = params + offset;
            RcdAudioSetPorts(Target, audioPage);
            RcdScsiSuccess(Srb, 0);
            return STATUS_SUCCESS;
        }

    case 0x1A: /* MODE SENSE (6) */
        if (!RcdMmcModeCdbValid(cdb,((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET])) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        page = cdb[2] & 0x3F;
        if (page == 0x2A || page == 0x0E) {
            ULONG blockLength=unit->ReadBlockBytes ? unit->ReadBlockBytes : RCD_SECTOR_SIZE;
            UCHAR pc=cdb[2]&0xC0;
            RCD_AUDIO_MESSAGE snapshot;
            if (page == 0x0E && !unit->MediaPresent) {
                RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
                return STATUS_DEVICE_NOT_READY;
            }
#if defined(RCD_GENERAL_BUS95)
            if(page==0x0E)blockLength=2048;
#endif
            length=RcdMmcModeHeader(response,0,!(cdb[1]&8),blockLength);
            if(page==0x2A)
                length+=RcdMmcMode2a(response+length,pc,unit->ReadSpeedKbps,0);
            else {
                if(pc!=0x40 && pc!=0x80)RcdAudioSnapshot(Target,&snapshot);
                length+=RcdMmcModeAudio(response+length,pc,snapshot.AudioChannel,snapshot.AudioVolume);
            }
        } else length=RcdMmcModeHeader(response,0,0,0);
        RcdMmcModeFinish(response,0,length);
        RcdCopyScsiData(Srb,response,length,cdb[4]);
        return STATUS_SUCCESS;

    case 0x42: { /* READ SUB-CHANNEL, current-position format 1 */
        RCD_AUDIO_MESSAGE snap;
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 10) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        if ((cdb[2] & 0x40) && cdb[3] != 1) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0x00);
            return STATUS_INVALID_PARAMETER;
        }
        RtlZeroMemory(response, sizeof(response));
        RcdAudioSnapshot(Target, &snap);
        response[1] = (UCHAR)(snap.AudioStatus ? snap.AudioStatus : RCD_AUDIO_ST_IDLE);
        if (cdb[2] & 0x40) {
            ULONG positionLba = 0;
            UCHAR positionTrack = 1;
            UCHAR positionControl = 0x14; /* data track by default */
            /* Choose a stable idle position: first AUDIO track if present.
             * No PLAY operation is falsely reported here.
             */
            if (unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
                unit->DiscMap != NULL &&
                unit->DiscMapBytes >= sizeof(RCD_DISC_MAP_HEADER)) {
                PRCD_DISC_MAP_HEADER hdr;
                PRCD_DISC_FILE_DESC files;
                PRCD_DISC_TRACK_DESC tracks;
                ULONG i;
                hdr = (PRCD_DISC_MAP_HEADER)unit->DiscMap;
                if (hdr->Signature == RCD_DISC_MAP_SIGNATURE &&
                    hdr->TrackCount > 0 &&
                    hdr->TrackCount <= RCD_DISC_MAP_MAX_TRACKS &&
                    hdr->FileCount <= RCD_DISC_MAP_MAX_FILES &&
                    unit->DiscMapBytes >= sizeof(*hdr) +
                        hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
                        hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC)) {
                    files = (PRCD_DISC_FILE_DESC)((PUCHAR)hdr + sizeof(*hdr));
                    tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)files +
                             hdr->FileCount * sizeof(*files));
                    positionTrack = (UCHAR)tracks[0].Number;
                    positionControl = (tracks[0].Flags & RCD_TRACK_FLAG_AUDIO) ? 0x10 : 0x14;
                    positionLba = tracks[0].DiscStartLba;
                    for (i = 0; i < hdr->TrackCount; ++i) {
                        if (tracks[i].Flags & RCD_TRACK_FLAG_AUDIO) {
                            positionTrack = (UCHAR)tracks[i].Number;
                            positionControl = 0x10;
                            positionLba = tracks[i].DiscStartLba;
                            break;
                        }
                    }
                }
            }
            {
                if (snap.StartLba < snap.EndLba &&
                    snap.CurrentLba >= snap.StartLba && snap.CurrentLba <= snap.EndLba &&
                    unit->DiscMap != NULL && unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
                    PRCD_DISC_MAP_HEADER hdr = (PRCD_DISC_MAP_HEADER)unit->DiscMap;
                    if (hdr->Signature == RCD_DISC_MAP_SIGNATURE &&
                        hdr->FileCount <= RCD_DISC_MAP_MAX_FILES &&
                        hdr->TrackCount <= RCD_DISC_MAP_MAX_TRACKS &&
                        unit->DiscMapBytes >= sizeof(*hdr) +
                          hdr->FileCount * sizeof(RCD_DISC_FILE_DESC) +
                          hdr->TrackCount * sizeof(RCD_DISC_TRACK_DESC)) {
                        PRCD_DISC_TRACK_DESC tracks;
                        ULONG k;
                        tracks = (PRCD_DISC_TRACK_DESC)((PUCHAR)hdr + sizeof(*hdr) +
                                         hdr->FileCount*sizeof(RCD_DISC_FILE_DESC));
                        positionLba = snap.CurrentLba;
                        for (k=0; k<hdr->TrackCount; k++) {
                            if (tracks[k].DiscStartLba > positionLba) break;
                            positionTrack = (UCHAR)tracks[k].Number;
                            positionControl = (tracks[k].Flags & RCD_TRACK_FLAG_AUDIO) ? 0x10 : 0x14;
                        }
                    }
                }
            }
            if (unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI &&
                unit->DiscMap!=NULL) {
                RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)unit->DiscMap;
                ULONG i;
                positionTrack=1;
                positionControl=0x14;
                positionLba=0;
                for (i=rt->AudioMap.Disc?0:1;i<rt->Disc->TrackCount;++i)
                    if (rt->Disc->Tracks[i].Audio) {
                        positionTrack=(UCHAR)rt->Disc->Tracks[i].Number;
                        positionControl=0x10;
                        positionLba=rt->AudioMap.Disc?
                            rt->Disc->Tracks[i].Index01Lba:rt->Disc->Tracks[i].DiscLba;
                        break;
                    }
                if (snap.StartLba<snap.EndLba &&
                    snap.CurrentLba>=snap.StartLba &&
                    snap.CurrentLba<=snap.EndLba) {
                    positionLba=snap.CurrentLba;
                    if(rt->AudioMap.Disc && positionLba>=rt->Disc->LeadOutLba)
                        positionLba=rt->Disc->LeadOutLba-1;
                    for (i=0;i<rt->Disc->TrackCount;++i) {
                        const RCD_MDX_MULTI_TRACK *t=&rt->Disc->Tracks[i];
                        if (RcdMultiLogicalStart(rt,i)>positionLba) break;
                        positionTrack=(UCHAR)t->Number;
                        positionControl=t->Audio?0x10:0x14;
                    }
                }
            }
            response[3] = 12; /* bytes following the subchannel header */
            response[4] = 1; /* Current Position format */
            response[5] = positionControl;
            response[6] = positionTrack;
            response[7] = unit->DiscMap != NULL ?
                RcdCcdIndexAt((PRCD_DISC_MAP_HEADER)unit->DiscMap,
                              unit->DiscMapBytes, positionTrack, positionLba) : 1;
            if(unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI && unit->DiscMap){
                RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME*)unit->DiscMap;
                if(rt->AudioMap.Disc && positionTrack &&
                   positionTrack<=rt->Disc->TrackCount)
                    response[7]=(UCHAR)(positionLba<rt->Disc->Tracks[positionTrack-1].Index01Lba?0:1);
            }
            if (cdb[1] & 0x02) {
                RcdLbaToMsf(positionLba, response + 8);
                /* Index-relative position in MSF (no +150 lead-in offset). */
                {
                    ULONG rel = 0, i;
                    if (unit->DiscMap != NULL && unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN) {
                        PRCD_DISC_MAP_HEADER hdr=(PRCD_DISC_MAP_HEADER)unit->DiscMap;
                        if (hdr->Signature == RCD_DISC_MAP_SIGNATURE &&
                            hdr->FileCount <= RCD_DISC_MAP_MAX_FILES &&
                            hdr->TrackCount <= RCD_DISC_MAP_MAX_TRACKS &&
                            unit->DiscMapBytes >= sizeof(*hdr) +
                               hdr->FileCount*sizeof(RCD_DISC_FILE_DESC) +
                               hdr->TrackCount*sizeof(RCD_DISC_TRACK_DESC)) {
                            PRCD_DISC_TRACK_DESC tr=(PRCD_DISC_TRACK_DESC)((PUCHAR)hdr + sizeof(*hdr) +
                                                   hdr->FileCount*sizeof(RCD_DISC_FILE_DESC));
                            for (i=0;i<hdr->TrackCount;i++)
                                if ((UCHAR)tr[i].Number==positionTrack && positionLba>=tr[i].DiscStartLba) {
                                    rel=positionLba-tr[i].DiscStartLba;
                                    break;
                                }
                        }
                    }
                    if (unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI &&
                        unit->DiscMap!=NULL) {
                        RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)unit->DiscMap;
                        for (i=0;i<rt->Disc->TrackCount;++i) {
                            ULONG start=rt->AudioMap.Disc?
                                rt->Disc->Tracks[i].Index01Lba:rt->Disc->Tracks[i].DiscLba;
                            if (rt->Disc->Tracks[i].Number==positionTrack &&
                                positionLba>=start) {
                                rel=positionLba-start;
                                break;
                            }
                        }
                    }
                    response[12]=0;
                    response[13]=(UCHAR)(rel/4500UL);
                    response[14]=(UCHAR)((rel/75UL)%60UL);
                    response[15]=(UCHAR)(rel%75UL);
                }
            } else {
                RcdPutBe32(response + 8, positionLba);
                {
                    PRCD_DISC_MAP_HEADER hdr = (PRCD_DISC_MAP_HEADER)unit->DiscMap;
                    ULONG rel = 0, i;
                    if (unit->DiscMap != NULL &&
                        unit->MountedImageType == RCD_IMAGE_TYPE_CUE_BIN &&
                        hdr->Signature == RCD_DISC_MAP_SIGNATURE &&
                        hdr->FileCount <= RCD_DISC_MAP_MAX_FILES &&
                        hdr->TrackCount <= RCD_DISC_MAP_MAX_TRACKS &&
                        unit->DiscMapBytes >= sizeof(*hdr) +
                            hdr->FileCount*sizeof(RCD_DISC_FILE_DESC)+
                            hdr->TrackCount*sizeof(RCD_DISC_TRACK_DESC)) {
                        PRCD_DISC_TRACK_DESC tr=(PRCD_DISC_TRACK_DESC)((PUCHAR)hdr + sizeof(*hdr) +
                                            hdr->FileCount*sizeof(RCD_DISC_FILE_DESC));
                        for (i=0;i<hdr->TrackCount;i++)
                            if ((UCHAR)tr[i].Number==positionTrack && positionLba>=tr[i].DiscStartLba) {
                                rel=positionLba-tr[i].DiscStartLba;
                                break;
                            }
                    }
                    if (unit->MountedImageType==RCD_IMAGE_TYPE_MDX_MULTI &&
                        unit->DiscMap!=NULL) {
                        RCD_MDX_MULTI_RUNTIME *rt=(RCD_MDX_MULTI_RUNTIME *)unit->DiscMap;
                        for (i=0;i<rt->Disc->TrackCount;++i) {
                            ULONG start=rt->AudioMap.Disc?
                                rt->Disc->Tracks[i].Index01Lba:rt->Disc->Tracks[i].DiscLba;
                            if (rt->Disc->Tracks[i].Number==positionTrack &&
                                positionLba>=start) {
                                rel=positionLba-start;
                                break;
                            }
                        }
                    }
                    RcdPutBe32(response+12,rel);
                }
            }
            length = 16;
            alloc = RcdGetBe16(cdb + 7);
            if (alloc >= 16 && RcdBusHasSubAt(unit,positionLba) &&
                RcdSrbDataBuffer(Srb) != NULL &&
                RcdSrbDataLength(Srb) >= 16)
                return RcdQueueAsyncSubPosition(Srb, Target, positionLba,
                                                 response, (BOOLEAN)((cdb[1] & 2) != 0));
            if (alloc >= 16 && RcdSrbDataBuffer(Srb) != NULL &&
                RcdSrbDataLength(Srb) >= 16)
                RcdQRecordCcd(Target, positionLba, positionTrack, response[7]);
        } else {
            length = 4;
        }
        alloc = RcdGetBe16(cdb + 7);
        if (alloc == 0) {
            RcdScsiSuccess(Srb, 0);
            return STATUS_SUCCESS;
        }
        RcdCopyScsiData(Srb, response, length, alloc);
        return STATUS_SUCCESS;

    }

    case 0x1B: /* START STOP UNIT: STOP or tray eject. */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 6) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
        /* START=0 with LOEJ=0 stops audio; LOEJ=1 ejects media.
         * Real file closure must run in the existing PASSIVE_LEVEL worker,
         * not synchronously in the IOS callback. */
        if ((cdb[4] & 0x03) == 0x02) {
            if (!unit->MediaPresent) {
                RcdScsiSuccess(Srb, 0);
                return STATUS_SUCCESS;
            }
#if defined(RCD_GENERAL_BUS98) || defined(RCD_GENERAL_BUS95)
            if (gRcdPreventRemoval[Target] != 0) {
                /* ASC/ASCQ 53/02: medium removal prevented. Manual
                 * -u/-r is deliberately an explicit user override. */
                RcdScsiCheckUnit(Srb, Target, 0x05, 0x53, 0x02);
                return STATUS_DEVICE_BUSY;
            }
#endif
            if (!RcdQueueScsiEject(Target)) {
                RcdScsiCheckUnit(Srb, Target, 0x02, 0x04, 0);
                return STATUS_DEVICE_NOT_READY;
            }
        } else if ((cdb[4] & 0x03) == 0x00) {
            /* Worker receives STOP asynchronously, if registered. */
            (VOID)RcdAudioEnqueue(Target, RCD_AUDIO_CMD_STOP, 0, 0);
        }
        RcdScsiSuccess(Srb, 0);
        return STATUS_SUCCESS;

    case 0x1E: /* PREVENT/ALLOW MEDIUM REMOVAL */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 6) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS98) || defined(RCD_GENERAL_BUS95)
        /* Support ordinary PREVENT=0/1; persistent lock values 2/3
         * are not implemented and must not be silently acknowledged. */
        if ((cdb[4] & 0xFE) != 0) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0x00);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS98)
        if (!RcdScsiSetPreventRemoval98(Target, (BOOLEAN)(cdb[4] & 1))) {
#else
        if (!RcdScsiSetPreventRemoval95(Target, (BOOLEAN)(cdb[4] & 1))) {
#endif
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x04, 0);
            return STATUS_DEVICE_BUSY;
        }
#endif
        RcdScsiSuccess(Srb, 0);
        return STATUS_SUCCESS;

    case 0x25:
        if (!unit->MediaPresent || unit->SectorCount == 0) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        if (!RcdScsiCapacity10Valid(cdb, ((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET])) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        RcdBuildCapacity10(response, unit->SectorCount,
            unit->ReadBlockBytes ? unit->ReadBlockBytes : RCD_SECTOR_SIZE);
        RcdCopyScsiData(Srb, response, 8, 8);
        return STATUS_SUCCESS;

    case 0xBB: /* SET CD SPEED (MMC): accept and track per virtual drive. */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 12) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
            return STATUS_DEVICE_NOT_READY;
        }
        RcdMmcSetCdSpeed(cdb, ((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET],
                         &unit->ReadSpeedKbps);
        RcdScsiSuccess(Srb, 0);
        return STATUS_SUCCESS;

    case 0x28:
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 10) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS95)
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.ReadCdbCount++;
#endif
#else /* RCD_GENERAL_BUS98 */
#endif
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        lba = RcdGetBe32(cdb + 2);
        blocks = RcdGetBe16(cdb + 7);
        return RcdSubmitReadSync(Srb, Target, lba, blocks,
                     unit->ReadBlockBytes ? unit->ReadBlockBytes : RCD_SECTOR_SIZE);

    case 0x43:
        return RcdReadDiscToc(unit, Srb, cdb, Target);

    case 0x46:
        if (!RcdScsiConfigurationValid(((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET])) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
        length = RcdBuildCdConfiguration(response);
        alloc = RcdGetBe16(cdb + 7);
        RcdCopyScsiData(Srb, response, length, alloc);
        return STATUS_SUCCESS;

    case 0x5A:
        if (!RcdMmcModeCdbValid(cdb,((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET])) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS95)
#else /* RCD_GENERAL_BUS98 */
        /* DEV24: CCD-specific, DT-observed capabilities response.
         * Preserve the baseline for all other media and MODE SENSE(6).
         * The SCSI copy helper handles CDB allocation-length clipping. */
#endif
        if ((cdb[2] & 0x3F) == 0x2A && RcdIsMountedCcd(unit)) {
            length = RcdCcdMode2aEncodePc(response, sizeof(response), cdb[2]&0xC0);
            if ((cdb[2] & 0xC0) == 0)
                RcdPutBe16(response + 22,
                    RcdMode2aCurrentReadSpeedKbps(unit, 0x1600));
            alloc = RcdGetBe16(cdb + 7);
            RcdCopyScsiData(Srb, response, length, alloc);
            return STATUS_SUCCESS;
        }
        page = cdb[2] & 0x3F;
        length=RcdMmcModeHeader(response,1,0,0);
        if(page==0x2A || page==0x3F)
            length+=RcdMmcMode2a(response+length,cdb[2]&0xC0,unit->ReadSpeedKbps,0);
        RcdMmcModeFinish(response,1,length);
        alloc = RcdGetBe16(cdb + 7);
        RcdCopyScsiData(Srb, response, length, alloc);
        return STATUS_SUCCESS;

    case 0xA8:
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 12) {
            RcdScsiCheckUnit(Srb, Target, 0x05, 0x24, 0);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS95)
#if RCD_071_PERF_DIAGNOSTICS
        gRcdDiag.ReadCdbCount++;
#endif
#else /* RCD_GENERAL_BUS98 */
#endif
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        lba = RcdGetBe32(cdb + 2);
        blocks = RcdGetBe32(cdb + 6);
        return RcdSubmitReadSync(Srb, Target, lba, blocks,
                     unit->ReadBlockBytes ? unit->ReadBlockBytes : RCD_SECTOR_SIZE);

    case 0x45: /* PLAY AUDIO(10) */
    case 0x47: /* PLAY AUDIO MSF */
        {
            unsigned int asc;
            if (!unit->MediaPresent) {
                RcdScsiCheckUnit(Srb, Target, 0x02, RCD_MMC_NO_MEDIA, 0);
                return STATUS_DEVICE_NOT_READY;
            }
            asc=RcdMmcPlayRange(cdb,((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET],&lba,&blocks);
            if(asc==1){RcdScsiSuccess(Srb,0);return STATUS_SUCCESS;}
            if(asc){
                RcdScsiCheckUnit(Srb,Target,0x05,(UCHAR)asc,0);
                return STATUS_INVALID_PARAMETER;
            }
            if(!RcdAudioIsArea(unit,lba,blocks)){
                RcdScsiCheckUnit(Srb,Target,0x05,RCD_MMC_ILLEGAL_TRACK,0);
                return STATUS_INVALID_PARAMETER;
            }
            if(!RcdAudioEnqueue(Target,RCD_AUDIO_CMD_PLAY,lba,blocks)){
                RcdScsiCheckUnit(Srb,Target,0x02,0x04,0);
                return STATUS_DEVICE_NOT_READY;
            }
            RcdScsiSuccess(Srb,0);
            return STATUS_SUCCESS;
        }

    case 0x4B: /* PAUSE/RESUME, bit0 of CDB byte 8 */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 10) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0);
            return STATUS_DEVICE_NOT_READY;
        }
        if (!RcdAudioEnqueue(Target,(cdb[8]&1) ? RCD_AUDIO_CMD_RESUME : RCD_AUDIO_CMD_PAUSE,0,0)) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x04, 0);
            return STATUS_DEVICE_NOT_READY;
        }
        RcdScsiSuccess(Srb,0);
        return STATUS_SUCCESS;

    case 0x4E: /* STOP PLAY/SCAN */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 10) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
        (VOID)RcdAudioEnqueue(Target,RCD_AUDIO_CMD_STOP,0,0);
        RcdScsiSuccess(Srb,0);
        return STATUS_SUCCESS;

    case 0x2B: /* SEEK (10): terminates an active CD-Audio play. */
        if (((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET] < 10) {
            RcdScsiCheckUnit(Srb, Target, 0x05, RCD_MMC_BAD_FIELD, 0);
            return STATUS_INVALID_PARAMETER;
        }
        /* The Win95 CD-Audio MCI path uses SEEK for stopping.
         * No physical head exists, so the only required action for
         * this experimental version is to stop any active audio.
         * Do not read from the image or block the IOS callback. */
        if (!unit->MediaPresent) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        (VOID)RcdAudioEnqueue(Target, RCD_AUDIO_CMD_STOP, 0, 0);
        RcdScsiSuccess(Srb, 0);
        return STATUS_SUCCESS;

    case 0xB9: { /* READ CD MSF: cooked 2048-byte data-sector subset. */
        ULONG code;
        if (!unit->MediaPresent || unit->SectorCount == 0) {
            RcdScsiCheckUnit(Srb, Target, 0x02, 0x3A, 0x00);
            return STATUS_DEVICE_NOT_READY;
        }
        code = RcdReadCdMsfDecode(cdb,
                      ((PUCHAR)Srb)[RCD_SRB_CDB_LENGTH_OFFSET],
                      unit->SectorCount, &lba, &blocks);
        if (code != RCD_MSF_DATA_OK) {
            RcdScsiCheckUnit(Srb, Target, 0x05,
                      (UCHAR)(code == RCD_MSF_DATA_BAD_ADDRESS ? 0x21 : 0x24), 0x00);
            return STATUS_INVALID_PARAMETER;
        }
#if defined(RCD_GENERAL_BUS95)
        /* Reuse the existing Win95 ring-0 deferred data path. */
#else /* RCD_GENERAL_BUS98 */
        /* Uses the established deferred read, sense and IOS completion
         * lifecycle. Never issue image file I/O on the SCSI callback. */
        /* B9h explicitly requests 2048 user-data bytes independent of
         * legacy READ(10) block length selected with MODE SELECT(6). */
#endif
        return RcdSubmitReadSync(Srb, Target, lba, blocks, RCD_SECTOR_SIZE);
    }

    default:
        RcdScsiCheckUnit(Srb, Target, 0x05, 0x20, 0x00);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}
#endif /* RCD_GENERAL_BUS_SCSI_DISPATCH_H */
