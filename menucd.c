// SPDX-License-Identifier: Unlicense

#include "config.h"
#include "core.h"

#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined HAVE_NCURSESW_MENU_H
#include <ncursesw/menu.h>
#elif defined HAVE_NCURSES_MENU_H
#include <ncurses/menu.h>
#elif defined HAVE_MENU_H
#include <menu.h>
#else
#error "SysV-compatible curses menu header required"
#endif

#if defined HAVE_NCURSESW_CURSES_H
#include <ncursesw/curses.h>
#elif defined HAVE_NCURSES_CURSES_H
#include <ncurses/curses.h>
#elif defined HAVE_NCURSES_H
#include <ncurses.h>
#elif defined HAVE_CURSES_H
#include <curses.h>
#else
#error "curses header required"
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define MENU_MARK " > "

// Columns a worktree's path always gets, however long its branch name is.
enum { MIN_PATH_COLS = 10 };

// Bytes for a search filter, including the final NUL.
enum { QUERY_SIZE = 128 };

enum {
  PAIR_BAR = 1,
  PAIR_HELP,
};

typedef enum {
  E_PARENT,
  E_BOOKMARK,
  E_DIR,
  E_WORKTREE,
  E_INFO,
} etype;

typedef struct {
  etype type;
  char *display;   // shown in the menu
  char *path;      // chdir target, or NULL
  size_t bm_index; // index into the bookmark array, for E_BOOKMARK
} entry;

// Everything read from disk for one screen, plus the menu rows made from it.
typedef struct {
  char **dirs;
  size_t n_dir;
  char **bm;
  size_t n_bm;
  entry *entries;
  size_t n_entries;
} listing;

typedef enum {
  VIEW_DIRS, // bookmarks and subdirectories
  VIEW_WORKTREES,
} view;

typedef struct {
  int color;
  view view;
  int search_mode;
  char query[QUERY_SIZE];
  char dirs_query[QUERY_SIZE]; // the VIEW_DIRS filter, kept while in another view
  char status[256];            // shown in the bottom bar until the next key press
  int running;
  int no_wrapper;     // 'q' was pressed without the shell function
  char *bookmarks;    // the bookmarks file, or NULL
  char cwd[PATH_MAX]; // "?" when it can't be read
  int cwd_err;        // errno from reading cwd, or 0
} ui_state;

static void init_colors(void) {
  if (!has_colors())
    return;

  start_color();
  use_default_colors();
  init_pair(PAIR_BAR, COLOR_WHITE, COLOR_BLUE);
  init_pair(PAIR_HELP, COLOR_YELLOW, COLOR_BLACK);
}

static void end_curses(void) { endwin(); }

// Modal key-binding help; any key dismisses it.
static void show_help(void) {
  static const char *lines[] = {
      "menucd key bindings",
      "",
      "  Up/Down, PgUp/PgDn   move the selection",
      "  Backspace            go up, or back from worktrees",
      "  Enter                cd into the selected item",
      "  s                    bookmark this dir or the worktree",
      "  d                    delete the bookmark under cursor",
      "  /                    search / filter as you type",
      "  w                    git worktrees only / back",
      "  q                    quit to the current directory",
      "  x / ESC              cancel (no directory change)",
      "  ?                    this help",
      "",
      "  press any key to return",
  };
  int n = (int)(sizeof lines / sizeof lines[0]);
  int w = 0;
  for (int i = 0; i < n; i++)
    if ((int)strlen(lines[i]) > w)
      w = (int)strlen(lines[i]);

  // Room for the border and a space beside it, as far as the screen allows.
  int h = n + 2 < LINES ? n + 2 : LINES;
  w = w + 4 < COLS ? w + 4 : COLS;
  WINDOW *win = newwin(h, w, (LINES - h) / 2, (COLS - w) / 2);
  if (win == NULL)
    return;
  for (int i = 0; i < h - 2; i++)
    mvwaddnstr(win, i + 1, 2, lines[i], w - 3);
  box(win, 0, 0);
  wrefresh(win);
  wgetch(win);
  delwin(win);
}

// Fill row with attr and print the text over it.
static void draw_bar(int row, chtype attr, const char *fmt, ...) {
  attron(attr);
  mvhline(row, 0, ' ', COLS);
  move(row, 0);
  va_list ap;
  va_start(ap, fmt);
  vw_printw(stdscr, fmt, ap);
  va_end(ap);
  attroff(attr);
}

static chtype footer_attr(const ui_state *ui) {
  return A_BOLD | (ui->color ? (chtype)COLOR_PAIR(PAIR_HELP) : A_REVERSE);
}

static void draw_footer(const ui_state *ui) {
  chtype attr = footer_attr(ui);
  int row = LINES - 1;
  if (ui->status[0])
    draw_bar(row, attr, " %s", ui->status);
  else if (ui->search_mode)
    draw_bar(row, attr, " Search: %s  (Enter accept, ESC clear)", ui->query);
  else if (ui->query[0])
    draw_bar(row, attr, " filter: %s | / edit | Enter cd | s save | %s | q quit | x cancel",
             ui->query, ui->view == VIEW_WORKTREES ? "w back" : "d del");
  else
    draw_bar(row, attr, " Enter cd | / search | s save | %s | q quit | x cancel | ? help",
             ui->view == VIEW_WORKTREES ? "w back" : "d del | w git");
}

static void show_status(ui_state *ui, const char *message) {
  snprintf(ui->status, sizeof ui->status, "%s", message);
  draw_footer(ui);
  refresh();
}

// Beep and leave "what: <strerror(err)>" in the bottom bar.
static void report_error(ui_state *ui, const char *what, int err) {
  char message[sizeof ui->status];
  snprintf(message, sizeof message, "%s: %s", what, strerror(err));
  beep();
  show_status(ui, message);
}

// The worktree view starts without a filter. Going back restores the one the
// directory view had.
static void set_view(ui_state *ui, view v) {
  if (v == VIEW_WORKTREES) {
    strcpy(ui->dirs_query, ui->query);
    ui->query[0] = '\0';
  } else {
    strcpy(ui->query, ui->dirs_query);
  }
  ui->view = v;
  ui->search_mode = 0;
}

static entry *add_entry(listing *l, etype type, const char *prefix, const char *text,
                        const char *path) {
  entry *en = &l->entries[l->n_entries++];
  en->type = type;
  en->display = xasprintf("%s%s", prefix, text);
  en->path = path ? xstrdup(path) : NULL;
  return en;
}

// Read the current directory and the bookmarks, and build the rows matching
// query. Returns -1 with errno set when the directory can't be read.
static int build_listing(listing *l, const char *bookmarks, const char *query, int have_parent) {
  memset(l, 0, sizeof *l);
  l->dirs = read_dirs(&l->n_dir);
  if (l->dirs == NULL)
    return -1;
  l->bm = load_bookmarks(bookmarks, &l->n_bm);

  // One extra for the placeholder row.
  l->entries = xcalloc((size_t)have_parent + l->n_bm + l->n_dir + 1, sizeof *l->entries);

  // ".." is always shown; the query filters only bookmarks and subdirs.
  if (have_parent)
    add_entry(l, E_PARENT, "", "..", "..");
  size_t n_fixed = l->n_entries;

  for (size_t i = 0; i < l->n_bm; i++) {
    if (!ci_contains(l->bm[i], query))
      continue;
    add_entry(l, E_BOOKMARK, "* ", l->bm[i], l->bm[i])->bm_index = i;
  }
  for (size_t i = 0; i < l->n_dir; i++)
    if (ci_contains(l->dirs[i], query))
      add_entry(l, E_DIR, "", l->dirs[i], l->dirs[i]);

  if (l->n_entries == n_fixed)
    add_entry(l, E_INFO, "", query[0] ? "(no matches)" : "(no subdirectories or bookmarks)", NULL);
  return 0;
}

// Build one row per worktree matching the query: "path (branch)". On failure,
// returns -1 and points *why at a message for the user.
static int build_worktrees(listing *l, const char *query, const char *cwd, const char **why) {
  memset(l, 0, sizeof *l);
  size_t n;
  worktree *wt = read_worktrees(&n, why);
  if (wt == NULL)
    return -1;

  size_t here = find_worktree(wt, n, cwd);
  l->entries = xcalloc(n + 1, sizeof *l->entries);
  for (size_t i = 0; i < n; i++) {
    if (!ci_contains(wt[i].path, query) && !ci_contains(wt[i].label, query))
      continue;
    char *label = xasprintf(" (%s%s)", wt[i].label, i == here ? ", current" : "");

    // Shorten the path, not the branch, when the row is too wide.
    int room = COLS - text_width(MENU_MARK) - text_width(label);
    char *path = fit_path(wt[i].path, room > MIN_PATH_COLS ? room : MIN_PATH_COLS);
    add_entry(l, E_WORKTREE, path, label, wt[i].path);
    free(path);
    free(label);
  }
  if (l->n_entries == 0)
    add_entry(l, E_INFO, "", "(no matches)", NULL);
  free_worktrees(wt, n);
  return 0;
}

static void free_strings(char **a, size_t n) {
  for (size_t i = 0; i < n; i++)
    free(a[i]);
  free(a);
}

static void free_listing(listing *l) {
  for (size_t i = 0; i < l->n_entries; i++) {
    free(l->entries[i].display);
    free(l->entries[i].path);
  }
  free(l->entries);
  free_strings(l->bm, l->n_bm);
  free_strings(l->dirs, l->n_dir);
}

// new_item() returns NULL for text it considers unprintable, such as a name
// with a newline in it, and a NULL item would end the menu there. Only the
// displayed text is altered; the entry keeps the real path. The last resort is
// for a menu library without wide characters, which accepts only ASCII.
static ITEM *make_item(entry *en) {
  ITEM *item = new_item(en->display, "");
  if (item == NULL) {
    char *shown = fit_path(en->display, INT_MAX);
    free(en->display);
    en->display = shown;
    item = new_item(en->display, "");
  }
  if (item == NULL) {
    for (char *p = en->display; *p != '\0'; p++)
      if (*p < ' ' || *p > '~')
        *p = '?';
    item = new_item(en->display, "");
  }
  set_item_userptr(item, en);
  return item;
}

static entry *current_entry(MENU *menu) {
  ITEM *cur = current_item(menu);
  return cur ? item_userptr(cur) : NULL;
}

// Handle the selection keys, which work in both modes. Returns 0 if c is
// not one of them.
static int navigate(MENU *menu, int c) {
  switch (c) {
  case KEY_DOWN:
    menu_driver(menu, REQ_DOWN_ITEM);
    return 1;
  case KEY_UP:
    menu_driver(menu, REQ_UP_ITEM);
    return 1;
  case KEY_NPAGE:
    menu_driver(menu, REQ_SCR_DPAGE);
    return 1;
  case KEY_PPAGE:
    menu_driver(menu, REQ_SCR_UPAGE);
    return 1;
  }
  return 0;
}

// Handle a key while editing the search query. Returns 1 when the listing
// must be rebuilt.
static int search_key(ui_state *ui, int c) {
  size_t len = strlen(ui->query);
  switch (c) {
  case '\n': // accept the filter, return to normal mode
    ui->search_mode = 0;
    return 1;
  case 27: // ESC: clear the filter
    ui->query[0] = '\0';
    ui->search_mode = 0;
    return 1;
  case KEY_BACKSPACE:
  case 127:
  case 8:
    if (len == 0)
      return 0;
    ui->query[len - 1] = '\0';
    return 1;
  }
  if (c < 32 || c >= 127 || len + 1 >= sizeof ui->query)
    return 0;
  ui->query[len] = (char)c;
  ui->query[len + 1] = '\0';
  return 1;
}

// chdir to path and list it. Returns 1 when the listing must be rebuilt.
static int go_to(ui_state *ui, const char *path) {
  if (change_dir(path) != 0) {
    report_error(ui, "Cannot open directory", errno);
    return 0;
  }
  if (ui->view != VIEW_DIRS)
    set_view(ui, VIEW_DIRS);
  ui->query[0] = '\0'; // it was typed for another directory
  return 1;
}

// Ask, then delete the bookmark behind en. The listing must be rebuilt after.
static void delete_bookmark(ui_state *ui, listing *l, const entry *en) {
  draw_bar(LINES - 1, footer_attr(ui), " Delete bookmark? (y/n)  %s", en->path);
  refresh();
  int a = getch();
  if (a != 'y' && a != 'Y')
    return;

  free(l->bm[en->bm_index]);
  l->n_bm--;
  for (size_t i = en->bm_index; i < l->n_bm; i++)
    l->bm[i] = l->bm[i + 1];
  if (rewrite_bookmarks(ui->bookmarks, l->bm, l->n_bm) != 0)
    report_error(ui, "Bookmark not deleted", errno);
}

static void read_cwd(ui_state *ui) {
  ui->cwd_err = getcwd(ui->cwd, sizeof ui->cwd) == NULL ? errno : 0;
  if (ui->cwd_err)
    strcpy(ui->cwd, "?");
}

static int has_parent(const ui_state *ui) { return strcmp(ui->cwd, "/") != 0; }

static void draw_header(const ui_state *ui) {
  draw_bar(0, ui->color ? COLOR_PAIR(PAIR_BAR) | A_BOLD : A_NORMAL, " menucd %s%s", VERSION,
           ui->view == VIEW_WORKTREES ? "  git worktrees" : "");
  attron(A_BOLD);
  mvprintw(1, 0, "PWD: ");
  int room = COLS - getcurx(stdscr);
  if (room > 0) {
    char *shown = fit_path(ui->cwd, room); // don't wrap onto the menu
    addstr(shown);
    free(shown);
  }
  attroff(A_BOLD);
}

// Bookmark the current directory or, in the worktree view, the selected
// worktree. Returns 1 when the listing must be rebuilt.
static int bookmark(ui_state *ui, const entry *en) {
  const char *path = ui->cwd;
  int err = ui->cwd_err;
  if (ui->view == VIEW_WORKTREES) {
    if (en == NULL || en->path == NULL)
      return 0;
    path = en->path;
    err = 0;
  }
  if (err == 0 && save_bookmark(ui->bookmarks, path) != 0)
    err = errno;
  if (err != 0) {
    report_error(ui, "Bookmark not saved", err);
    return 0;
  }
  if (ui->view == VIEW_WORKTREES) {
    show_status(ui, "Bookmark saved"); // this view doesn't list it
    return 0;
  }
  return 1;
}

// Handle a key outside search mode. en is the selected row, or NULL. Returns 1
// when the listing must be rebuilt.
static int normal_key(ui_state *ui, listing *l, const entry *en, int c) {
  switch (c) {
  case KEY_BACKSPACE: // go up, like selecting ".."
  case 127:
  case 8:
    if (ui->view == VIEW_WORKTREES) {
      set_view(ui, VIEW_DIRS);
      return 1;
    }
    return has_parent(ui) && go_to(ui, "..");
  case 'w':
    set_view(ui, ui->view == VIEW_WORKTREES ? VIEW_DIRS : VIEW_WORKTREES);
    return 1;
  case '/':
    ui->search_mode = 1;
    return 1;
  case '?':
    show_help();
    return 1;
  case '\n':
    return en != NULL && en->path != NULL && go_to(ui, en->path);
  case 's':
    return bookmark(ui, en);
  case 'd':
    if (en == NULL || en->type != E_BOOKMARK)
      return 0;
    delete_bookmark(ui, l, en);
    return 1;
  case 'q':
    ui->no_wrapper = getenv(CD_FILE_ENV) == NULL;
    if (ui->no_wrapper || quit_to_pwd() == 0)
      ui->running = 0;
    else
      report_error(ui, "Cannot quit to PWD (x to cancel)", errno);
    return 0;
  case 27: // ESC
  case 'x':
    ui->running = 0;
    return 0;
  }
  return 0;
}

// The shell function that does the actual cd, printed by --init. It must work
// in any POSIX shell.
static const char shell_function[] = //
    "menucd() {\n"
    "  cdfile=\"$(mktemp \"${TMPDIR:-/tmp}/menucd.XXXXXX\")\" || return\n"
    "  " CD_FILE_ENV "=\"$cdfile\" command menucd \"$@\"\n"
    "  ret=$?\n"
    "  if [ -s \"$cdfile\" ]; then\n"
    "    cd \"$(cat \"$cdfile\")\" || ret=$?\n"
    "  fi\n"
    "  rm -f \"$cdfile\"\n"
    "  return $ret\n"
    "}\n";

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "-v") == 0) {
    printf("menucd %s\n", VERSION);
    return 0;
  }

  if (argc > 1 && strcmp(argv[1], "--init") == 0) {
    fputs(shell_function, stdout);
    return 0;
  }

  // An optional first argument is the directory to start in.
  if (argc > 1 && change_dir(argv[1]) != 0) {
    fprintf(stderr, "menucd: %s: %s\n", argv[1], strerror(errno));
    return 1;
  }

  setlocale(LC_ALL, "");

  // No Ctrl-Z: the shell would carry on with the rest of the wrapper function
  // and delete the file that 'q' writes to. Set before initscr(), which
  // installs its own handler otherwise.
  signal(SIGTSTP, SIG_IGN);

  initscr();
  cbreak();
  noecho();
  keypad(stdscr, TRUE);
  curs_set(0);
  set_escdelay(25);
  atexit(end_curses);
  init_colors();

  ui_state ui = {0};
  ui.color = has_colors();

  ui.running = 1;
  ui.bookmarks = save_file_path();
  if (ui.bookmarks != NULL && migrate_old_save(ui.bookmarks) != 0)
    report_error(&ui, "Could not move ~/.menucd-save", errno);
  else if (ui.bookmarks != NULL && access(ui.bookmarks, R_OK) != 0 && errno != ENOENT)
    report_error(&ui, "Cannot read bookmarks", errno);

  while (ui.running) {
    read_cwd(&ui);

    listing l;
    if (ui.view == VIEW_WORKTREES) {
      const char *why;
      if (build_worktrees(&l, ui.query, ui.cwd, &why) != 0) {
        set_view(&ui, VIEW_DIRS);
        beep();
        show_status(&ui, why);
        continue;
      }
    } else if (build_listing(&l, ui.bookmarks, ui.query, has_parent(&ui)) != 0) {
      int err = errno;
      endwin(); // leave the alternate screen, or the message is lost with it
      fprintf(stderr, "menucd: %s: %s\n", ui.cwd, strerror(err));
      free(ui.bookmarks);
      return 1;
    }

    ITEM **items = xcalloc(l.n_entries + 1, sizeof *items);
    for (size_t i = 0; i < l.n_entries; i++)
      items[i] = make_item(&l.entries[i]);

    MENU *menu = new_menu(items);

    int top = 2;
    int sub_h = LINES - top - 1;
    if (sub_h < 1)
      sub_h = 1;

    set_menu_format(menu, sub_h, 1);
    set_menu_mark(menu, MENU_MARK);
    set_menu_fore(menu, A_REVERSE | A_BOLD);
    set_menu_back(menu, A_BOLD);

    WINDOW *sub = derwin(stdscr, sub_h, COLS, top, 0);
    set_menu_win(menu, stdscr);
    set_menu_sub(menu, sub);

    erase();
    draw_header(&ui);
    draw_footer(&ui);

    post_menu(menu);
    refresh();
    wrefresh(sub);

    int rebuild = 0;
    while (ui.running && !rebuild) {
      int c = getch();
      if (c == KEY_RESIZE) {
        rebuild = 1;
        continue;
      }
      if (ui.status[0]) {
        ui.status[0] = '\0';
        draw_footer(&ui);
        refresh();
      }

      if (!navigate(menu, c))
        rebuild = ui.search_mode ? search_key(&ui, c) : normal_key(&ui, &l, current_entry(menu), c);

      if (ui.running && !rebuild)
        wrefresh(sub);
    }

    unpost_menu(menu);
    free_menu(menu);
    delwin(sub);
    for (size_t i = 0; i < l.n_entries; i++)
      free_item(items[i]);
    free(items);
    free_listing(&l);
  }

  free(ui.bookmarks);
  if (ui.no_wrapper) {
    endwin();
    fputs("menucd: can't change the shell's directory without its shell function.\n"
          "Add this line to ~/.bashrc, ~/.zshrc, or ~/.profile, then open a new terminal:\n"
          "\n"
          "  eval \"$(command menucd --init)\"\n",
          stderr);
    return 1;
  }
  return 0;
}
