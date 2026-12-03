#!/bin/sh
# lint.sh: free static checks for xdgshim (all must stay at zero findings): clang-format, gcc -Wall -Wextra -Wshadow,
# gcc -fanalyzer, cppcheck, lizard complexity report. Ubuntu/Debian: apt install gcc clang-format cppcheck; pip install lizard
cd "$(dirname "$0")" || exit 1
F=$(ls *.c); rc=0
n=$(clang-format --dry-run $F *.h 2>&1 | grep -c "warning:"); echo "clang-format: $n"; [ "$n" = 0 ] || rc=1
n=$(gcc -fsyntax-only -Wall -Wextra -Wshadow $F 2>&1 | grep -c "warning:"); echo "gcc warnings: $n"; [ "$n" = 0 ] || rc=1
n=$(for f in $F; do gcc -fanalyzer -O1 -c -o /dev/null $f 2>&1; done | grep -c "warning:"); echo "gcc -fanalyzer: $n"; [ "$n" = 0 ] || rc=1
n=$(cppcheck --enable=warning,style,performance,portability -q $F 2>&1 | grep -cE "(style|warning|error|performance|portability):"); echo "cppcheck: $n"; [ "$n" = 0 ] || rc=1
python3 -m lizard -C 15 -L 80 -w $F 2>/dev/null | sed 's/^/  over limits: /'
python3 -m lizard $F 2>/dev/null | tail -2
[ "$rc" = 0 ] && gcc -fsyntax-only -Wall -Wextra -Wshadow $F 2>&1 | grep "warning:"
exit $rc
