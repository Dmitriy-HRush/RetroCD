/* RetroCD 0.82gd3: shared RcdSubTraceCompleted. Both platform behaviors are preserved. */
#ifndef RCD_GD3_RCDSUBTRACECOMPLETED_H
#define RCD_GD3_RCDSUBTRACECOMPLETED_H
#if defined(RCD_GD3_BUS95) == defined(RCD_GD3_BUS98)
#error Select exactly one RCD_GD3_BUS95 / RCD_GD3_BUS98
#endif
static VOID
RcdSubTraceCompleted(UCHAR Target, PVOID Srb, NTSTATUS Result)
{
    PUCHAR p;
    PUCHAR cdb;
    PUCHAR reply;
    ULONG len, i, seq, slot, lastLba, currentLba;
    UCHAR status, track, requestKind;
    BOOLEAN capture;
    KIRQL oldIrql;
    RCD_AUDIO_MESSAGE snap;
    PRCD_SUB_TRACE_ENTRY ent;

    if (Srb == NULL || Target >= RCD_DT_UNIT_COUNT) return;
    p = (PUCHAR)Srb;
    if (p[RCD_SRB_CDB_LENGTH_OFFSET] < 10) return;
#if defined(RCD_GD3_BUS95)
    if (*(PUSHORT)p < RCD_SRB_CDB_OFFSET + RCD_SUB_CDB_BYTES) return;
#else /* RCD_GD3_BUS98 */
#endif
    cdb = p + RCD_SRB_CDB_OFFSET;
    if (cdb[0] != 0x42) return;

    RcdAudioSnapshot(Target, &snap);
    reply = (PUCHAR)RcdSrbDataBuffer(Srb);
    len = RcdSrbDataLength(Srb);
    if (reply == NULL || p[RCD_SRB_SCSI_STATUS_OFFSET] != RCD_SCSI_STATUS_GOOD)
        len = 0;
    if (len > RCD_SUB_REPLY_BYTES) len = RCD_SUB_REPLY_BYTES;

    status = (len >= 2) ? reply[1] : 0xFF;
    track = (len >= 7) ? reply[6] : 0xFF;
    requestKind = cdb[2] & 0x40;
    currentLba = snap.CurrentLba;

    KeAcquireSpinLock(&gRcdSubTraceLock, &oldIrql);
    ++gRcdSubTrace.TotalRequests;
    capture = (gRcdSubTrace.TotalCaptured == 0) ? TRUE : FALSE;
    lastLba = gRcdSubLastLba;
    if (status != gRcdSubLastStatus || track != gRcdSubLastTrack ||
        requestKind != gRcdSubLastRequestKind ||
        snap.Command != gRcdSubLastCommand ||
        snap.AudioStatus != gRcdSubLastAudioStatus ||
        snap.Sequence != gRcdSubLastSequence ||
        currentLba < lastLba || currentLba - lastLba >= 75UL)
        capture = TRUE;

    if (!capture) {
        ++gRcdSubTrace.TotalSkipped;
        KeReleaseSpinLock(&gRcdSubTraceLock, oldIrql);
        return;
    }

    seq = gRcdSubTrace.TotalCaptured + 1UL;
    slot = (seq - 1UL) % RCD_SUB_TRACE_SLOTS;
    ent = &gRcdSubTrace.Entries[slot];
    RtlZeroMemory(ent, sizeof(*ent));
    ent->Sequence = seq;
    ent->RequestNumber = gRcdSubTrace.TotalRequests;
    ent->Target = (ULONG)Target;
    ent->SnapshotSequence = snap.Sequence;
    ent->SnapshotCommand = snap.Command;
    ent->SnapshotAudioStatus = snap.AudioStatus;
    ent->SnapshotCurrentLba = currentLba;
    ent->SnapshotStartLba = snap.StartLba;
    ent->SnapshotEndLba = snap.EndLba;
    ent->NtStatus = (ULONG)Result;
    ent->SrbStatus = (ULONG)p[RCD_SRB_STATUS_OFFSET];
    ent->ScsiStatus = (ULONG)p[RCD_SRB_SCSI_STATUS_OFFSET];
    ent->ReplyLength = len;
    for (i = 0; i < RCD_SUB_CDB_BYTES; ++i) ent->Cdb[i] = cdb[i];
    for (i = 0; i < len; ++i) ent->Reply[i] = reply[i];
    gRcdSubTrace.TotalCaptured = seq;
    gRcdSubLastLba = currentLba;
    gRcdSubLastStatus = status;
    gRcdSubLastTrack = track;
    gRcdSubLastRequestKind = requestKind;
    gRcdSubLastCommand = snap.Command;
    gRcdSubLastAudioStatus = snap.AudioStatus;
    gRcdSubLastSequence = snap.Sequence;
    KeReleaseSpinLock(&gRcdSubTraceLock, oldIrql);
}
#endif
