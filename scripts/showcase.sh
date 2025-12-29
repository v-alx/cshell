#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd -- "$SCRIPT_DIR/.." && pwd)
CSHELL="$REPO_ROOT/build/cshell"

if [[ ! -x "$CSHELL" ]]; then
    echo "Build cshell first: cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build" >&2
    exit 1
fi

DEMO_DIR=$(mktemp -d "${TMPDIR:-/tmp}/cshell-demo.XXXXXX")
cleanup() { rm -rf "$DEMO_DIR"; }
trap cleanup EXIT

printf 'alpha\nbeta\ngamma\ndelta\n' > "$DEMO_DIR/greek.txt"

cat <<EOF | "$CSHELL"
echo '--- basic builtins ---'
pwd
type cd
cd "$DEMO_DIR"
pwd

echo '--- simple commands & lists ---'
echo hello from cshell; echo goodbye semicolons

echo '--- pipelines ---'
cat greek.txt | grep a | wc -l
wc -l < greek.txt

echo '--- stderr merge with |& ---'
ls missingfile |& head -n1

echo '--- conditionals ---'
false && echo 'this should not print'
false || echo 'fallback via || works'
true && echo '&& ran on success'

echo '--- subshell isolation ---'
pwd
( cd / && pwd )
pwd

echo '--- redirections ---'
echo 'hello file' > out.txt
echo 'append works' >> out.txt
cat out.txt

echo '--- tilde expansion ---'
echo ~
EOF
