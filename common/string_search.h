#ifndef BZ_STRING_SEARCH_H
#define BZ_STRING_SEARCH_H

#include <stdint.h>
#include <string.h>

#ifdef _WIN32
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define strcasestr bz_strcasestr
#else
#include <strings.h>
#endif

/* GNU strcasestr is not declared in all builds. Fixed-width fields can also fill their entire slot without a NUL. */
static inline char const *bz_strncasestr(char const *text, char const *word, size_t size) {
    size_t const length = strlen(word);
    if (!length) return text;
    for (; size >= length && *text; text++, size--)
        if (!strncasecmp(text, word, length)) return text;
    return NULL;
}

static inline char const *bz_strcasestr(char const *text, char const *word) { return bz_strncasestr(text, word, SIZE_MAX); }

#endif
