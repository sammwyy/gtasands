#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror tools/portable/harness.c -o build/harness
exec build/harness "$@"
