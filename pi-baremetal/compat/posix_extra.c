// POSIX functions that ft2-clone uses but circle-newlib does not provide.

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// access(): existence check through stat(); FatFs has no permission bits worth checking
int access(const char *path, int mode)
{
	(void)mode;

	struct stat st;
	if (path == NULL || stat(path, &st) != 0)
	{
		errno = ENOENT;
		return -1;
	}

	return 0;
}

// sigaction(): signals are never raised on bare metal (Circle's exception handler reports
// crashes), so just remember the handler and report success.
int sigaction(int sig, const struct sigaction *act, struct sigaction *oact)
{
	static struct sigaction actions[NSIG];

	if (sig <= 0 || sig >= NSIG)
	{
		errno = EINVAL;
		return -1;
	}

	if (oact != NULL)
		*oact = actions[sig];

	if (act != NULL)
		actions[sig] = *act;

	return 0;
}
