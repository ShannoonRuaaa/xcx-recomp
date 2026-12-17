// Shared by system language selection and the host menu. Accept Windows tags and POSIX locale names.
#pragma once
#include <ctype.h>
#include <string.h>

typedef struct { char lang[8], region[4], script[8]; } LocaleParts;

static inline LocaleParts locale_parts(const char *tag) {
    LocaleParts parts = {0};
    if (!tag) return parts;
    size_t n = strcspn(tag, "-_.@");
    if (n < sizeof parts.lang)
        for (size_t i = 0; i < n; i++) parts.lang[i] = (char)tolower((unsigned char)tag[i]);
    for (const char *p = tag + n; *p;) {
        p += strspn(p, "-_");
        size_t k = strcspn(p, "-_.@");
        if (k <= 1) break;   // locale suffix, extension or private use
        if (!parts.region[0] && k == 2 && isalpha((unsigned char)p[0]) && isalpha((unsigned char)p[1])) {
            parts.region[0] = (char)toupper((unsigned char)p[0]);
            parts.region[1] = (char)toupper((unsigned char)p[1]);
        } else if (!parts.region[0] && k == 3 && strspn(p, "0123456789") == 3) {
            memcpy(parts.region, p, 3);   // UN M.49 area, e.g. es-419
        } else if (k == 4 && !parts.script[0]) {
            for (size_t i = 0; i < 4; i++)
                parts.script[i] = (char)(i ? tolower((unsigned char)p[i]) : toupper((unsigned char)p[i]));
        }
        p += k;
    }
    return parts;
}

// A script explicitly selected by the user takes precedence over the region.
static inline const char *chinese_script(LocaleParts p) {
    if (!strcmp(p.script, "Hans")) return "zh-Hans";
    if (!strcmp(p.script, "Hant") || !strcmp(p.region, "TW") || !strcmp(p.region, "HK") || !strcmp(p.region, "MO"))
        return "zh-Hant";
    return "zh-Hans";
}
