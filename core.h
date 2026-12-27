// SPDX-License-Identifier: Unlicense

#pragma once

#include <stddef.h>
#include <stdio.h>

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

// Screen columns text takes in the current locale, counted as fit_path does.
int text_width(const char *text);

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

typedef struct {
  char *path;
  char *label; // branch name, "detached <commit>", or "bare"
  int bare;    // label can't tell: a branch may be called "bare"
} worktree;

// Parse the output of git worktree list --porcelain, whose lines end in delim
// (NUL with -z). Malloc'd, never NULL.
worktree *parse_worktrees(FILE *f, int delim, size_t *n_out);

// The worktrees of the repository holding the current directory. On failure,
// returns NULL and points *why at a message for the user.
worktree *read_worktrees(size_t *n_out, const char **why);
void free_worktrees(worktree *wt, size_t n);

// Index of the worktree that dir is in, or n. Worktrees can be nested; the
// innermost one wins.
size_t find_worktree(const worktree *wt, size_t n, const char *dir);
