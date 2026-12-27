#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int put_word(FILE *f, long off, unsigned short v)
{
    unsigned char b[2];
    b[0] = (unsigned char)(v & 0xFF);
    b[1] = (unsigned char)((v >> 8) & 0xFF);
    if (fseek(f, off, SEEK_SET) != 0) return 0;
    return fwrite(b, 1, 2, f) == 2;
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *buf;
    long size;
    unsigned long le;
    long i;
    long name = -1;
    const unsigned char sig[8] = {'R','C','D','P','R','T',' ',' '};

    if (argc != 2) return 2;
    f = fopen(argv[1], "r+b");
    if (!f) return 3;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 4; }
    size = ftell(f);
    if (size < 512) { fclose(f); return 5; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 6; }

    buf = (unsigned char *)malloc((size_t)size);
    if (!buf) { fclose(f); return 7; }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf); fclose(f); return 8;
    }

    le = (unsigned long)buf[0x3C] |
         ((unsigned long)buf[0x3D] << 8) |
         ((unsigned long)buf[0x3E] << 16) |
         ((unsigned long)buf[0x3F] << 24);

    if (le + 0xC4 >= (unsigned long)size ||
        buf[le] != 'L' || buf[le + 1] != 'E') {
        free(buf); fclose(f); return 9;
    }

    for (i = 0; i <= size - 8; i++) {
        if (memcmp(buf + i, sig, 8) == 0) {
            name = i;
            break;
        }
    }

    if (name < 8) {
        free(buf); fclose(f); return 10;
    }
    free(buf);

    if (!put_word(f, (long)le + 0xC2, 0x0400)) {
        fclose(f); return 11;
    }
    if (!put_word(f, name - 8, 0x0400)) {
        fclose(f); return 12;
    }

    fclose(f);
    printf("Win95 PDR metadata patched to 4.00: %s\n", argv[1]);
    return 0;
}
