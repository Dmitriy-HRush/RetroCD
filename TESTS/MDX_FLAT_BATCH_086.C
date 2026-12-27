/* Portable C89 regression test for the unchanged single-sector decoder
 * and the optional uncompressed MODE1/2048 MDX batch transport.
 * Build:
 *   cc -std=c89 -Wall -Wextra TESTS/MDX_FLAT_BATCH_086.C \
 *      FORMATS/MDX/IMAGE.C -o mdx_flat_batch_test
 * Run: ./mdx_flat_batch_test
 */
#include "../FORMATS/MDX/IMAGE.H"
#include <stdio.h>
#include <string.h>

#define TEST_SECTORS 96U
#define TEST_BASE 128U
#define TEST_BYTES (TEST_BASE + TEST_SECTORS * 2048U)
static RCD_MDX_U8 disk[TEST_BYTES];
static RCD_MDX_U8 result[32U * 2048U];

typedef struct _TEST_CONTEXT {
    unsigned int Calls;
    unsigned int LastPosition;
    unsigned int LastBytes;
    unsigned int FailAt; /* 0xffffffff means no fault */
} TEST_CONTEXT;

static int test_read(void *opaque, RCD_MDX_U32 pos,
                     RCD_MDX_U8 *dest, RCD_MDX_U32 size)
{
    TEST_CONTEXT *ctx = (TEST_CONTEXT *)opaque;
    ++ctx->Calls;
    ctx->LastPosition = pos;
    ctx->LastBytes = size;
    if (pos > TEST_BYTES || size > TEST_BYTES - pos ||
        (ctx->FailAt != 0xffffffffU &&
         pos <= ctx->FailAt && size > ctx->FailAt - pos))
        return 0;
    memcpy(dest, disk + pos, size);
    return 1;
}

static int fail(const char *why)
{
    printf("FAIL: %s\n", why);
    return 1;
}

int main(void)
{
    RCD_MDX_IMAGE image;
    TEST_CONTEXT ctx;
    unsigned int k;
    int status;

    for (k = 0; k < TEST_BYTES; ++k)
        disk[k] = (RCD_MDX_U8)(k * 17U + 3U);
    memset(&image, 0, sizeof(image));
    image.ImageBytes = TEST_BYTES;
    image.BaseOffset = TEST_BASE;
    image.SectorCount = TEST_SECTORS;
    image.SectorBytes = 2048U;
    image.RawSectorBytes = 2048U;

    memset(&ctx, 0, sizeof(ctx));
    ctx.FailAt = 0xffffffffU;
    status = RcdMdxReadFlatBlocks(&image, 7U, 32U, result,
                                   &ctx, test_read);
    if (status != RCD_MDX_OK || ctx.Calls != 1U ||
        ctx.LastBytes != 65536U || ctx.LastPosition != TEST_BASE+7U*2048U ||
        memcmp(result, disk + TEST_BASE + 7U*2048U, 65536U) != 0)
        return fail("32-sector direct contiguous read");

    ctx.Calls = 0U;
    status = RcdMdxReadFlatBlocks(&image, 95U, 1U, result,
                                   &ctx, test_read);
    if (status != RCD_MDX_OK || ctx.Calls != 1U)
        return fail("last-sector boundary");
    ctx.Calls = 0U;
    if (RcdMdxReadFlatBlocks(&image,95U,2U,result,&ctx,test_read) !=
        RCD_MDX_BOUNDS || ctx.Calls != 0U)
        return fail("out-of-volume read");
    if (RcdMdxReadFlatBlocks(&image,7U,33U,result,&ctx,test_read) !=
        RCD_MDX_BOUNDS || ctx.Calls != 0U)
        return fail("oversized batch");
    image.RawSectorBytes = 2144U;
    if (RcdMdxReadFlatBlocks(&image,7U,2U,result,&ctx,test_read) !=
        RCD_MDX_UNSUPPORTED || ctx.Calls != 0U)
        return fail("2144-byte protected layout must be rejected");
    image.RawSectorBytes = 2048U;
    image.TableOffset = 100U;
    if (RcdMdxReadFlatBlocks(&image,7U,2U,result,&ctx,test_read) !=
        RCD_MDX_UNSUPPORTED || ctx.Calls != 0U)
        return fail("compressed MDX must use old path");
    image.TableOffset = 0;
    image.PayloadOffset = 8U;
    if (RcdMdxReadFlatBlocks(&image,7U,2U,result,&ctx,test_read) !=
        RCD_MDX_UNSUPPORTED || ctx.Calls != 0U)
        return fail("offset payload must use old path");
    image.PayloadOffset = 0;

    ctx.Calls = 0U;
    ctx.FailAt = TEST_BASE + 12U * 2048U;
    status = RcdMdxReadFlatBlocks(&image,7U,16U,result,&ctx,test_read);
    if (status != RCD_MDX_IO || ctx.Calls != 1U)
        return fail("bulk read fault must allow caller fallback");
    ctx.Calls = 0U;
    for (k = 7U; k < 23U; ++k) {
        status = RcdMdxReadSector(&image,k,result,&ctx,test_read,0);
        if (status != RCD_MDX_OK)
            break;
    }
    if (k != 12U || status != RCD_MDX_IO)
        return fail("legacy per-sector fallback locates failed LBA");
    printf("PASS: MDX flat batch contract\n");
    return 0;
}
