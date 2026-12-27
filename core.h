// SPDX-License-Identifier: Unlicense

#pragma once

#include <stddef.h>

// Allocation wrappers that abort (with a strerror message) when malloc
// returns NULL, so callers never branch on OOM.
void *xmalloc_at(size_t size, const char *func, int line);
void *xcalloc_at(size_t n, size_t size, const char *func, int line);
void *xrealloc_at(void *ptr, size_t size, const char *func, int line);
char *xstrdup_at(const char *s, const char *func, int line);
__attribute__((format(printf, 3, 4))) char *xasprintf_at(const char *func, int line,
                                                         const char *fmt, ...);

#define xmalloc(size) xmalloc_at((size), __func__, __LINE__)
#define xcalloc(n, size) xcalloc_at((n), (size), __func__, __LINE__)
#define xrealloc(ptr, size) xrealloc_at((ptr), (size), __func__, __LINE__)
#define xstrdup(s) xstrdup_at((s), __func__, __LINE__)
#define xasprintf(...) xasprintf_at(__func__, __LINE__, __VA_ARGS__)

// Create every component of path (like mkdir -p), mode 0700.
int mkdir_p(const char *path);

// $XDG_DATA_HOME/menucd (default ~/.local/share/menucd), malloc'd; NULL
// when neither XDG_DATA_HOME nor HOME is usable.
char *data_dir(void);

// $XDG_DATA_HOME/menucd/bookmarks, creating the directory. NULL on no HOME.
char *save_file_path(void);

// One-time move of the legacy ~/.menucd-save into the XDG location. Having
// nothing to move is success. Returns 0, or -1 with errno set.
int migrate_old_save(const char *new_path);

// The wrapper creates a private file and passes its path in this variable.
#define CD_FILE_ENV "MENUCD_CD_FILE"

// Malloc'd copy of path that fits in cols screen columns in the current locale.
// A longer path loses its start, marked with "...". Unprintable bytes become '?'.
char *fit_path(const char *path, int cols);

// Case-insensitive substring match; an empty needle matches everything.
int ci_contains(const char *hay, const char *needle);

// chdir to path, but only if it can also be listed. Returns 0, or -1 with
// errno set.
int change_dir(const char *path);

// Sorted, malloc'd array of the current directory's subdirectory names. NULL
// with errno set when the directory can't be read.
char **read_dirs(size_t *n_out);

// Saved bookmarks, one malloc'd line each (blanks skipped). Never NULL.
char **load_bookmarks(const char *path, size_t *n_out);
// Both return 0, or -1 with errno set. Saving fails with EINVAL when dir
// contains a newline, which the file can't hold. A failed rewrite leaves the
// existing file as it was.
int save_bookmark(const char *path, const char *dir);
int rewrite_bookmarks(const char *path, char **bm, size_t n);

// Write the current directory to the file named by CD_FILE_ENV. Returns 0,
// or -1 with errno set and no file left behind.
int quit_to_pwd(void);
