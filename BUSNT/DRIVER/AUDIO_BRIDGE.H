/* NT adapter for the existing RCD_AUDIO_MESSAGE protocol.
 * No changes to the SCSI read mailbox. */
#ifndef RCD_NT06_AUDIO_BRIDGE_H
#define RCD_NT06_AUDIO_BRIDGE_H
#include "../../GENERAL/RCDDISC.H"
#include "../../GENERAL/RCD_CONTROL_CODES.H"
#define RCD06_AUDIO_MAP_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN,0x803,METHOD_BUFFERED,FILE_READ_ACCESS|FILE_WRITE_ACCESS)
#define RCD06_AUDIO_SNAPSHOT 0UL
#define RCD06_AUDIO_PORTS 5UL
/* New internal operation: preserve boolean result of legacy PLAY. */
#define RCD06_AUDIO_PLAY_RESULT 6UL
#define RCD06_AUDIO_NOT_READY 2UL
#ifndef RCD04_WORKER
__declspec(dllimport) ULONG __cdecl RcdFileAudioMapAt(ULONG target,PVOID owner,const RCD_AUDIO_MESSAGE *message,PVOID out);
__declspec(dllimport) ULONG __cdecl RcdFileAudioControlAt(ULONG target,ULONG code,PVOID owner,RCD_AUDIO_MESSAGE *message);
__declspec(dllimport) ULONG __cdecl RcdFileAudioScsiAt(ULONG target,ULONG command,ULONG start,ULONG end,RCD_AUDIO_MESSAGE *message);
__declspec(dllimport) ULONG __cdecl RcdFileAudioScsi(ULONG command,ULONG start,ULONG end,RCD_AUDIO_MESSAGE *message);
__declspec(dllimport) ULONG __cdecl RcdFileAudioControl(ULONG code,PVOID owner,RCD_AUDIO_MESSAGE *message);
__declspec(dllimport) ULONG __cdecl RcdFileAudioMap(PVOID owner,const RCD_AUDIO_MESSAGE *message,PVOID out);
#endif
#endif
