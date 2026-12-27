#ifndef RCDMDX_FAST_INFLATE_H
#define RCDMDX_FAST_INFLATE_H
#include "IMAGE.H"

/* Stage 9: a user-mode-only, 486-safe raw-DEFLATE decoder.
 * The stream state is reused between groups in the single AudioWorker.
 * No zlib1.dll dependency and no change to Win9x kernel readers. */
int RcdMdxFastInflateRaw(const RCD_MDX_U8 *src,RCD_MDX_U32 srcBytes,
                         RCD_MDX_U8 *dst,RCD_MDX_U32 dstBytes);
void RcdMdxFastInflateShutdown(void);
#endif
