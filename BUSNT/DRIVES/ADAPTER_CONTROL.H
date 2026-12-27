/* Experimental NT09 adapter control. x86 SRB_IO_CONTROL header plus payload.
 * No pointers or compiler-specific packing; shared by miniport and VC5 CLI. */
#ifndef RCD09_WIRE_H
#define RCD09_WIRE_H
#define RCD09_TARGET 1
#define RCD09_SIGNATURE "RCDNT09A"
#define RCD09_VERSION 2UL
#define RCD09_QUERY 1UL
#define RCD09_ENABLE 2UL
#define RCD09_DISABLE 3UL
#define RCD09_ACK 0x09000201UL
#define RCD09_PENDING 0xFFFFFFFFUL
#define RCD09_PRIMARY_ID "RETROCD Virtual CD-ROM  "
#define RCD09_SECOND_ID "RETROCD Virtual CD-ROM 2"
#define RCD09_THIRD_ID "RETROCD Virtual CD-ROM 3"
#define RCD09_FOURTH_ID "RETROCD Virtual CD-ROM 4"
#define RCD09_PROBE_ID "RETROCD NT09 Probe CD   "
typedef struct _RCD09_CONTROL {
    ULONG HeaderLength;
    UCHAR Signature[8];
    ULONG Timeout,ControlCode,ReturnCode,Length;
    ULONG Version,Enabled,InquiryEnabled,InquiryDisabled,Commands;
} RCD09_CONTROL;
#define RCD09_HEADER_BYTES 28UL
#define RCD09_PAYLOAD_BYTES 20UL
typedef char Rcd09WireSize[(sizeof(RCD09_CONTROL)==48)?1:-1];
#endif
