// Minimal fts(3) for the bare-metal Circle build. The whole tree is collected at fts_open()
// time, so callers may delete entries while iterating (which is what ft2-clone does).

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>	// compat/dirent.h (must use <> so that its #include_next works)
#include "fts.h"

struct _fts
{
	FTSENT *entries;
	size_t count, capacity, next;
};

static int addEntry(FTS *fts, const char *path, unsigned short info, short level)
{
	if (fts->count == fts->capacity)
	{
		size_t newCap = (fts->capacity == 0) ? 64 : fts->capacity * 2;
		FTSENT *p = (FTSENT *)realloc(fts->entries, newCap * sizeof (FTSENT));
		if (p == NULL)
			return -1;

		fts->entries = p;
		fts->capacity = newCap;
	}

	char *copy = strdup(path);
	if (copy == NULL)
		return -1;

	FTSENT *e = &fts->entries[fts->count++];
	e->fts_info = info;
	e->fts_path = copy;
	e->fts_accpath = copy;
	e->fts_level = level;
	return 0;
}

static int walk(FTS *fts, const char *path, short level)
{
	struct stat st;
	if (stat(path, &st) != 0)
		return addEntry(fts, path, FTS_NS, level);

	if (!S_ISDIR(st.st_mode))
		return addEntry(fts, path, FTS_F, level);

	DIR *dir = opendir(path);
	if (dir == NULL)
		return addEntry(fts, path, FTS_DNR, level);

	if (addEntry(fts, path, FTS_D, level) != 0)
	{
		closedir(dir);
		return -1;
	}

	const size_t pathLen = strlen(path);
	struct dirent *de;
	while ((de = readdir(dir)) != NULL)
	{
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;

		char *child = (char *)malloc(pathLen + 1 + strlen(de->d_name) + 1);
		if (child == NULL)
		{
			closedir(dir);
			return -1;
		}

		strcpy(child, path);
		if (pathLen > 0 && path[pathLen-1] != '/')
			strcat(child, "/");
		strcat(child, de->d_name);

		int rc = walk(fts, child, level + 1);
		free(child);
		if (rc != 0)
		{
			closedir(dir);
			return -1;
		}
	}
	closedir(dir);

	return addEntry(fts, path, FTS_DP, level);
}

FTS *fts_open(char * const *path_argv, int options, int (*compar)(const FTSENT **, const FTSENT **))
{
	(void)options;
	(void)compar;

	FTS *fts = (FTS *)calloc(1, sizeof (FTS));
	if (fts == NULL)
		return NULL;

	for (; *path_argv != NULL; path_argv++)
	{
		if (walk(fts, *path_argv, 0) != 0)
		{
			fts_close(fts);
			return NULL;
		}
	}

	return fts;
}

FTSENT *fts_read(FTS *fts)
{
	if (fts == NULL || fts->next >= fts->count)
		return NULL;

	return &fts->entries[fts->next++];
}

int fts_close(FTS *fts)
{
	if (fts == NULL)
		return 0;

	for (size_t i = 0; i < fts->count; i++)
		free(fts->entries[i].fts_path);

	free(fts->entries);
	free(fts);
	return 0;
}
