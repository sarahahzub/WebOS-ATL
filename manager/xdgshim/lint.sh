#!/bin/sh
# Ubuntu 24.04, clang-format 18. Complexity is advisory.
set -eu
cd "$(dirname "$0")"
clang-format-18 --dry-run --Werror ./*.c ./*.h
gcc -fsyntax-only -Wall -Wextra -Wshadow -Werror ./*.c
for source in ./*.c; do
	gcc -fanalyzer -Werror -O1 -c -o /dev/null "$source"
done
cppcheck --error-exitcode=1 --enable=warning,style,performance,portability -q ./*.c
echo 'Complexity report (advisory)'
python3 -m lizard -C 15 -L 80 -w ./*.c || [ "$?" -eq 1 ]
