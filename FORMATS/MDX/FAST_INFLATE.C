/* RetroCD Stage 9: embedded portable zlib 1.2.13 raw-DEFLATE inflater.
 * Altered integration of Jean-loup Gailly and Mark Adler's zlib source:
 *  - only inflate, adler32 and their required internal tables are included;
 *  - Z_SOLO / NO_GZIP / Z_PREFIX keep it user-mode and private;
 *  - a single reusable stream serves the one AudioWorker thread;
 *  - no zlib1.dll, malloc per sector/group, SSE or new Win9x imports.
 * Original zlib source/license: THIRD_PARTY/ZLIB/LICENSE. */
#include "FAST_INFLATE.H"
#include <stdlib.h>
#include <string.h>

#define Z_SOLO 1
#define NO_GZIP 1
#define Z_PREFIX 1
#define HAVE_MEMCPY 1

#include "../../THIRD_PARTY/ZLIB/adler32.c"
#include "../../THIRD_PARTY/ZLIB/inftrees.c"
#include "../../THIRD_PARTY/ZLIB/inffast.c"
#include "../../THIRD_PARTY/ZLIB/inflate.c"

static z_stream gRcdMdxFastZ;
static int gRcdMdxFastZReady;

static voidpf rcd_mdx_z_alloc(voidpf ignored,uInt items,uInt bytes)
{
    size_t total;
    (void)ignored;
    if (items==0 || bytes==0 || items>((size_t)-1)/(size_t)bytes)
        return Z_NULL;
    total=(size_t)items*(size_t)bytes;
    return malloc(total);
}

static void rcd_mdx_z_free(voidpf ignored,voidpf ptr)
{
    (void)ignored;
    free(ptr);
}

void RcdMdxFastInflateShutdown(void)
{
    if (gRcdMdxFastZReady) {
        (void)inflateEnd(&gRcdMdxFastZ);
        gRcdMdxFastZReady=0;
    }
    memset(&gRcdMdxFastZ,0,sizeof(gRcdMdxFastZ));
}

int RcdMdxFastInflateRaw(const RCD_MDX_U8 *src,RCD_MDX_U32 srcBytes,
                         RCD_MDX_U8 *dst,RCD_MDX_U32 dstBytes)
{
    int code;
    if (!src || !dst || !srcBytes || !dstBytes ||
        srcBytes>0x7fffffffU || dstBytes>0x7fffffffU)
        return 0;
    if (!gRcdMdxFastZReady) {
        memset(&gRcdMdxFastZ,0,sizeof(gRcdMdxFastZ));
        gRcdMdxFastZ.zalloc=rcd_mdx_z_alloc;
        gRcdMdxFastZ.zfree=rcd_mdx_z_free;
        if (inflateInit2(&gRcdMdxFastZ,-15)!=Z_OK) {
            RcdMdxFastInflateShutdown();
            return 0;
        }
        gRcdMdxFastZReady=1;
    } else if (inflateReset(&gRcdMdxFastZ)!=Z_OK) {
        RcdMdxFastInflateShutdown();
        return 0;
    }
    gRcdMdxFastZ.next_in=(Bytef *)src;
    gRcdMdxFastZ.avail_in=(uInt)srcBytes;
    gRcdMdxFastZ.next_out=(Bytef *)dst;
    gRcdMdxFastZ.avail_out=(uInt)dstBytes;
    code=inflate(&gRcdMdxFastZ,Z_FINISH);
    return code==Z_STREAM_END &&
           gRcdMdxFastZ.total_in==(uLong)srcBytes &&
           gRcdMdxFastZ.total_out==(uLong)dstBytes;
}
