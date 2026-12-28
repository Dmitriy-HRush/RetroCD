/* RetroCD D7: IOS/PDR boundary trace ABI.  32-bit DWORD fields only. */
#ifndef RCD_PDR_TRACE_H
#define RCD_PDR_TRACE_H
#define RCD_PDR_TRACE_MAGIC 0x37524450UL /* 'PDR7' in little endian */
#define RCD_PDR_TRACE_VERSION 1UL
#define RCD_PDR_TRACE_SLOTS 64UL
#define RCD_PDR_EVENT_REQUEST 1UL
#define RCD_PDR_EVENT_PROCESS 2UL
#define RCD_PDR_EVENT_COMPLETE 3UL
#define RCD_PDR_EVENT_AEP 4UL

typedef struct _RCD_PDR_TRACE_ENTRY {
    unsigned long Sequence;
    unsigned long Event;
    unsigned long IoPointer;
    unsigned long DcbPointer;
    unsigned long IorFunctionStatus;
    unsigned long IorFlags;
    unsigned long SrbFunction;
    unsigned long CdbOpcode;
    unsigned long SrbStatus;
    unsigned long ScsiStatus;
} RCD_PDR_TRACE_ENTRY;

typedef struct _RCD_PDR_TRACE_LOG {
    unsigned long Signature;
    unsigned long Version;
    unsigned long TotalLogged;
    unsigned long Filtered;
    RCD_PDR_TRACE_ENTRY Entries[RCD_PDR_TRACE_SLOTS];
} RCD_PDR_TRACE_LOG;
#endif
