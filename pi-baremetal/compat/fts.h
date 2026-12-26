// Minimal BSD fts(3) subset for the bare-metal Circle build: enough for ft2-clone's
// recursive directory delete (physical walk, directories reported pre- and post-order).
#ifndef FT2_COMPAT_FTS_H
#define FT2_COMPAT_FTS_H

#ifdef __cplusplus
extern "C" {
#endif

// fts_open() options (accepted and ignored: there are no links or mount points on FatFs)
#define FTS_COMFOLLOW 0x001
#define FTS_LOGICAL   0x002
#define FTS_NOCHDIR   0x004
#define FTS_NOSTAT    0x008
#define FTS_PHYSICAL  0x010
#define FTS_SEEDOT    0x020
#define FTS_XDEV      0x040

// fts_info values
#define FTS_D       1  // directory, pre-order
#define FTS_DC      2  // directory that causes a cycle
#define FTS_DEFAULT 3
#define FTS_DNR     4  // directory that cannot be read
#define FTS_DOT     5
#define FTS_DP      6  // directory, post-order
#define FTS_ERR     7
#define FTS_F       8  // regular file
#define FTS_INIT    9
#define FTS_NS      10 // stat() failed
#define FTS_NSOK    11
#define FTS_SL      12
#define FTS_SLNONE  13

typedef struct _ftsent
{
	unsigned short fts_info;
	char *fts_accpath; // path usable to access the entry (same as fts_path here)
	char *fts_path;
	short fts_level;
} FTSENT;

typedef struct _fts FTS;

FTS *fts_open(char * const *path_argv, int options, int (*compar)(const FTSENT **, const FTSENT **));
FTSENT *fts_read(FTS *ftsp);
int fts_close(FTS *ftsp);

#ifdef __cplusplus
}
#endif

#endif
