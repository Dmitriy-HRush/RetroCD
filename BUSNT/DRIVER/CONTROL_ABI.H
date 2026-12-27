/* Fixed-size buffered control protocol; no pointers or user paths. */
#ifndef RCD_NT04_CTL_H
#define RCD_NT04_CTL_H
#define RCD04_ABI 2UL
#define RCD04_SLOT_COUNT 4UL
#define RCD04_PATH_CHARS 260
/* CD-ROM geometry cap: binary MSF minute must fit in one byte. */
#define RCD04_MAX_SECTORS (256UL*4500UL-151UL)
#define RCD04_STATUS 0UL
#define RCD04_MOUNT 1UL
#define RCD04_UNMOUNT 2UL
#define RCD04_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN,0x801,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
#define RCD04_WIN32 "\\\\.\\RetroCDNT"
#define RCD04_DEVICE L"\\Device\\RetroCDNT"
#define RCD04_LINK L"\\DosDevices\\RetroCDNT"
#define RCD04_WIN32_SECOND "\\\\.\\RetroCDNT1"
#define RCD04_DEVICE_SECOND L"\\Device\\RetroCDNT1"
#define RCD04_LINK_SECOND L"\\DosDevices\\RetroCDNT1"
#define RCD04_WIN32_THIRD "\\\\.\\RetroCDNT2"
#define RCD04_DEVICE_THIRD L"\\Device\\RetroCDNT2"
#define RCD04_LINK_THIRD L"\\DosDevices\\RetroCDNT2"
#define RCD04_WIN32_FOURTH "\\\\.\\RetroCDNT3"
#define RCD04_DEVICE_FOURTH L"\\Device\\RetroCDNT3"
#define RCD04_LINK_FOURTH L"\\DosDevices\\RetroCDNT3"
typedef struct _RCD04_REQUEST {
    ULONG Abi,Operation;
    WCHAR Path[RCD04_PATH_CHARS]; /* absolute DOS path; zero-terminated */
} RCD04_REQUEST;
typedef struct _RCD04_REPLY {
    ULONG Abi,NativeStatus,Mounted,Generation,Sectors;
    ULONG Opens,Closes,Reads,Signals,Wakes,Processed,Unexpected,Rejected;
    WCHAR Path[RCD04_PATH_CHARS];
} RCD04_REPLY;
#endif
