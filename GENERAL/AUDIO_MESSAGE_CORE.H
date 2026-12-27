/* Shared audio mailbox state transitions. Caller owns synchronization.
 * Requires RCDDISC.H and ordinary DDK scalar types; no I/O or OS calls. */
#ifndef RCD_AUDIO_MESSAGE_CORE_H
#define RCD_AUDIO_MESSAGE_CORE_H
static VOID RcdAudioMessageReset(PRCD_AUDIO_MESSAGE m)
{
    ++m->Sequence;
    if (!m->Sequence) ++m->Sequence;
    m->Command = RCD_AUDIO_CMD_STOP;
    m->StartLba = m->EndLba = m->CurrentLba = 0;
    m->AudioStatus = RCD_AUDIO_ST_IDLE;
    /* Reset device audio settings on disc change, retain volume defaults
     * independent of whether the worker has started yet. */
    m->AudioChannel[0] = 1;
    m->AudioChannel[1] = 2;
    m->AudioChannel[2] = 0;
    m->AudioChannel[3] = 0;
    m->AudioVolume[0] = 255;
    m->AudioVolume[1] = 255;
    m->AudioVolume[2] = 0;
    m->AudioVolume[3] = 0;
    ++m->VolumeSequence;
    if (!m->VolumeSequence) ++m->VolumeSequence;
}
static VOID RcdAudioMessagePorts(PRCD_AUDIO_MESSAGE m,const UCHAR *Page)
{
    ULONG k;
    for (k = 0; k < 4; ++k) {
        m->AudioChannel[k] = Page[8 + 2*k] & 0x0F;
        m->AudioVolume[k]  = Page[9 + 2*k];
    }
    ++m->VolumeSequence;
    if (!m->VolumeSequence) ++m->VolumeSequence;
}
static VOID RcdAudioMessageCommand(PRCD_AUDIO_MESSAGE m,ULONG Command,ULONG Start,ULONG End)
{
    ++m->Sequence;
    if (!m->Sequence) ++m->Sequence;
    m->Command = Command;
    if (Command == RCD_AUDIO_CMD_PLAY) {
        m->StartLba = Start;
        m->EndLba = End;
        m->CurrentLba = Start;
        m->AudioStatus = RCD_AUDIO_ST_PLAYING;
    } else if (Command == RCD_AUDIO_CMD_STOP) {
        m->AudioStatus = RCD_AUDIO_ST_IDLE;
    } else if (Command == RCD_AUDIO_CMD_PAUSE && m->AudioStatus == RCD_AUDIO_ST_PLAYING) {
        m->AudioStatus = RCD_AUDIO_ST_PAUSED;
    } else if (Command == RCD_AUDIO_CMD_RESUME && m->AudioStatus == RCD_AUDIO_ST_PAUSED) {
        m->AudioStatus = RCD_AUDIO_ST_PLAYING;
    }
    /* Accepted transport is visible immediately. Old worker reports carry
     * the previous sequence and cannot overwrite the new state. */
}
static VOID RcdAudioMessageReport(PRCD_AUDIO_MESSAGE m,const RCD_AUDIO_MESSAGE *r)
{
    if (m->Sequence == r->Sequence &&
        (r->AudioStatus == RCD_AUDIO_ST_PLAYING ||
         r->AudioStatus == RCD_AUDIO_ST_PAUSED ||
         r->AudioStatus == RCD_AUDIO_ST_FINISHED ||
         r->AudioStatus == RCD_AUDIO_ST_FAILED ||
         r->AudioStatus == RCD_AUDIO_ST_IDLE)) {
        m->AudioStatus = r->AudioStatus;
        if (r->CurrentLba >= m->StartLba && r->CurrentLba <= m->EndLba)
            m->CurrentLba = r->CurrentLba;
    }
}
static BOOLEAN RcdAudioMsfToLba(const UCHAR *Cdb, ULONG Offset, PULONG Lba)
{
    ULONG m=Cdb[Offset], s=Cdb[Offset+1], f=Cdb[Offset+2], frames;
    if (s>=60 || f>=75 || m>90) return FALSE;
    frames = (m*60UL+s)*75UL+f;
    if (frames<150UL) return FALSE;
    *Lba=frames-150UL;
    return TRUE;
}

#endif
