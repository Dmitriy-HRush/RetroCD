/* English defines the keys and supplies fallback text for every language.
 * Add a catalog and one locale entry for each additional Win9x code page.
 */
#ifndef RCD_TRAY_LOCALE_H
#define RCD_TRAY_LOCALE_H

enum {
#define RCD_TEXT(id, value) RCD_MSG_##id,
#include "TRAY_TEXT_EN.H"
#undef RCD_TEXT
    RCD_MSG_COUNT
};

static const char *const rcdEnglish[] = {
#define RCD_TEXT(id, value) value,
#include "TRAY_TEXT_EN.H"
#undef RCD_TEXT
};

typedef struct {
    unsigned Id;
    const char *Text;
} RCD_TRANSLATION;

static const RCD_TRANSLATION rcdRussian[] = {
#define RCD_TEXT(id, value) { RCD_MSG_##id, value },
#include "TRAY_TEXT_RU.H"
#undef RCD_TEXT
};

static const RCD_TRANSLATION rcdPolish[] = {
#define RCD_TEXT(id, value) { RCD_MSG_##id, value },
#include "TRAY_TEXT_PL.H"
#undef RCD_TEXT
};

static const RCD_TRANSLATION rcdGerman[] = {
#define RCD_TEXT(id, value) { RCD_MSG_##id, value },
#include "TRAY_TEXT_DE.H"
#undef RCD_TEXT
};

static const RCD_TRANSLATION rcdFrench[] = {
#define RCD_TEXT(id, value) { RCD_MSG_##id, value },
#include "TRAY_TEXT_FR.H"
#undef RCD_TEXT
};

typedef struct {
    LANGID Language;
    UINT CodePage;
    const char *Name;
    const char *EnglishName;
    const RCD_TRANSLATION *Text;
    unsigned Count;
} RCD_LOCALE;

static const RCD_LOCALE rcdLocales[] = {
    { LANG_RUSSIAN, 1251, "\320\363\361\361\352\350\351", "Russian",
      rcdRussian, sizeof(rcdRussian) / sizeof(rcdRussian[0]) },
    { LANG_POLISH, 1250, "Polski", "Polish",
      rcdPolish, sizeof(rcdPolish) / sizeof(rcdPolish[0]) },
    { LANG_GERMAN, 1252, "Deutsch", "German",
      rcdGerman, sizeof(rcdGerman) / sizeof(rcdGerman[0]) },
    { LANG_FRENCH, 1252, "Fran\347ais", "French",
      rcdFrench, sizeof(rcdFrench) / sizeof(rcdFrench[0]) }
};
#define RCD_LOCALE_COUNT (sizeof(rcdLocales) / sizeof(rcdLocales[0]))

static const char *rcdText[RCD_MSG_COUNT];

static BOOL SelectLocale(LANGID language, UINT codePage)
{
    const RCD_LOCALE *locale;
    unsigned i, j;

    for (i = 0; i < RCD_MSG_COUNT; ++i)
        rcdText[i] = rcdEnglish[i];
    for (i = 0; i < RCD_LOCALE_COUNT; ++i) {
        locale = &rcdLocales[i];
        if (locale->Language != PRIMARYLANGID(language) || locale->CodePage != codePage)
            continue;
        for (j = 0; j < locale->Count; ++j)
            rcdText[locale->Text[j].Id] = locale->Text[j].Text;
        return TRUE;
    }
    return FALSE;
}

#define TR(id) (rcdText[RCD_MSG_##id])

#endif
