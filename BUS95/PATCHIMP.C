/*
 * RetroCD Win95 import-hint patcher.
 *
 * The Win98 DDK linker emits IMAGE_IMPORT_BY_NAME hints that make the
 * Windows 95 NTKERN loader reject RcdBus95.sys with Code 2, even though
 * the imported names themselves are valid and are also used by DT 3.47.
 *
 * These exact hint values were taken from the working DAEMON Tools 3.47
 * d347bus.sys Win95 binary.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned short rd16(const unsigned char *p)
{
    return (unsigned short)(p[0] | ((unsigned short)p[1] << 8));
}

static unsigned long rd32(const unsigned char *p)
{
    return (unsigned long)p[0] |
           ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

static void wr16(unsigned char *p, unsigned short v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void wr32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static long find_bytes(const unsigned char *buf, long size,
                       const char *text)
{
    long i;
    long n;

    n = (long)strlen(text);
    if (n <= 0 || size < n) return -1;

    for (i = 0; i <= size - n; ++i) {
        if (memcmp(buf + i, text, (size_t)n) == 0)
            return i;
    }
    return -1;
}

static int patch_hint(unsigned char *buf, long size,
                      const char *name, unsigned short newHint)
{
    long pos;
    unsigned short oldHint;

    pos = find_bytes(buf, size, name);
    if (pos < 2) {
        /* R0_STREAM_1 deliberately removed the old HANDLE_5 WDM file-I/O
         * imports.  A missing name is therefore not a build error: there is
         * simply no IMAGE_IMPORT_BY_NAME hint to patch for that API. */
        printf("  %-30s not imported, skipped\n", name);
        return 1;
    }

    oldHint = rd16(buf + pos - 2);
    wr16(buf + pos - 2, newHint);

    printf("  %-30s hint %04X -> %04X\n",
           name, (unsigned)oldHint, (unsigned)newHint);
    return 1;
}

/*
 * PE checksum compatible with the standard IMAGE_OPTIONAL_HEADER.CheckSum
 * calculation used for 32-bit drivers.
 */
static unsigned long pe_checksum(unsigned char *buf, long size,
                                 long checksumOffset)
{
    unsigned long sum;
    unsigned long word;
    long i;

    wr32(buf + checksumOffset, 0);

    sum = 0;
    i = 0;

    while (i + 1 < size) {
        word = (unsigned long)buf[i] |
               ((unsigned long)buf[i + 1] << 8);
        sum += word;
        sum = (sum & 0xFFFFUL) + (sum >> 16);
        i += 2;
    }

    if (i < size) {
        sum += buf[i];
        sum = (sum & 0xFFFFUL) + (sum >> 16);
    }

    sum = (sum & 0xFFFFUL) + (sum >> 16);
    sum += (unsigned long)size;

    return sum;
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *buf;
    long size;
    unsigned long pe;
    long checksumOffset;
    unsigned long checksum;

    if (argc != 2) {
        printf("usage: PATCHIMP file.sys\n");
        return 2;
    }

    f = fopen(argv[1], "r+b");
    if (!f) {
        printf("ERROR: cannot open %s\n", argv[1]);
        return 3;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 4;
    }

    size = ftell(f);
    if (size < 512) {
        fclose(f);
        return 5;
    }

    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 6;
    }

    buf = (unsigned char *)malloc((size_t)size);
    if (!buf) {
        fclose(f);
        return 7;
    }

    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return 8;
    }

    if (buf[0] != 'M' || buf[1] != 'Z') {
        printf("ERROR: not an MZ/PE image\n");
        free(buf);
        fclose(f);
        return 9;
    }

    pe = rd32(buf + 0x3C);
    if (pe + 4 + 20 + 68 >= (unsigned long)size ||
        buf[pe] != 'P' || buf[pe + 1] != 'E' ||
        buf[pe + 2] != 0 || buf[pe + 3] != 0) {
        printf("ERROR: invalid PE header\n");
        free(buf);
        fclose(f);
        return 10;
    }

    printf("Patching Win95 NTKERN import hints in %s\n", argv[1]);

    if (!patch_hint(buf, size,
                    "IoBuildSynchronousFsdRequest", 0x012A) ||
        !patch_hint(buf, size,
                    "ObfDereferenceObject", 0x0325) ||
        !patch_hint(buf, size,
                    "ObReferenceObjectByHandle", 0x031D)) {
        free(buf);
        fclose(f);
        return 11;
    }

    /* PE32 checksum field: OptionalHeader + 64 bytes. */
    checksumOffset = (long)pe + 4 + 20 + 64;
    checksum = pe_checksum(buf, size, checksumOffset);
    wr32(buf + checksumOffset, checksum);

    if (fseek(f, 0, SEEK_SET) != 0 ||
        fwrite(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return 12;
    }

    free(buf);
    fclose(f);

    printf("Win95 import-hint patch complete. PE checksum = %08lX\n",
           checksum);
    return 0;
}
