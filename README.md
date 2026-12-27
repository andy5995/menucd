[![Linux](https://github.com/andy5995/menucd/actions/workflows/linux.yml/badge.svg)](https://github.com/andy5995/menucd/actions/workflows/linux.yml)
[![MacOS](https://github.com/andy5995/menucd/actions/workflows/macos.yml/badge.svg)](https://github.com/andy5995/menucd/actions/workflows/macos.yml)
[![BSD](https://github.com/andy5995/menucd/actions/workflows/bsd.yml/badge.svg)](https://github.com/andy5995/menucd/actions/workflows/bsd.yml)

# menucd
Directory browser and changer for the command line.

`menucd` shows a curses menu of the current directory's subdirectories plus your
saved bookmarks. Move with the arrow keys, filter as you type, save the current
directory as a bookmark — then pick one and your shell lands in it. It does only
that: browse, bookmark, and `cd`. For copy/move/delete, use a file manager.

## Requirements

* ncurses, including the menu library (`libmenuw` / `libmenu`)

git is optional. Only the worktree list needs it.

To build: a C compiler and [meson](https://mesonbuild.com/).

Runs on Linux, the BSDs, and macOS. It won't run from the native Windows console
(no ncurses there) without WSL, MSYS2, or a similar environment.

## Build and install

```sh
meson setup _build
meson compile -C _build
meson install -C _build   # optional — installs the menucd binary
```

## Usage

A program can't change the directory of the shell that started it, so `menucd`
needs a small shell function. `menucd --init` prints that function.

After installing the `menucd` binary, add this line to your `~/.bashrc`,
`~/.zshrc`, or `~/.profile`:

```sh
eval "$(command menucd --init)"
```

Open a new terminal, then run `menucd`. If you added the function itself in an
earlier version, replace it with this line.

You can pass a starting directory as the first argument — `menucd ~/projects`
opens the menu there instead of the current directory.

## Key bindings

| Key | Action |
| --- | --- |
| Up / Down, PgUp / PgDn | move the selection |
| Backspace | go up to the parent directory (same as selecting `..`) |
| Enter | `cd` into the highlighted directory or bookmark |
| `s` | save the current directory as a bookmark (in the worktree list: the selected worktree) |
| `d` | delete the bookmark under the cursor (asks first) |
| `/` | search — filter the list as you type (Enter accepts, ESC clears) |
| `w` | show only the git worktrees of this repository, or go back |
| `q` | quit and leave your shell in the directory shown as `PWD` |
| `x` / ESC | cancel — quit without changing directory |
| `?` | show this key-binding help inside the program |

The worktree list shows each path with its branch, such as `/home/me/app-fix (fix)`.
Press Enter to go to one. In this list, Backspace goes back to the normal list.

Bookmarks are stored in `$XDG_DATA_HOME/menucd/bookmarks` (default
`~/.local/share/menucd/bookmarks`).

