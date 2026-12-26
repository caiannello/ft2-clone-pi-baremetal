// Wrapper around circle-newlib's <dirent.h>, whose struct dirent has no d_type member.
// ft2-clone reads d_type; reporting DT_UNKNOWN makes it fall back to stat(), which works here.
#ifndef FT2_COMPAT_DIRENT_H
#define FT2_COMPAT_DIRENT_H

#include_next <dirent.h>
#include <string.h>

#ifndef DT_UNKNOWN
#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8
#define DT_LNK 10
#endif

struct ft2_compat_dirent
{
	ino_t d_ino;
	unsigned char d_type;
	char d_name[sizeof (((struct dirent *)0)->d_name)];
};

static inline struct ft2_compat_dirent *ft2_compat_readdir(DIR *dir)
{
	static struct ft2_compat_dirent ent; // same lifetime rules as POSIX readdir()

	struct dirent *e = readdir(dir);
	if (e == NULL)
		return NULL;

	ent.d_ino = e->d_ino;
	ent.d_type = DT_UNKNOWN;
	strncpy(ent.d_name, e->d_name, sizeof (ent.d_name) - 1);
	ent.d_name[sizeof (ent.d_name) - 1] = '\0';

	return &ent;
}

#define dirent ft2_compat_dirent
#define readdir ft2_compat_readdir

#endif
