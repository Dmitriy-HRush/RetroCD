/* C89 portable MDX MODE1/2144 batched read and fallback tests.
 * gcc -std=c89 -Wall -Wextra -Werror -x c TESTS/MDX_2144_BATCH_086.c
 *     FORMATS/MDX/IMAGE.C -o mdx2144_test
 */
#include "../FORMATS/MDX/IMAGE.H"
#include <stdio.h>
#include <string.h>
#define COUNT 40U
#define BASE 64U
#define RAW 2144U
#define COOKED 2048U
#define SIZE (BASE + COUNT * RAW + 512U)
static RCD_MDX_U8 disk[SIZE];
static RCD_MDX_U8 dest[RCD_MDX_STRIDE2144_BATCH_SECTORS * COOKED];
static RCD_MDX_U8 scratch[RCD_MDX_STRIDE2144_SCRATCH_BYTES];

typedef struct {unsigned int calls, at, bytes, bad;} CONTEXT;
static int read_mock(void *opaque, RCD_MDX_U32 at,
                     RCD_MDX_U8 *buffer, RCD_MDX_U32 bytes)
{
    CONTEXT *c=(CONTEXT *)opaque;
    ++c->calls;c->at=at;c->bytes=bytes;
    if (at>SIZE || bytes>SIZE-at ||
        (c->bad != 0xffffffffU && at<=c->bad && bytes>c->bad-at))
        return 0;
    memcpy(buffer,disk+at,bytes);
    return 1;
}
static int fail(const char *name) {printf("FAIL %s\n",name);return 1;}
int main(void)
{
    RCD_MDX_IMAGE image;
    CONTEXT c;
    unsigned int i,k;
    int rc;
    memset(&image,0,sizeof(image));
    image.BaseOffset=BASE;
    image.ImageBytes=SIZE;
    image.SectorCount=COUNT;
    image.SectorBytes=COOKED;
    image.RawSectorBytes=RAW;
    for (i=0;i<COUNT;++i) {
        for (k=0;k<COOKED;++k)
            disk[BASE+i*RAW+k]=(RCD_MDX_U8)(i*13U+k*7U);
        for (k=COOKED;k<RAW;++k)
            disk[BASE+i*RAW+k]=0xA7U;
    }
    memset(&c,0,sizeof(c));c.bad=0xffffffffU;
    rc=RcdMdxReadStride2144Blocks(&image,16,8,dest,scratch,
            sizeof(scratch),&c,read_mock);
    if (rc != RCD_MDX_OK || c.calls!=1 ||
        c.at!=BASE+16U*RAW || c.bytes!=8U*RAW)
        return fail("one physical read");
    for (i=0;i<8U;++i)
        if (memcmp(dest+i*COOKED,disk+BASE+(16U+i)*RAW,COOKED))
            return fail("cooked payload and physical stride");
    if (RcdMdxReadStride2144Blocks(&image,39,2,dest,scratch,
          sizeof(scratch),&c,read_mock)!=RCD_MDX_BOUNDS ||
        c.calls!=1)
        return fail("leadout bounds");
    if (RcdMdxReadStride2144Blocks(&image,10,9,dest,scratch,
          sizeof(scratch),&c,read_mock)!=RCD_MDX_BOUNDS ||
        c.calls!=1)
        return fail("batch bounds");
    if (RcdMdxReadStride2144Blocks(&image,10,8,dest,scratch,
          sizeof(scratch)-1,&c,read_mock)!=RCD_MDX_BOUNDS ||
        c.calls!=1)
        return fail("scratch bounds");
    image.TableOffset=100;
    if (RcdMdxReadStride2144Blocks(&image,10,2,dest,scratch,
          sizeof(scratch),&c,read_mock)!=RCD_MDX_UNSUPPORTED)
        return fail("compressed not batched");
    image.TableOffset=0;
    image.RawSectorBytes=2336;
    if (RcdMdxReadStride2144Blocks(&image,10,2,dest,scratch,
          sizeof(scratch),&c,read_mock)!=RCD_MDX_UNSUPPORTED)
        return fail("2336 not batched");
    image.RawSectorBytes=2144;
    c.bad=BASE+19U*RAW;
    rc=RcdMdxReadStride2144Blocks(&image,16,8,dest,scratch,
            sizeof(scratch),&c,read_mock);
    if (rc != RCD_MDX_IO) return fail("batch read error");
    c.bad=BASE+19U*RAW;
    for (i=16U;i<24U;++i)
        if (RcdMdxReadSector(&image,i,dest,&c,read_mock,0)!=RCD_MDX_OK)
            break;
    if (i!=19U)
        return fail("old path locates physical read error");

    /* Cooked 55h sector remains detectable even when read in a batch:
     * the driver applies its unchanged RcdSectorErrorMdxCooked predicate
     * to every extracted 2048-byte payload. */
    c.bad=0xffffffffU;
    memset(disk+BASE+20U*RAW,0x55,COOKED);
    if (RcdMdxReadStride2144Blocks(&image,18,6,dest,scratch,
          sizeof(scratch),&c,read_mock)!=RCD_MDX_OK)
        return fail("marker batch read");
    for (i=0;i<6U;++i) {
        for (k=0;k<COOKED;++k)
            if (dest[i*COOKED+k]!=0x55U) break;
        if (k==COOKED) break;
    }
    if (i!=2U) return fail("marker kept at same LBA");
    puts("PASS: MDX 2144 batch and fallback");
    return 0;
}
