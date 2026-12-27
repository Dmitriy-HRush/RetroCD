/* RetroCD 0.82gd3: shared RcdAudioLogCdb. Both platform behaviors are preserved. */
#ifndef RCD_GD3_RCDAUDIOLOGCDB_H
#define RCD_GD3_RCDAUDIOLOGCDB_H
#if defined(RCD_GD3_BUS95) == defined(RCD_GD3_BUS98)
#error Select exactly one RCD_GD3_BUS95 / RCD_GD3_BUS98
#endif
static ULONG
RcdAudioLogCdb(UCHAR Target, PUCHAR Cdb, ULONG CdbLength, ULONG ValidBytes)
{
    ULONG i;
    ULONG slot;
    ULONG bytes;
    ULONG sequence;
    KIRQL oldIrql;
    PRCD_AUDIO_CDB_ENTRY ent;

    switch (Cdb[0]) {
    case 0x42: /* READ SUB-CHANNEL -- polled many times per second.
                  * Keep AUDIOSTATE for live position; do not evict
                  * actual STOP/PLAY/EJECT commands from AUDIOLOG. */
        return 0UL;
    case 0x15: /* MODE SELECT (6): log unsuccessful parameter setup */
    case 0x1A: /* MODE SENSE (6) */
    case 0x1B: /* START STOP UNIT */
    case 0x2B: /* SEEK (10): Win95 MCI may use this to stop CDDA */
    case 0x43: /* READ TOC */
#if defined(RCD_GD3_BUS95)
    case 0x44: /* READ HEADER */
#else /* RCD_GD3_BUS98 */
#endif
    case 0x45: /* PLAY AUDIO (10) */
#if defined(RCD_GD3_BUS95)
    case 0x46: /* GET CONFIGURATION */
#else /* RCD_GD3_BUS98 */
#endif
    case 0x47: /* PLAY AUDIO MSF */
    case 0x48: /* PLAY AUDIO TRACK/INDEX */
    case 0x4A: /* GET EVENT STATUS NOTIFICATION */
    case 0x4B: /* PAUSE/RESUME */
    case 0x4E: /* STOP PLAY/SCAN */
    case 0x5A: /* MODE SENSE (10) */
    case 0xA5: /* PLAY AUDIO (12) */
#if defined(RCD_GD3_BUS95)
#else /* RCD_GD3_BUS98 */
    case 0xB9: /* READ CD MSF */
    case 0xBE: /* READ CD */
#endif
        break;
    default:
        return 0UL;
    }

    bytes = CdbLength;
    if (bytes > RCD_AUDIO_CDB_MAX) bytes = RCD_AUDIO_CDB_MAX;
    if (bytes > ValidBytes) bytes = ValidBytes;

    KeAcquireSpinLock(&gRcdAudioLogLock, &oldIrql);
    sequence = gRcdAudioLog.TotalSeen + 1UL;
    slot = (sequence - 1UL) % RCD_AUDIO_LOG_SLOTS;
    ent = &gRcdAudioLog.Entries[slot];
    RtlZeroMemory(ent, sizeof(*ent));
    ent->Sequence = sequence;
    ent->Target = (ULONG)Target;
    ent->CdbLength = bytes;
    for (i = 0; i < RCD_AUDIO_CDB_MAX; i++)
        ent->Cdb[i] = (i < bytes) ? Cdb[i] : 0;
    gRcdAudioLog.TotalSeen = sequence;
    KeReleaseSpinLock(&gRcdAudioLogLock, oldIrql);
    return sequence;
}
#endif
