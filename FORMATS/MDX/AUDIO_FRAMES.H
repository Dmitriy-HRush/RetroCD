#ifndef RCDMDX_AUDIO_H
#define RCDMDX_AUDIO_H

#include "MULTITRACK.H"

/* C89 PCM source adapter for the existing 18-sector DirectSound refill.
 * Pure streaming: writes up to count * 2352 bytes to the caller's buffer.
 * Virtual pregaps between a data track and the first audio track are
 * represented by silence, never by out-of-range MDX file reads. */
int RcdMdxAudioReadFrames(RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U32 count,
                          RCD_MDX_U8 *output,RCD_MDX_U32 capacity);

int RcdMdxAudioReadMappedFrames(const RCD_MDX_AUDIO_MAP *map,
                          RCD_MDX_MULTI_READER *reader,
                          RCD_MDX_U32 discLba,RCD_MDX_U32 count,
                          RCD_MDX_U8 *output,RCD_MDX_U32 capacity);

#endif
