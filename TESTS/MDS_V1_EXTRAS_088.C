/* Portable source-level regression for the exact MDS v1 extra-block
 * reader used in RETROCD.C. No Win9x APIs or physical discs needed.
 * Build: cc -std=c99 -O2 -Wall -Wextra TESTS/MDS_V1_EXTRAS_088.C -o mds_v1_extras_test
 * Run:   ./mds_v1_extras_test
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t DWORD;
typedef unsigned char BYTE;
#define RCD_MDS_MAX_ERROR_LBAS 8192UL
#define RCD_MDS_DPM_MAX_RESOLUTION 16384UL
#define RCD_MDS_DPM_MAX_ENTRIES 8192UL
#include "../FORMATS/MDS/V1_EXTRA_BLOCKS.H"

#define FIXTURE_BYTES 512U
#define EXTRA_TABLE 256U
#define DPM_BLOCK 320U
#define ERROR_BLOCK 400U
static BYTE fixture[FIXTURE_BYTES];

static void put32(unsigned off, DWORD value)
{
    fixture[off] = (BYTE)value;
    fixture[off+1] = (BYTE)(value>>8);
    fixture[off+2] = (BYTE)(value>>16);
    fixture[off+3] = (BYTE)(value>>24);
}

static FILE *make_fixture(unsigned count, DWORD first, DWORD second,
                          int invalidDpm, int invalidError)
{
    FILE *f;
    memset(fixture,0,sizeof(fixture));
    put32(84U,EXTRA_TABLE);
    put32(EXTRA_TABLE,(DWORD)count);
    put32(EXTRA_TABLE+4U,first);
    put32(EXTRA_TABLE+8U,second);
    /* DPM descriptor {type,start,resolution,count} + 3 angles. */
    put32(DPM_BLOCK,1U);
    put32(DPM_BLOCK+4U,100U);
    put32(DPM_BLOCK+8U,invalidDpm ? 0U : 16U);
    put32(DPM_BLOCK+12U,3U);
    put32(DPM_BLOCK+16U,1000U);
    put32(DPM_BLOCK+20U,2000U);
    put32(DPM_BLOCK+24U,3000U);
    /* Error descriptor {type,4,1,count} + 3 error LBAs. */
    put32(ERROR_BLOCK,2U);
    put32(ERROR_BLOCK+4U,invalidError ? 8U : 4U);
    put32(ERROR_BLOCK+8U,1U);
    put32(ERROR_BLOCK+12U,3U);
    put32(ERROR_BLOCK+16U,42U);
    put32(ERROR_BLOCK+20U,43U);
    put32(ERROR_BLOCK+24U,44U);
    f=tmpfile();
    if (!f) return NULL;
    if (fwrite(fixture,1,sizeof(fixture),f)!=sizeof(fixture)) {
        fclose(f); return NULL;
    }
    fflush(f);
    return f;
}

static int check_case(const char *name, unsigned count, DWORD first,
                      DWORD second, int invalidDpm, int invalidError,
                      int wantDpm, int wantError)
{
    FILE *f;
    DWORD values=0,start=0,resolution=0,errors=0;
    DWORD dpmCount,errorCount;
    BYTE header[88];
    int ok;
    f=make_fixture(count,first,second,invalidDpm,invalidError);
    if (!f) { fprintf(stderr,"FAIL: fixture %s\n",name); return 0; }
    memcpy(header,fixture,sizeof(header));
    dpmCount=RcdMdsDpmRecords(f,header,&values,&start,&resolution);
    errorCount=RcdMdsErrorRecords(f,header,&errors);
    ok=((dpmCount != 0)==wantDpm && (errorCount != 0)==wantError);
    if (wantDpm) {
        BYTE d[4];
        ok=ok && dpmCount==3U && start==100U && resolution==16U &&
           values==DPM_BLOCK+16U && RcdMdsReadAt(f,values,d,4U) &&
           RcdMdsU32(d)==1000U;
    }
    if (wantError) {
        BYTE d[4];
        ok=ok && errorCount==3U && errors==ERROR_BLOCK+16U &&
           RcdMdsReadAt(f,errors,d,4U) && RcdMdsU32(d)==42U;
    }
    fclose(f);
    if (!ok) {
        fprintf(stderr,"FAIL: %s (DPM %lu, errors %lu)\n",name,
                (unsigned long)dpmCount,(unsigned long)errorCount);
        return 0;
    }
    return 1;
}

int main(void)
{
    if (!check_case("errors only",1U,ERROR_BLOCK,0U,0,0,0,1) ||
        !check_case("DPM only",1U,DPM_BLOCK,0U,0,0,1,0) ||
        !check_case("errors then DPM",2U,ERROR_BLOCK,DPM_BLOCK,0,0,1,1) ||
        !check_case("DPM then errors",2U,DPM_BLOCK,ERROR_BLOCK,0,0,1,1) ||
        !check_case("unknown then DPM",2U,464U,DPM_BLOCK,0,0,1,0) ||
        !check_case("damaged block offset",2U,0x7FFFFFFFUL,ERROR_BLOCK,0,0,0,1) ||
        !check_case("too many blocks",17U,DPM_BLOCK,ERROR_BLOCK,0,0,0,0) ||
        !check_case("invalid DPM header",2U,DPM_BLOCK,ERROR_BLOCK,1,0,0,1) ||
        !check_case("invalid error header",2U,ERROR_BLOCK,DPM_BLOCK,0,1,1,0))
        return 1;
    puts("PASS: Alcohol MDS v1 extra-block scan and optional-record bounds");
    return 0;
}
