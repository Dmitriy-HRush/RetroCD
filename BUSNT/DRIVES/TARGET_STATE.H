#ifndef RCD09_STATE_H
#define RCD09_STATE_H
typedef struct _RCD09_PROBE {
    ULONG Enabled,InquiryEnabled,InquiryDisabled,Commands;
    UCHAR Key,Asc;
} RCD09_PROBE;

/* Called once at HwInitialize, never on a bus reset. */
static VOID Rcd09Boot(RCD09_PROBE *probe)
{
    probe->Enabled=1;
    probe->InquiryEnabled=probe->InquiryDisabled=probe->Commands=0;
    probe->Key=probe->Asc=0;
}

#endif
