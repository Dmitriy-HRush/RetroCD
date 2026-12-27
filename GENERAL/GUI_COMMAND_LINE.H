#ifndef RCD_GUI_COMMAND_LINE_H
#define RCD_GUI_COMMAND_LINE_H
/* Private NT4 tray-to-CLI protocol. No CRT dependency for the tray. */
#define RCD_GUI_LOG_SWITCH "--nt-gui-log"

/* VC5/Win95 GUI has no CRT: bound all variable-text formatting. */
static int RcdGuiAppend(char *out, unsigned long capacity, const char *part)
{
    unsigned long used = 0;
    unsigned long length = 0;
    if (!out || !part || !capacity) return 0;
    while (used < capacity && out[used]) ++used;
    if (used == capacity) return 0;
    while (part[length]) {
        if (length >= capacity - used - 1) return 0;
        ++length;
    }
    while (length) {
        * (out + used++) = *part++;
        --length;
    }
    out[used] = 0;
    return 1;
}

static int RcdGuiBuildCommand(char *out, unsigned long capacity,
                              const char *exe, const char *log,
                              const char *verb, unsigned long letter,
                              const char *image)
{
    char suffix[] = " A:";
    if (!out || !capacity) return 0;
    out[0] = 0;
    if (!RcdGuiAppend(out, capacity, "\"") ||
        !RcdGuiAppend(out, capacity, exe) ||
        !RcdGuiAppend(out, capacity, "\" ")) return 0;
    if (log &&
        (!RcdGuiAppend(out, capacity, RCD_GUI_LOG_SWITCH " \"") ||
         !RcdGuiAppend(out, capacity, log) ||
         !RcdGuiAppend(out, capacity, "\" "))) return 0;
    if (!RcdGuiAppend(out, capacity, verb)) return 0;
    if (letter < 26) {
        suffix[1] = (char)('A' + letter);
        if (!RcdGuiAppend(out, capacity, suffix)) return 0;
    }
    if (image &&
        (!RcdGuiAppend(out, capacity, " \"") ||
         !RcdGuiAppend(out, capacity, image) ||
         !RcdGuiAppend(out, capacity, "\""))) return 0;
    return 1;
}

/* Return 0 for an ordinary command, 1 for the private prefix, -1 if invalid.
 * Preserve argv[0], the ordinary CLI arguments, and the final NULL. */
static int RcdGuiStripLog(int *argc, char **argv, const char **log)
{
    const char *a, *b;
    int i;
    *log = 0;
    if (*argc < 2) return 0;
    a = argv[1]; b = RCD_GUI_LOG_SWITCH;
    while (*a && *a == *b) { ++a; ++b; }
    if (*a || *b) return 0;
    if (*argc < 4 || !argv[2][0] || !argv[3][0]) return -1;
    *log = argv[2];
    for (i = 1; i <= *argc - 2; ++i) argv[i] = argv[i+2];
    *argc -= 2;
    return 1;
}
#endif
