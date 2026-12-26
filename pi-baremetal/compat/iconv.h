// Minimal iconv for the bare-metal Circle build (newlib is built without iconv).
// See iconv_passthrough.c for why a byte-for-byte copy is correct on this platform.
#ifndef FT2_COMPAT_ICONV_H
#define FT2_COMPAT_ICONV_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void *iconv_t;

iconv_t iconv_open(const char *tocode, const char *fromcode);
size_t iconv(iconv_t cd, char **inbuf, size_t *inbytesleft, char **outbuf, size_t *outbytesleft);
int iconv_close(iconv_t cd);

#ifdef __cplusplus
}
#endif

#endif
