# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

`menucd` is a small C program that shows a curses menu for browsing directories,
bookmarking them, and changing into them. It uses ncurses and the SysV menu
library, and builds with meson. Until v0.3.0 it was a Bash script driven by
`dialog`; that script is only in git history.

- `menucd.c`: the curses front end. `main()` holds the redraw loop;
  `normal_key()` and `search_key()` handle the keys of each mode, `navigate()`
  the selection keys shared by both.
- `core.c` / `core.h`: a static library with no curses dependency (directory
  listing, bookmark file, git worktrees, XDG paths, allocation wrappers), so it
  can be tested without a terminal.
- `tests/test_core.c`: the unit tests for `core.c`.
- `tests/test_wrapper.sh`: tests the `--init` shell function, with `test_quit.c`
  standing in for the TUI.

## Commands

- Build: `meson setup _build-debug && meson compile -C _build-debug`
- Test: `meson test -C _build-debug`
- Format C: `clang-format -i *.c *.h tests/*.c`
- Format `meson.build`: `meson fmt -eir` (defaults, 4-space indent)

CI builds with `-Werror` on Linux (gcc and clang), macOS, FreeBSD and OpenBSD.
With recent glibc, clang rejects `strchr()` under `-std=gnu99 -Wpedantic`,
because it is a `_Generic` macro there.

## The wrapper mechanism (most important detail)

A child process cannot change its parent shell's directory. On `q`, the binary
writes its current directory to the file named by `MENUCD_CD_FILE`. The shell
function printed by `menucd --init` creates that file with `mktemp`, reads it,
runs `cd`, and removes it. Don't go back to a fixed name in `/tmp`: another user
could plant the file. Both sides use `CD_FILE_ENV` from `core.h`. Without the
variable, `q` exits with a message saying the shell function is missing.

`q` hands back the directory shown as `PWD`, not the highlighted row.

## Front-end rules

- The outer loop rebuilds the listing and menu from disk; the inner loop reads
  keys until something sets `rebuild`. `KEY_RESIZE` must trigger a rebuild.
- `new_item()` returns NULL for text it considers unprintable, and a NULL item
  ends the menu early. Create items with `make_item()`.
- Report failures with `report_error()`. Anything printed to stderr before
  `endwin()` is lost with the alternate screen.
- Enter directories with `go_to()`, which also clears the filter and leaves the
  worktree view. `change_dir()` under it refuses ones that can't be listed.
- When adding a key, update `show_help()`, the README key table, and the footer
  if the key belongs there.
- `ui.view` selects what is listed. Change it with `set_view()`, which keeps the
  directory view's filter for the way back. The worktree view runs git on every
  rebuild; when that fails, `main()` falls back to the directory view.
- `read_worktrees()` blocks SIGWINCH while reading from git: ncurses installs its
  handler without `SA_RESTART`, so a resize would cut the list short.
- Ctrl-Z is ignored on purpose. The shell would run the rest of the wrapper and
  delete the handoff file.
- Measure text for the screen with `text_width()` or `fit_path()`, not `strlen()`.

## Bookmarks

Stored one path per line in `$XDG_DATA_HOME/menucd/bookmarks` (default
`~/.local/share/menucd/bookmarks`). A path containing a newline can't be stored,
so `save_bookmark()` rejects it. `~/.menucd-save` from v0.2.x is moved there on
first run.

## Packaging / licenses

menucd is Unlicense, but a static binary or AppImage also contains ncurses and
its menu library, whose MIT/X11-style license requires shipping the notice.

- `licenses/ncurses.txt` is that text. A plain `install_data()` puts it and
  `LICENSE` in `share/licenses/menucd/`; it runs only on `meson install`, so no
  option is needed (Andy's decision).
- Build release archives from `meson install --destdir`, so they get the same
  files. A static Fil-C archive (undecided) would also need the notices for its C
  library and the Fil-C runtime; the release job would add those, since no other
  build contains them.

## Conventions

- Licensed as public domain: `// SPDX-License-Identifier: Unlicense` at the top
  of new source files.
- Single source branch is `trunk`.
- The version lives in `project()` in `meson.build`. Bump it alongside a
  `ChangeLog` entry (newest at top, `vX.Y.Z / YYYY-MM-DD` header, `+`/`-`/`*`
  prefixed lines).
