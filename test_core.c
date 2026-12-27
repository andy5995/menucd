// SPDX-License-Identifier: Unlicense

#define _GNU_SOURCE

#include "core.h"

// The tests are assert() calls, so keep them in a -Db_ndebug=true build.
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char test_dir[] = "/tmp/menucd_unit.XXXXXX"; // made by main()

static char *test_path(const char *name) { return xasprintf("%s/%s", test_dir, name); }

static void data_dir_xdg(void) {
  setenv("XDG_DATA_HOME", "/tmp/xdgtest", 1);
  char *d = data_dir();
  assert(d != NULL);
  assert(strcmp(d, "/tmp/xdgtest/menucd") == 0);
  free(d);
}

static void data_dir_home_fallback(void) {
  unsetenv("XDG_DATA_HOME");
  setenv("HOME", "/home/tester", 1);
  char *d = data_dir();
  assert(d != NULL);
  assert(strcmp(d, "/home/tester/.local/share/menucd") == 0);
  free(d);
}

static void data_dir_relative_xdg_ignored(void) {
  // XDG spec: a relative XDG_DATA_HOME must be ignored; fall back to HOME.
  setenv("XDG_DATA_HOME", "relative/path", 1);
  setenv("HOME", "/home/tester", 1);
  char *d = data_dir();
  assert(strcmp(d, "/home/tester/.local/share/menucd") == 0);
  free(d);
  unsetenv("XDG_DATA_HOME");
}

static void quit_uses_wrapper_file(void) {
  unsetenv(CD_FILE_ENV);
  assert(quit_to_pwd() == -1);

  char *p = test_path("cd");
  char cwd[4096], line[4096];
  assert(getcwd(cwd, sizeof cwd) != NULL);
  setenv(CD_FILE_ENV, p, 1);
  assert(quit_to_pwd() == 0);
  FILE *f = fopen(p, "r");
  assert(f != NULL && fgets(line, sizeof line, f) != NULL);
  fclose(f);
  line[strcspn(line, "\n")] = '\0';
  assert(strcmp(line, cwd) == 0);
  unlink(p);
  free(p);
  unsetenv(CD_FILE_ENV);
}

static void check_fit(const char *path, int cols, const char *want) {
  char *got = fit_path(path, cols);
  assert(strcmp(got, want) == 0);
  free(got);
}

static void fit_path_columns(void) {
  check_fit("/usr/share/doc", 14, "/usr/share/doc");
  check_fit("/usr/share/doc", 10, "...are/doc");
  check_fit("/a\nb", 10, "/a?b");

  // Three bytes and two columns each. Skipped where no UTF-8 locale exists.
  if (setlocale(LC_CTYPE, "C.UTF-8") == NULL && setlocale(LC_CTYPE, "en_US.UTF-8") == NULL)
    return;
  check_fit("/\u65e5\u672c\u8a9e", 7, "/\u65e5\u672c\u8a9e");
  check_fit("/\u65e5\u672c\u8a9e", 6, "...\u8a9e");
  check_fit("/\xe9", 7, "/?");
  assert(text_width("(\u65e5\u672c)") == 6);
  setlocale(LC_CTYPE, "C");
}

static void bookmark_roundtrip(void) {
  char *p = test_path("bm");
  assert(save_bookmark(p, "/a") == 0);
  assert(save_bookmark(p, "/b with space") == 0);

  size_t n = 0;
  char **bm = load_bookmarks(p, &n);
  assert(n == 2);
  assert(strcmp(bm[0], "/a") == 0);
  assert(strcmp(bm[1], "/b with space") == 0);

  struct stat st;
  assert(chmod(p, 0600) == 0);
  assert(rewrite_bookmarks(p, bm + 1, 1) == 0);
  assert(stat(p, &st) == 0 && (st.st_mode & 0777) == 0600);
  for (size_t i = 0; i < n; i++)
    free(bm[i]);
  free(bm);

  bm = load_bookmarks(p, &n);
  assert(n == 1);
  assert(strcmp(bm[0], "/b with space") == 0);
  free(bm[0]);
  free(bm);
  unlink(p);
  free(p);
}

static void save_failure_reported(void) {
  char *missing = test_path("no_such_dir/bm");
  assert(save_bookmark(missing, "/a") == -1);
  assert(errno == ENOENT);
  assert(rewrite_bookmarks(missing, NULL, 0) == -1);
  free(missing);

  char *p = test_path("nl");
  assert(save_bookmark(p, "/a\nb") == -1);
  assert(errno == EINVAL);
  free(p);
}

static void worktrees_parsed(void) {
  FILE *f = tmpfile();
  assert(f != NULL);
  fputs("worktree /src/app\nHEAD 1111111aaaa\nbranch refs/heads/trunk\n\n"
        "worktree /src/app/wt/my fix\nHEAD 2222222bbbb\nbranch refs/heads/fix/a-b\n"
        "locked in use\n\n"
        "worktree /src/app-old\nHEAD 3333333cccc\ndetached\nprunable gone\n\n"
        "worktree /src/app.git\nbare\n\n",
        f);
  rewind(f);
  size_t n = 0;
  worktree *wt = parse_worktrees(f, '\n', &n);
  fclose(f);
  assert(n == 4);
  assert(strcmp(wt[0].path, "/src/app") == 0 && strcmp(wt[0].label, "trunk") == 0);
  assert(strcmp(wt[1].path, "/src/app/wt/my fix") == 0 && strcmp(wt[1].label, "fix/a-b") == 0);
  assert(strcmp(wt[2].label, "detached 3333333") == 0);
  assert(strcmp(wt[3].label, "bare") == 0);

  assert(find_worktree(wt, n, "/src/app/lib") == 0);
  assert(find_worktree(wt, n, "/src/app/wt/my fix/lib") == 1); // nested: innermost wins
  assert(find_worktree(wt, n, "/src/app-old") == 2);           // not a prefix match of 0
  assert(find_worktree(wt, n, "/elsewhere") == n);
  free_worktrees(wt, n);
}

// Create an executable git in test_dir that runs script.
static void fake_git(const char *script) {
  char *path = test_path("git");
  FILE *f = fopen(path, "w");
  assert(f != NULL);
  // The caller's PATH holds only this git, and printf is not a builtin everywhere.
  fprintf(f, "#!/bin/sh\nPATH=/usr/bin:/bin\n%s\n", script);
  assert(fclose(f) == 0);
  assert(chmod(path, 0700) == 0);
  free(path);
}

static void worktrees_from_git(void) {
  char *old_path = xstrdup(getenv("PATH"));
  setenv("PATH", test_dir, 1); // only the fake git can be found
  char *script;

  size_t n = 0;
  const char *no_git = NULL;
  assert(read_worktrees(&n, &no_git) == NULL);
  assert(no_git != NULL);

  fake_git("echo 'fatal: not a git repository' >&2; exit 128");
  const char *why = NULL;
  assert(read_worktrees(&n, &why) == NULL);
  assert(why != NULL && strcmp(why, no_git) != 0); // the user can tell them apart

  // A normal checkout has a .git, here in test_dir. Its path may hold a newline.
  char *dot_git = test_path(".git");
  assert(mkdir(dot_git, 0700) == 0);
  script = xasprintf("[ \"$*\" = 'worktree list --porcelain -z' ] || exit 1\n"
                     "printf 'worktree %s\\0branch refs/heads/trunk\\0\\0'\n"
                     "printf 'worktree /new\\nline\\0branch refs/heads/b\\0\\0'",
                     test_dir);
  fake_git(script);
  free(script);
  worktree *wt = read_worktrees(&n, &why);
  assert(wt != NULL && n == 2);
  assert(strcmp(wt[0].path, test_dir) == 0 && strcmp(wt[0].label, "trunk") == 0);
  assert(strcmp(wt[1].path, "/new\nline") == 0 && strcmp(wt[1].label, "b") == 0);
  free_worktrees(wt, n);

  // git before 2.36 rejects -z.
  script = xasprintf("[ \"$4\" = -z ] && exit 129\n"
                     "echo 'worktree %s'; echo 'branch refs/heads/old'",
                     test_dir);
  fake_git(script);
  free(script);
  wt = read_worktrees(&n, &why);
  assert(wt != NULL && n == 1 && strcmp(wt[0].label, "old") == 0);
  free_worktrees(wt, n);

  // In a submodule, git lists its internal directory; -C there finds the checkout.
  // A branch named bare must not pass for a bare repository.
  fake_git("[ \"$1 $2\" = '-C /sup/modules/s' ] && { echo /sup/s; exit; }\n"
           "[ \"$1\" = worktree ] || exit 1\n"
           "printf 'worktree /sup/modules/s\\0branch refs/heads/bare\\0\\0'");
  wt = read_worktrees(&n, &why);
  assert(wt != NULL && n == 1 && strcmp(wt[0].path, "/sup/s") == 0);
  free_worktrees(wt, n);

  // When the checkout can't be found, the row is left out.
  fake_git("[ \"$1\" = worktree ] || exit 1\n"
           "printf 'worktree /sep.git\\0branch refs/heads/trunk\\0\\0'\n"
           "printf 'worktree /linked\\0branch refs/heads/b\\0\\0'");
  wt = read_worktrees(&n, &why);
  assert(wt != NULL && n == 1 && strcmp(wt[0].path, "/linked") == 0);
  free_worktrees(wt, n);

  setenv("PATH", old_path, 1);
  free(old_path);
  rmdir(dot_git);
  free(dot_git);
  char *git = test_path("git");
  unlink(git);
  free(git);
}

static void ci_match(void) {
  assert(ci_contains("Documents", "doc")); // case-insensitive
  assert(ci_contains("Documents", "MENT"));
  assert(ci_contains("anything", "")); // empty needle matches
  assert(!ci_contains("abc", "xyz"));
  assert(!ci_contains("ab", "abc")); // needle longer than haystack
}

static void load_missing_is_empty(void) {
  size_t n = 99;
  char *p = test_path("missing");
  char **bm = load_bookmarks(p, &n);
  free(p);
  assert(bm != NULL);
  assert(n == 0);
  free(bm);
}

static const struct {
  const char *name;
  void (*fn)(void);
} tests[] = {
    {"data_dir_xdg", data_dir_xdg},
    {"data_dir_home_fallback", data_dir_home_fallback},
    {"data_dir_relative_xdg_ignored", data_dir_relative_xdg_ignored},
    {"quit_uses_wrapper_file", quit_uses_wrapper_file},
    {"fit_path_columns", fit_path_columns},
    {"worktrees_parsed", worktrees_parsed},
    {"worktrees_from_git", worktrees_from_git},
    {"ci_match", ci_match},
    {"bookmark_roundtrip", bookmark_roundtrip},
    {"save_failure_reported", save_failure_reported},
    {"load_missing_is_empty", load_missing_is_empty},
};

int main(void) {
  assert(mkdtemp(test_dir) != NULL);
  size_t n = sizeof tests / sizeof tests[0];
  for (size_t i = 0; i < n; i++) {
    printf("test_%s\n", tests[i].name);
    tests[i].fn();
  }
  assert(rmdir(test_dir) == 0); // every test removed its files
  printf("%zu tests passed\n", n);
  return 0;
}
