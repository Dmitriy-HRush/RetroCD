#ifndef RCDREAD_TRACE_CORE_H
#define RCDREAD_TRACE_CORE_H

/* DEV25 portable in-memory, bounded SCSI command trace. Callers hold
 * the probe spinlock; no allocation, file I/O, or SRB pointers here. */
static void
RcdReadTraceReset(RCD_READ_TRACE *Trace)
{
    unsigned char *p;
    unsigned long i;
    if (Trace == 0) return;
    p = (unsigned char *)Trace;
    for (i = 0; i < sizeof(*Trace); ++i) p[i] = 0;
    Trace->Version = RCD_READ_TRACE_VERSION;
    Trace->Enabled = 1;
}

static unsigned long
RcdReadTraceBegin(RCD_READ_TRACE *Trace, unsigned long Target,
                  const unsigned char *Cdb, unsigned char CdbLength,
                  unsigned long ModeBefore, unsigned long RequestedMode)
{
    RCD_READ_TRACE_ENTRY *e;
    unsigned long sequence, i;
    unsigned char opcode;
    if (Trace == 0 || !Trace->Enabled || Cdb == 0 || !CdbLength)
        return 0;
    opcode = Cdb[0];
    if ((opcode == 0x28 && CdbLength < 10) ||
        (opcode == 0x15 && CdbLength < 6) ||
        (opcode != 0x28 && opcode != 0x15))
        return 0;

    sequence = ++Trace->TotalEvents;
    e = &Trace->Events[(sequence - 1UL) % RCD_READ_TRACE_SLOTS];
    e->Sequence = sequence;
    e->Lba = 0xFFFFFFFFUL;
    e->Blocks = 0;
    e->ModeBefore = ModeBefore;
    e->RequestedMode = RequestedMode;
    e->ModeAfter = ModeBefore;
    e->FailureLba = 0xFFFFFFFFUL;
    e->NtStatus = 0;
    e->Opcode = opcode;
    e->Target = (unsigned char)Target;
    e->Phase = 0;
    e->SrbStatus = 0xFF;
    e->ScsiStatus = 0xFF;
    e->SenseKey = e->SenseAsc = e->SenseAscq = 0;
    for (i = 0; i < RCD_READ_TRACE_CDB_BYTES; ++i)
        e->Cdb[i] = i < CdbLength ? Cdb[i] : 0;

    if (opcode == 0x28) {
        ++Trace->TotalRead10;
        e->Lba = ((unsigned long)Cdb[2] << 24) |
                 ((unsigned long)Cdb[3] << 16) |
                 ((unsigned long)Cdb[4] << 8) | Cdb[5];
        e->Blocks = ((unsigned long)Cdb[7] << 8) | Cdb[8];
        if (ModeBefore == 2352UL) ++Trace->Raw2352Reads;
        else if (ModeBefore == 2048UL) ++Trace->Cooked2048Reads;
        else ++Trace->OtherReads;
    } else {
        ++Trace->TotalModeSelect;
    }
    return sequence;
}

static void
RcdReadTraceComplete(RCD_READ_TRACE *Trace, unsigned long Sequence,
                     unsigned long ModeAfter, unsigned long NtStatus,
                     unsigned char SrbStatus, unsigned char ScsiStatus,
                     unsigned char SenseKey, unsigned char SenseAsc,
                     unsigned char SenseAscq, unsigned long FailureLba,
                     unsigned char Async)
{
    RCD_READ_TRACE_ENTRY *e;
    RCD_READ_TRACE_ENTRY *dst;
    unsigned long count;
    if (Trace == 0 || Sequence == 0) return;
    e = &Trace->Events[(Sequence - 1UL) % RCD_READ_TRACE_SLOTS];
    if (e->Sequence != Sequence || e->Phase != 0) {
        ++Trace->LostCompletions;
        return;
    }
    /* For READ the data length is captured on admission. A later MODE
     * SELECT must not retroactively change the read's recorded mode. */
    e->ModeAfter = e->Opcode == 0x28 ? e->ModeBefore : ModeAfter;
    e->NtStatus = NtStatus;
    e->SrbStatus = SrbStatus;
    e->ScsiStatus = ScsiStatus;
    e->SenseKey = SenseKey;
    e->SenseAsc = SenseAsc;
    e->SenseAscq = SenseAscq;
    e->FailureLba = FailureLba;
    e->Phase = Async ? 2 : 1;
    ++Trace->Completed;
    if (SrbStatus != 0x01 || ScsiStatus != 0) {
        count = ++Trace->TotalFailures;
        dst = &Trace->Failures[(count - 1UL) %
                               RCD_READ_TRACE_FAILURE_SLOTS];
        *dst = *e;
    }
}

#endif
