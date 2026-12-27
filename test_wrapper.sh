#!/bin/sh
# SPDX-License-Identifier: Unlicense
#
# Test the shell function printed by menucd --init.
# Usage: test_wrapper.sh path/to/menucd path/to/test_quit

menucd_exe=$1
test_quit=$2

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

work=$(mktemp -d "${TMPDIR:-/tmp}/menucd_test.XXXXXX") || exit 1
work=$(cd "$work" && pwd -P) || exit 1
trap 'rm -rf "$work"' EXIT

mkdir "$work/bin" "$work/tmp" "$work/start" "$work/a dir"
cp "$test_quit" "$work/bin/menucd" || exit 1
PATH=$work/bin:$PATH
TMPDIR=$work/tmp
export PATH TMPDIR

eval "$("$menucd_exe" --init)"
[ "$(command -v menucd)" = menucd ] || fail "--init did not define the function"

cd "$work/start" || exit 1
menucd "$work/a dir" || fail "quit returned $?"
[ "$(pwd -P)" = "$work/a dir" ] || fail "after quit, in $(pwd -P)"

cd "$work/start" || exit 1
menucd -x 3
rc=$?
[ "$rc" -eq 3 ] || fail "exit status 3 came back as $rc"
[ "$(pwd -P)" = "$work/start" ] || fail "after cancel, in $(pwd -P)"

[ -z "$(ls -A "$work/tmp")" ] || fail "temporary files left behind"
echo "wrapper tests passed"
