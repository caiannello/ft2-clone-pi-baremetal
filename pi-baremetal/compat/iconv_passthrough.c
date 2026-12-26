/*
** ft2-clone converts between its internal CP850 strings and the OS's filename encoding with
** iconv ("850" <-> "UTF-8") on non-Windows systems.
**
** On Circle, file names go through FatFs, which is configured with FF_CODE_PAGE 850 and the
** ANSI/OEM API (FF_LFN_UNICODE 0). FatFs converts between CP850 and the UTF-16 long file
** names on the card. The "OS encoding" ft2 sees is therefore CP850 already, and the correct
** conversion is a byte-for-byte copy. A PC still sees proper Unicode names on the card.
**
** Text that the SDL shim generates (SDL_TEXTINPUT) must also be CP850 for the same reason.
*/

#include <errno.h>
#include <string.h>
#include <fatfs/ffconf.h>
#include "iconv.h"

#if FF_LFN_UNICODE != 0 || FF_CODE_PAGE != 850
#error "FatFs is no longer configured for CP850 OEM names: replace this pass-through with a real CP850<->UTF-8 converter"
#endif

static int dummyHandle;

iconv_t iconv_open(const char *tocode, const char *fromcode)
{
	(void)tocode;
	(void)fromcode;
	return (iconv_t)&dummyHandle;
}

size_t iconv(iconv_t cd, char **inbuf, size_t *inbytesleft, char **outbuf, size_t *outbytesleft)
{
	(void)cd;

	if (inbuf == NULL || *inbuf == NULL) // flush/reset request: no shift state to flush
		return 0;

	size_t n = *inbytesleft;
	if (n > *outbytesleft)
		n = *outbytesleft;

	memcpy(*outbuf, *inbuf, n);
	*inbuf += n;
	*outbuf += n;
	*inbytesleft -= n;
	*outbytesleft -= n;

	if (*inbytesleft > 0)
	{
		errno = E2BIG;
		return (size_t)-1;
	}

	return 0;
}

int iconv_close(iconv_t cd)
{
	(void)cd;
	return 0;
}
