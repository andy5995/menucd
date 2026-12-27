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

  const char *p = "/tmp/menucd_unit_cd";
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
  setlocale(LC_CTYPE, "C");
}

static void bookmark_roundtrip(void) {
  const char *p = "/tmp/menucd_unit_bm";
  unlink(p);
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
}

static void save_failure_reported(void) {
  assert(save_bookmark("/tmp/menucd_no_such_dir_xyz/bm", "/a") == -1);
  assert(errno == ENOENT);
  assert(save_bookmark("/tmp/menucd_unit_nl", "/a\nb") == -1);
  assert(errno == EINVAL);
  assert(rewrite_bookmarks("/tmp/menucd_no_such_dir_xyz/bm", NULL, 0) == -1);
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
  char **bm = load_bookmarks("/tmp/menucd_does_not_exist_xyz", &n);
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
    {"ci_match", ci_match},
    {"bookmark_roundtrip", bookmark_roundtrip},
    {"save_failure_reported", save_failure_reported},
    {"load_missing_is_empty", load_missing_is_empty},
};

int main(void) {
  size_t n = sizeof tests / sizeof tests[0];
  for (size_t i = 0; i < n; i++) {
    printf("test_%s\n", tests[i].name);
    tests[i].fn();
  }
  printf("%zu tests passed\n", n);
  return 0;
}
