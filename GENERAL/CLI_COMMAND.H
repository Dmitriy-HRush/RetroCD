#ifndef RCD_CLI_COMMAND_H
#define RCD_CLI_COMMAND_H

/* Public command grammar, shared by NT4 and Win9x. No OS calls or CRT
 * extensions: this code is also compiled by the host-side C89 test. */
#define RCD_CLI_AUTO 0xffffffffUL
enum {
    RCD_CLI_UNKNOWN, RCD_CLI_HELP, RCD_CLI_STATUS, RCD_CLI_ADD,
    RCD_CLI_REMOVE, RCD_CLI_MOUNT, RCD_CLI_UNMOUNT, RCD_CLI_AUTORUN,
    RCD_CLI_AUDIOCD
};
enum { RCD_CLI_OK, RCD_CLI_SYNTAX, RCD_CLI_DRIVE, RCD_CLI_INTERNAL };
typedef struct {
    int Command;
    unsigned long Letter;
    const char *Image;
    const char *Action;
} RCD_CLI_REQUEST;

static int RcdCliUpper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int RcdCliEqual(const char *a, const char *b)
{
    while (*a && RcdCliUpper((unsigned char)*a) ==
                 RcdCliUpper((unsigned char)*b)) { ++a; ++b; }
    return !*a && !*b;
}

static int RcdCliParseDrive(const char *s, unsigned long *letter)
{
    int c;
    if (!s || !letter || !s[0]) return 0;
    if (s[1] && (s[1] != ':' || s[2])) return 0;
    c = RcdCliUpper((unsigned char)s[0]);
    if (c < 'E' || c > 'Z') return 0;
    *letter = (unsigned long)(c - 'A');
    return 1;
}

static int RcdCliParse(int argc, char **argv, RCD_CLI_REQUEST *r)
{
    const char *verb, *drive = 0;
    r->Command = RCD_CLI_UNKNOWN;
    r->Letter = RCD_CLI_AUTO;
    r->Image = r->Action = 0;
    if (argc < 2) return RCD_CLI_SYNTAX;
    verb = argv[1];
    if (RcdCliEqual(verb,"help") || RcdCliEqual(verb,"-h"))
        r->Command = RCD_CLI_HELP;
    else if (RcdCliEqual(verb,"status")) r->Command = RCD_CLI_STATUS;
    else if (RcdCliEqual(verb,"add") || RcdCliEqual(verb,"-a"))
        r->Command = RCD_CLI_ADD;
    else if (RcdCliEqual(verb,"remove") || RcdCliEqual(verb,"-r"))
        r->Command = RCD_CLI_REMOVE;
    else if (RcdCliEqual(verb,"mount") || RcdCliEqual(verb,"-m"))
        r->Command = RCD_CLI_MOUNT;
    else if (RcdCliEqual(verb,"unmount") || RcdCliEqual(verb,"umount") ||
             RcdCliEqual(verb,"-u")) r->Command = RCD_CLI_UNMOUNT;
    else if (RcdCliEqual(verb,"autorun")) r->Command = RCD_CLI_AUTORUN;
    else if (RcdCliEqual(verb,"audiocd")) r->Command = RCD_CLI_AUDIOCD;
    else return RCD_CLI_INTERNAL;

    switch (r->Command) {
    case RCD_CLI_HELP:
    case RCD_CLI_STATUS:
        if (argc != 2) return RCD_CLI_SYNTAX;
        break;
    case RCD_CLI_ADD:
    case RCD_CLI_REMOVE:
    case RCD_CLI_UNMOUNT:
        if (argc != 2 && argc != 3) return RCD_CLI_SYNTAX;
        if (argc == 3) drive = argv[2];
        break;
    case RCD_CLI_MOUNT:
        if (argc != 3 && argc != 4) return RCD_CLI_SYNTAX;
        if (argc == 4) drive = argv[2];
        r->Image = argv[argc-1];
        if (!r->Image[0]) return RCD_CLI_SYNTAX;
        break;
    case RCD_CLI_AUDIOCD:
        if (argc != 3) return RCD_CLI_SYNTAX;
        if (RcdCliEqual(argv[2],"status")) r->Action = argv[2];
        else drive = argv[2];
        break;
    case RCD_CLI_AUTORUN:
        if (argc != 3 && argc != 4) return RCD_CLI_SYNTAX;
        r->Action = argv[2];
        if (RcdCliEqual(r->Action,"on") || RcdCliEqual(r->Action,"off")) {
            if (argc == 4) drive = argv[3];
        } else if (argc != 3 ||
                   (!RcdCliEqual(r->Action,"auto") &&
                    !RcdCliEqual(r->Action,"scan") &&
                    !RcdCliEqual(r->Action,"status"))) return RCD_CLI_SYNTAX;
        break;
    }
    if (drive && !RcdCliParseDrive(drive,&r->Letter)) return RCD_CLI_DRIVE;
    return RCD_CLI_OK;
}

/* Private online commands remain backend/build-specific. Offline
 * diagnostic commands are handled separately before this check. */
static int RcdCliInternalAllowed(int argc, char **argv, int nt, int diagnostic)
{
    const char *v;
    if (argc < 2) return 0;
    v = argv[1];
    if (argc == 2) {
        if (RcdCliEqual(v,"audioworker")) return 1;
        if (nt && (RcdCliEqual(v,"nt-pool-reset") ||
                   RcdCliEqual(v,"nt-boot-service") ||
                   RcdCliEqual(v,"nt-boot-install"))) return 1;
        if (diagnostic && (RcdCliEqual(v,"qstatus") ||
                           RcdCliEqual(v,"qclear"))) return 1;
        if (diagnostic && !nt &&
            (RcdCliEqual(v,"audiolog") || RcdCliEqual(v,"audioclear") ||
             RcdCliEqual(v,"sublog") || RcdCliEqual(v,"subclear") ||
             RcdCliEqual(v,"sciclear") || RcdCliEqual(v,"scistatus") ||
             RcdCliEqual(v,"scitrace") || RcdCliEqual(v,"scistop"))) return 1;
    }
    if (diagnostic && !nt && (argc == 2 || argc == 3) &&
        (RcdCliEqual(v,"perfclear") || RcdCliEqual(v,"perfstatus") ||
         RcdCliEqual(v,"perfstop") || RcdCliEqual(v,"cpuclear") ||
         RcdCliEqual(v,"cpustatus") || RcdCliEqual(v,"cpustop"))) return 1;
    return 0;
}

static int RcdCliMutatesMedia(int command)
{
    return command == RCD_CLI_ADD || command == RCD_CLI_REMOVE ||
           command == RCD_CLI_MOUNT || command == RCD_CLI_UNMOUNT;
}
#endif
