# Release checklist

Replace `X.Y.Z` with the new version.

## Prepare

- [ ] Remove `-dev` from the version in `meson.build`.
- [ ] Read through `ChangeLog`. Set its first line to `vX.Y.Z / YYYY-MM-DD`.
- [ ] Check that the README and the `?` help match the program.
- [ ] Format the code. Commit any changes separately.

  ```sh
  clang-format -i *.c *.h tests/*.c
  meson fmt -eir
  ```

- [ ] Commit and push. Wait until the Linux, macOS and BSD workflows pass.

## Build the tarball

Use a fresh clone, so that local files can't get in. `meson dist` also runs the
tests.

```sh
git clone https://github.com/andy5995/menucd.git menucd-release
cd menucd-release
meson setup _build
meson dist -C _build
```

- [ ] The tests pass, and the tarball is in `_build/meson-dist/`.

## Publish

- [ ] Draft a release on GitHub. Create the tag `vX.Y.Z` on `trunk` there.
- [ ] Paste the ChangeLog entry as the release notes.
- [ ] Attach the `.tar.xz` file and its `.sha256sum` file.
- [ ] Check that `trunk` has no commits newer than the tarball, then publish.

## After publishing

- [ ] Set the version in `meson.build` to the next one with `-dev`, such as
      `0.3.1-dev`.
- [ ] Add a `vX.Y.Z` line for the next version at the top of `ChangeLog`,
      without a date.
