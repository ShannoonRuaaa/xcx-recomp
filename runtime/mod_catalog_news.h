// What's new in an update, before it is installed: the mod's CHANGELOG.md as the library hosts it, fetched and checked against the
// library's list, cut to what is above the installed version's heading. Only a mod hosted in the library can have one. Kept until
// the game closes. Menu thread; the downloads run on a thread of their own, beside the library's jobs.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CAT_NEWS_NONE,      // the author gives no list of changes
    CAT_NEWS_READING,
    CAT_NEWS_OFFLINE,   // it could not be fetched; cat_news_again tries once more
    CAT_NEWS_HERE,      // out has it, as one paragraph
};
// For the update of this row. The first call starts the download. Cheap: may be called each frame.
int cat_news(int row, char *out, size_t cap);
// The list of updates was opened: what could not be fetched is tried again.
void cat_news_again(void);

// The text of a changelog (n bytes of Markdown) about what came after version from, up to version to: its paragraphs and list
// items one after another, headings left out. When it doesn't name from, only the part under to, else under its first heading.
void cat_news_of(const char *md, size_t n, const char *from, const char *to, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
