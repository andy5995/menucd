// SPDX-License-Identifier: Unlicense

// Stand-in for menucd in test_wrapper.sh, using the real handoff code without
// needing a terminal.
//   test_quit DIR       go to DIR and quit to it, like 'q'
//   test_quit -x CODE   exit with CODE and hand nothing back, like 'x'

#include "core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
  if (argc == 3 && strcmp(argv[1], "-x") == 0)
    return atoi(argv[2]);

  if (argc != 2 || change_dir(argv[1]) != 0 || quit_to_pwd() != 0) {
    perror("test_quit");
    return 1;
  }
  return 0;
}
