// SPDX-License-Identifier: Unlicense

#define _GNU_SOURCE

#include "core.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wchar.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// No endwin() here: the curses front-end registers atexit(endwin), so the
// terminal is restored on this exit() without coupling core to curses.
static void fatal_oom(const char *func, int line) {
  int err = errno;
  fprintf(stderr, "menucd: out of memory at %s:%d: %s\n", func, line, strerror(err));
  exit(EXIT_FAILURE);
}

void *xmalloc_at(size_t size, const char *func, int line) {
  void *p = malloc(size);
  if (p == NULL)
    fatal_oom(func, line);
  return p;
}

void *xcalloc_at(size_t n, size_t size, const char *func, int line) {
  void *p = calloc(n, size);
  if (p == NULL)
    fatal_oom(func, line);
  return p;
}

void *xrealloc_at(void *ptr, size_t size, const char *func, int line) {
  void *p = realloc(ptr, size);
  if (p == NULL)
    fatal_oom(func, line);
  return p;
}

char *xstrdup_at(const char *s, const char *func, int line) {
  char *p = strdup(s);
  if (p == NULL)
    fatal_oom(func, line);
  return p;
}

char *xasprintf_at(const char *func, int line, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);

  char *p = xmalloc_at((size_t)len + 1, func, line);
  va_start(ap, fmt);
  vsnprintf(p, (size_t)len + 1, fmt, ap);
  va_end(ap);
  return p;
}

int ci_contains(const char *hay, const char *needle) {
  if (needle[0] == '\0')
    return 1;
  size_t nl = strlen(needle);
  for (const char *p = hay; *p != '\0'; p++)
    if (strncasecmp(p, needle, nl) == 0)
      return 1;
  return 0;
}

char *fit_path(const char *path, int cols) {
  char *text = xstrdup(path);
  size_t len = strlen(text);
  int *widths = xcalloc(len + 1, sizeof *widths); // by byte; 0 inside a character
  int total = 0;

  mbstate_t state;
  memset(&state, 0, sizeof state);
  for (size_t i = 0; i < len;) {
    wchar_t wc;
    size_t n = mbrtowc(&wc, text + i, len - i, &state);
    int w = -1;
    if (n == (size_t)-1 || n == (size_t)-2) {
      memset(&state, 0, sizeof state);
      n = 1;
    } else {
      w = wcwidth(wc);
    }
    if (w < 0) {
      // Not printable: show one '?' per byte.
      for (size_t k = 0; k < n; k++) {
        text[i + k] = '?';
        widths[i + k] = 1;
      }
      w = (int)n;
    } else {
      widths[i] = w;
    }
    total += w;
    i += n;
  }

  size_t start = 0;
  const char *mark = "";
  if (total > cols) {
    if (cols > 3) {
      mark = "...";
      cols -= 3;
    }
    // Stop only at the start of a character, past any zero-width ones.
    while (start < len && (total > cols || widths[start] == 0))
      total -= widths[start++];
  }

  char *out = xasprintf("%s%s", mark, text + start);
  free(widths);
  free(text);
  return out;
}

static int cmp_name(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

int change_dir(const char *path) {
  DIR *d = opendir(path);
  if (d == NULL)
    return -1;
  closedir(d);
  return chdir(path);
}

char **read_dirs(size_t *n_out) {
  DIR *d = opendir(".");
  if (d == NULL)
    return NULL;

  size_t cap = 16;
  size_t n = 0;
  char **names = xmalloc(cap * sizeof *names);

  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
      continue;

    struct stat st;
    if (stat(e->d_name, &st) != 0 || !S_ISDIR(st.st_mode))
      continue;

    if (n == cap) {
      cap *= 2;
      names = xrealloc(names, cap * sizeof *names);
    }
    names[n++] = xstrdup(e->d_name);
  }
  closedir(d);

  qsort(names, n, sizeof *names, cmp_name);
  *n_out = n;
  return names;
}

int mkdir_p(const char *path) {
  char *tmp = xstrdup(path);
  for (char *p = tmp + 1; *p != '\0'; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(tmp, 0700) != 0 && errno != EEXIST) {
        free(tmp);
        return -1;
      }
      *p = '/';
    }
  }
  int rc = (mkdir(tmp, 0700) != 0 && errno != EEXIST) ? -1 : 0;
  free(tmp);
  return rc;
}

char *data_dir(void) {
  const char *xdg = getenv("XDG_DATA_HOME");
  char *base;
  if (xdg != NULL && xdg[0] == '/') {
    base = xstrdup(xdg);
  } else {
    const char *home = getenv("HOME");
    if (home == NULL)
      return NULL;
    base = xasprintf("%s/.local/share", home);
  }

  char *dir = xasprintf("%s/menucd", base);
  free(base);
  return dir;
}

char *save_file_path(void) {
  char *dir = data_dir();
  if (dir == NULL)
    return NULL;

  mkdir_p(dir);
  char *p = xasprintf("%s/bookmarks", dir);
  free(dir);
  return p;
}

int migrate_old_save(const char *new_path) {
  const char *home = getenv("HOME");
  if (home == NULL)
    return 0;

  char *old = xasprintf("%s/.menucd-save", home);

  struct stat st;
  int rc = 0;
  if (stat(new_path, &st) != 0 && stat(old, &st) == 0)
    rc = rename(old, new_path);

  free(old);
  return rc;
}

char **load_bookmarks(const char *path, size_t *n_out) {
  *n_out = 0;
  if (path == NULL)
    return xcalloc(1, sizeof(char *));

  FILE *f = fopen(path, "r");
  if (f == NULL)
    return xcalloc(1, sizeof(char *));

  size_t cap = 8;
  size_t n = 0;
  char **a = xmalloc(cap * sizeof *a);
  char *line = NULL;
  size_t len = 0;
  ssize_t r;
  while ((r = getline(&line, &len, f)) != -1) {
    if (r > 0 && line[r - 1] == '\n')
      line[--r] = '\0';
    if (r == 0)
      continue;

    if (n == cap) {
      cap *= 2;
      a = xrealloc(a, cap * sizeof *a);
    }
    a[n++] = xstrdup(line);
  }
  free(line);
  fclose(f);

  *n_out = n;
  return a;
}

// Close f; a write that failed earlier counts as a failure too.
static int close_written(FILE *f) {
  int failed = ferror(f);
  return (fclose(f) != 0 || failed) ? -1 : 0;
}

static void unlink_keep_errno(const char *path) {
  int err = errno;
  unlink(path);
  errno = err;
}

int save_bookmark(const char *path, const char *dir) {
  if (path == NULL) {
    errno = ENOENT;
    return -1;
  }
  if (dir[strcspn(dir, "\n")] != '\0') {
    errno = EINVAL;
    return -1;
  }

  FILE *f = fopen(path, "a");
  if (f == NULL)
    return -1;

  fprintf(f, "%s\n", dir);
  return close_written(f);
}

int rewrite_bookmarks(const char *path, char **bm, size_t n) {
  if (path == NULL) {
    errno = ENOENT;
    return -1;
  }

  // Replace the file only once the new one is complete, so a full disk can't
  // lose the bookmarks. realpath() keeps a symlinked bookmarks file a symlink.
  char *real = realpath(path, NULL);
  if (real == NULL)
    return -1;
  char *tmp = xasprintf("%s.tmp", real);

  int rc = -1;
  struct stat st;
  FILE *f = stat(real, &st) == 0 ? fopen(tmp, "w") : NULL;
  if (f != NULL) {
    int mode_rc = fchmod(fileno(f), st.st_mode & 07777);
    for (size_t i = 0; mode_rc == 0 && i < n; i++)
      fprintf(f, "%s\n", bm[i]);
    rc = close_written(f);
    if (mode_rc != 0)
      rc = -1;
    if (rc == 0)
      rc = rename(tmp, real);
    if (rc != 0)
      unlink_keep_errno(tmp);
  }
  free(tmp);
  free(real);
  return rc;
}

int quit_to_pwd(void) {
  char cwd[PATH_MAX];
  if (getcwd(cwd, sizeof cwd) == NULL)
    return -1;
  // The wrapper's $(cat ...) strips trailing newlines, so it would cd elsewhere.
  if (cwd[strlen(cwd) - 1] == '\n') {
    errno = EINVAL;
    return -1;
  }

  const char *path = getenv(CD_FILE_ENV);
  if (path == NULL) {
    errno = ENOENT;
    return -1;
  }

  FILE *f = fopen(path, "w");
  if (f == NULL)
    return -1;

  fprintf(f, "%s\n", cwd);
  if (close_written(f) != 0) {
    unlink_keep_errno(path); // the wrapper would cd to a partial path
    return -1;
  }
  return 0;
}
