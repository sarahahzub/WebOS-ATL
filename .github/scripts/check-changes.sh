#!/bin/bash
# check-changes.sh BASE: checks the files that differ between the commit BASE and HEAD: scripts and JSON files can be
# read, and every patch of the runtime parts they touch applies. Files that did not change are not looked at.
# In a workflow it also answers what the rest of the run has to do: code (something else than text changed) and
# build (the runtime or the package changed).
set -euo pipefail
cd "$(dirname "$0")/../.."
base=${1:?usage: check-changes.sh BASE}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
failed=0
code=false
build=false
parts=

fail() { # file, message
    echo "::error file=$1::$2"
    failed=1
}

while IFS= read -r -d '' file; do
    case $file in
    *.md | LICENSE | assets/* | .github/ISSUE_TEMPLATE/*) continue ;;
    esac
    code=true
    case $file in
    runtime-build/tests/* | manager/build/tests/* | .github/scripts/test-host.sh) ;;
    *) build=true ;;
    esac
    case $file in
    runtime-build/patches/* | runtime-build/patch-tree.sh | runtime-build/build/32/*.env)
        parts='atl art bionic opensles wolfssl vixl' ;;
    runtime-build/patchset/*/*.patch)
        part=${file#runtime-build/patchset/}
        [[ " $parts " == *" ${part%%/*} "* ]] || parts+=" ${part%%/*}" ;;
    esac
    [[ -f $file ]] || continue # deleted
    case $file in
    *.sh)
        case $(head -n 1 "$file") in
        '#!'*bash*) shells='bash' ;;
        '#!'*) shells='sh' ;;
        *) shells='sh bash' ;; # read by another script: either of the two
        esac
        for shell in $shells; do
            if message=$("$shell" -n "$file" 2>&1); then
                message=
                break
            fi
        done
        [[ -z $message ]] || fail "$file" "$(tail -n 1 <<<"$message")" ;;
    *.py)
        message=$(python3 -I -W ignore -c 'import ast, sys; ast.parse(open(sys.argv[1], "rb").read(), sys.argv[1])' \
            "$file" 2>&1) || fail "$file" "$(tail -n 1 <<<"$message")" ;;
    *.json)
        message=$(python3 -I -m json.tool "$file" 2>&1 >/dev/null) || fail "$file" "$(tail -n 1 <<<"$message")" ;;
    esac
done < <(git diff -z --name-only --no-renames "$base" HEAD)

for part in $parts; do
    for try in 1 2 3; do
        if sh runtime-build/patch-tree.sh "$part" "$tmp/$part" >"$tmp/log" 2>&1; then
            grep 'patches applied' "$tmp/log" | sed "s#^$tmp/##"
            break
        fi
        if grep -q 'does not apply$' "$tmp/log"; then
            grep '^error:' "$tmp/log" || true
            patch=$(sed -n 's/^patch-tree.sh: \(.*\) does not apply$/\1/p' "$tmp/log")
            fail "$(git ls-files "runtime-build/*/$patch" | head -n 1)" "$patch does not apply"
            break
        fi
        rm -rf "${tmp:?}/$part"
        # not the change's fault: the build fetches the source again and applies the same patches
        [[ $try != 3 ]] || { tail -n 3 "$tmp/log"; echo "::warning::$part: no source to check its patches against"; }
        [[ $try == 3 ]] || sleep 10
    done
    rm -rf "${tmp:?}/$part"
done

echo "code=$code build=$build"
[[ -z ${GITHUB_OUTPUT:-} ]] || printf 'code=%s\nbuild=%s\n' "$code" "$build" >>"$GITHUB_OUTPUT"
exit "$failed"
