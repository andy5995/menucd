// SPDX-License-Identifier: Unlicense

#define _GNU_SOURCE

#include "core.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// Characters of a commit hash to show for a detached worktree.
enum { SHORT_HASH_LEN = 7 };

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

// Replace the unprintable bytes of text with '?', and return its width in
// screen columns. widths gets the width of each character at its first byte;
// its other bytes keep the 0 they start with.
static int measure(char *text, int *widths) {
  size_t len = strlen(text);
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
      w = iswprint((wint_t)wc) ? wcwidth(wc) : -1;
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
  return total;
}

int text_width(const char *text) {
  char *copy = xstrdup(text);
  int *widths = xcalloc(strlen(copy) + 1, sizeof *widths);
  int total = measure(copy, widths);
  free(widths);
  free(copy);
  return total;
}

char *fit_path(const char *path, int cols) {
  char *text = xstrdup(path);
  size_t len = strlen(text);
  int *widths = xcalloc(len + 1, sizeof *widths);
  int total = measure(text, widths);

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

// Return the rest of line if it starts with prefix, else NULL.
static const char *after(const char *line, const char *prefix) {
  size_t n = strlen(prefix);
  return strncmp(line, prefix, n) == 0 ? line + n : NULL;
}

// Takes ownership of label.
static void set_label(worktree *w, char *label) {
  free(w->label);
  w->label = label;
}

worktree *parse_worktrees(FILE *f, int delim, size_t *n_out) {
  size_t cap = 8;
  size_t n = 0;
  worktree *a = xmalloc(cap * sizeof *a);
  char *line = NULL;
  size_t len = 0;
  ssize_t r;
  char commit[SHORT_HASH_LEN + 1] = "";
  while ((r = getdelim(&line, &len, delim, f)) != -1) {
    if (r > 0 && line[r - 1] == delim)
      line[r - 1] = '\0';

    const char *v;
    if ((v = after(line, "worktree ")) != NULL) {
      if (n == cap) {
        cap *= 2;
        a = xrealloc(a, cap * sizeof *a);
      }
      a[n].path = xstrdup(v);
      a[n].label = xstrdup("");
      a[n].bare = 0;
      n++;
      commit[0] = '\0';
    } else if (n == 0) {
      continue;
    } else if ((v = after(line, "HEAD ")) != NULL) {
      snprintf(commit, sizeof commit, "%.*s", SHORT_HASH_LEN, v);
    } else if ((v = after(line, "branch ")) != NULL) {
      const char *name = after(v, "refs/heads/");
      set_label(&a[n - 1], xstrdup(name ? name : v));
    } else if (strcmp(line, "detached") == 0) {
      set_label(&a[n - 1], xasprintf("detached %s", commit));
    } else if (strcmp(line, "bare") == 0) {
      set_label(&a[n - 1], xstrdup("bare"));
      a[n - 1].bare = 1;
    }
  }
  free(line);
  *n_out = n;
  return a;
}

// Run a git command and return its output without the final newline, or NULL
// if it failed.
static char *git_output(const char *command) {
  FILE *p = popen(command, "r");
  if (p == NULL)
    return NULL;
  char *out = NULL;
  size_t len = 0;
  ssize_t r = getdelim(&out, &len, '\0', p); // no NUL in the output: read it all
  if (pclose(p) != 0 || r < 1) {
    free(out);
    return NULL;
  }
  if (out[r - 1] == '\n')
    out[r - 1] = '\0';
  return out;
}

// For a submodule, or a repository made with --separate-git-dir, git lists its
// internal directory as the main worktree. Put the real checkout there, or
// remove the row if git can't tell where that is.
static void fix_main_worktree(worktree *wt, size_t *n) {
  if (*n == 0 || wt[0].bare)
    return;
  char *dot_git = xasprintf("%s/.git", wt[0].path);
  struct stat st;
  int is_checkout = lstat(dot_git, &st) == 0;
  free(dot_git);
  if (is_checkout)
    return;

  // Passed through the environment, so the path needs no shell quoting.
  setenv("MENUCD_GIT_DIR", wt[0].path, 1);
  char *top = git_output("git -C \"$MENUCD_GIT_DIR\" rev-parse --show-toplevel 2>/dev/null");
  unsetenv("MENUCD_GIT_DIR");
  if (top == NULL)
    top = git_output("git rev-parse --show-toplevel 2>/dev/null");

  int listed = 0;
  for (size_t i = 1; top != NULL && i < *n; i++)
    listed |= strcmp(wt[i].path, top) == 0;
  if (top != NULL && !listed) {
    free(wt[0].path);
    wt[0].path = top;
    return;
  }
  free(top);
  free(wt[0].path);
  free(wt[0].label);
  (*n)--;
  memmove(wt, wt + 1, *n * sizeof *wt);
}

static worktree *list_worktrees(const char *command, int delim, size_t *n, int *status) {
  FILE *p = popen(command, "r");
  if (p == NULL) {
    *status = -1;
    return NULL;
  }
  worktree *wt = parse_worktrees(p, delim, n);
  *status = pclose(p);
  if (*status == 0)
    return wt;
  free_worktrees(wt, *n);
  return NULL;
}

worktree *read_worktrees(size_t *n_out, const char **why) {
  // sh may complain on the terminal itself when its directory is gone.
  char cwd[PATH_MAX];
  if (getcwd(cwd, sizeof cwd) == NULL) {
    *why = "The current directory can't be read";
    return NULL;
  }

  // A window resize would interrupt reading from git and cut the list short.
  sigset_t winch, old;
  sigemptyset(&winch);
  sigaddset(&winch, SIGWINCH);
  sigprocmask(SIG_BLOCK, &winch, &old);

  int status;
  worktree *wt =
      list_worktrees("git worktree list --porcelain -z 2>/dev/null", '\0', n_out, &status);
  // git older than 2.36 has no -z and exits with 129, its usage error.
  if (WIFEXITED(status) && WEXITSTATUS(status) == 129)
    wt = list_worktrees("git worktree list --porcelain 2>/dev/null", '\n', n_out, &status);
  if (wt != NULL)
    fix_main_worktree(wt, n_out);

  sigprocmask(SIG_SETMASK, &old, NULL);

  if (wt == NULL) {
    // 127 is the shell's "command not found".
    int missing = WIFEXITED(status) && WEXITSTATUS(status) == 127;
    *why = missing ? "git is not installed" : "git found no usable repository here";
  }
  return wt;
}

void free_worktrees(worktree *wt, size_t n) {
  for (size_t i = 0; i < n; i++) {
    free(wt[i].path);
    free(wt[i].label);
  }
  free(wt);
}

size_t find_worktree(const worktree *wt, size_t n, const char *dir) {
  size_t best = n;
  size_t best_len = 0;
  for (size_t i = 0; i < n; i++) {
    const char *rest = after(dir, wt[i].path);
    size_t len = strlen(wt[i].path);
    if (rest != NULL && (*rest == '\0' || *rest == '/') && len > best_len) {
      best = i;
      best_len = len;
    }
  }
  return best;
}
