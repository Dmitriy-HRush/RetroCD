#ifndef RCDMDX_PLAYER_SOURCE_H
#define RCDMDX_PLAYER_SOURCE_H

#include "AUDIO_FRAMES.H"

typedef struct RCD_PLAYER_MDX_TAG RCD_PLAYER_MDX;
static RCD_PLAYER_MDX *RcdPlayerMdxOpen(const char *path,
                                       RCD_MDX_U32 leadout);
static int RcdPlayerMdxRead(RCD_PLAYER_MDX *mdx,
                            RCD_MDX_U32 lba,RCD_MDX_U32 count,
                            RCD_MDX_U8 *dest,RCD_MDX_U32 bytes);
static void RcdPlayerMdxClose(RCD_PLAYER_MDX *mdx);

#endif
