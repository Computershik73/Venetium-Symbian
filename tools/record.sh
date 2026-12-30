#!/bin/bash
# Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
# Records changed files of the tree as one patch (patches/symbian/NAME.patch).
# Run inside tools/vs:  tools/vs tools/record.sh NNNN-name FILE...
# A patch of the same name grows by the new changes.
set -e
source "$(dirname "$0")/env.sh"
name="$1"; shift
cd "$VS_SRC"
g() { git -c user.name=vs -c user.email=vs@localhost "$@"; }
new=0
for f in "$@"; do
  if ! git ls-files --error-unmatch "$f" > /dev/null 2>&1; then
    if [ -f "$VS_BASE_SRC/$f" ]; then
      h="$(git hash-object -w "$VS_BASE_SRC/$f")"
      m=100644; [ -x "$VS_BASE_SRC/$f" ] && m=100755
      git update-index --add --cacheinfo "$m,$h,$f"; new=1
    fi
  fi
done
[ $new = 1 ] && g commit -q -m "track: $name"
git add -f -- "$@"
g commit -q -m "$name" || echo "nothing new"
# The patch: all commits of this name, as one difference per file.
P="$VS_ROOT/patches/symbian/$name.patch"
files="$(git log --format=%H --grep="^$name\$" symbian-base..HEAD | while read -r c; do git diff-tree --no-commit-id --name-only -r "$c"; done | sort -u)"
{ git log --format=%H --reverse --grep="^$name\$" symbian-base..HEAD | while read -r c; do git diff-tree -p --no-commit-id "$c"; done; } > "$P"
echo "$name: $(echo "$files" | wc -l) files, $(grep -c '^[-+][^-+]' "$P") lines"
