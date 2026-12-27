#ifndef RCDMDX_AUDIO_CACHE_H
#define RCDMDX_AUDIO_CACHE_H

#include "MULTITRACK_MOUNT.H"

/* Stage 6: transfer ONLY a validated, pointer-free v3 track map from the
 * MOUNT process to the separate AUDIOWORKER process.  No plaintext key,
 * derived AES material or decrypted MDX descriptor is written to disk.
 * All failures are nonfatal: the worker retains its normal decrypt path. */
int RcdMdxAudioCacheStore(const RCD_MDX_MULTI_MOUNT *packet,
                          RCD_MDX_U32 packetBytes);
int RcdMdxAudioCacheLoad(const char *imagePath,RCD_MDX_U32 imageBytes,
                         RCD_MDX_U32 leadout,const RCD_MDX_U8 *front,
                         const RCD_MDX_U8 *cryptHeader,
                         RCD_MDX_MULTI_DISC *disc);

/* Extended loader accepts v11 and returns its validated audio map.
 * A legacy cache leaves map->Disc NULL. */
int RcdMdxAudioCacheLoadEx(const char *imagePath,RCD_MDX_U32 imageBytes,
                         RCD_MDX_U32 leadout,const RCD_MDX_U8 *front,
                         const RCD_MDX_U8 *cryptHeader,
                         RCD_MDX_MULTI_DISC *disc,RCD_MDX_AUDIO_MAP *map);

/* Portable entry points for native tests. exePath is the path to RetroCD.exe,
 * NOT a cache directory. Win9x uses GetModuleFileNameA for the real path. */
int RcdMdxAudioCacheStoreAt(const char *exePath,
                            const RCD_MDX_MULTI_MOUNT *packet,
                            RCD_MDX_U32 packetBytes);
int RcdMdxAudioCacheLoadAt(const char *exePath,const char *imagePath,
                           RCD_MDX_U32 imageBytes,RCD_MDX_U32 leadout,
                           const RCD_MDX_U8 *front,
                           const RCD_MDX_U8 *cryptHeader,
                           RCD_MDX_MULTI_DISC *disc);

#endif
