/* RetroCD GENERAL: identical BUS95/BUS98 implementation, extracted from 0.82b.
 * Included directly at the original definition point in each BUS .C.
 * Keep the kernel/backend declarations and all OS-specific I/O outside. */
#ifndef RCD_GENERAL_RCD_BUS_SRB_CORE_H
#define RCD_GENERAL_RCD_BUS_SRB_CORE_H

static ULONG
RcdOpcodeBit(UCHAR Opcode)
{
    switch (Opcode) {
    case 0x00: return 0x00000001UL; /* TEST UNIT READY */
    case 0x03: return 0x00000002UL; /* REQUEST SENSE */
    case 0x12: return 0x00000004UL; /* INQUIRY */
    case 0x25: return 0x00000008UL; /* READ CAPACITY */
    case 0x28: return 0x00000010UL; /* READ(10) */
    case 0x43: return 0x00000020UL; /* READ TOC */
    case 0x46: return 0x00000040UL; /* GET CONFIGURATION */
    case 0x5A: return 0x00000080UL; /* MODE SENSE(10) */
    case 0xA8: return 0x00000100UL; /* READ(12) */
    case 0xBE: return 0x00000200UL; /* READ CD */
    default:   return 0x80000000UL;
    }
}

#include "SCSI_BYTES.H"

static ULONG
RcdSrbDataLength(PVOID Srb)
{
    return *((PULONG)((PUCHAR)Srb + RCD_SRB_DATA_LEN_OFFSET));
}

static VOID
RcdSetSrbDataLength(PVOID Srb, ULONG Length)
{
    *((PULONG)((PUCHAR)Srb + RCD_SRB_DATA_LEN_OFFSET)) = Length;
}

static PVOID
RcdSrbDataBuffer(PVOID Srb)
{
    return *((PVOID *)((PUCHAR)Srb + RCD_SRB_DATA_BUFFER_OFFSET));
}

#endif /* RCD_GENERAL_RCD_BUS_SRB_CORE_H */
