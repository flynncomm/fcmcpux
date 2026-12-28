#!/bin/sh
# A failed attempt stays in its own directory. Never reset a user's checkout.
set -eu
repo=$1
revision=$2
path=$3
path=${path%/}
verify() {
    python3 -B "$(dirname "$0")/verify.py" "$1" "$revision"
}
if test -L "$path" || test -L "$(dirname "$path")"; then
    echo "Unverified dependency: refusing linked checkout path $path" >&2
    exit 1
fi
if test -e "$path"; then
    if verify "$path"; then exit 0; fi
    # Only an empty leftover can be unambiguously recovered automatically.
    if ! rmdir "$path" 2>/dev/null; then
        echo "Unverified dependency: $path. Preserve it under another name, then retry." >&2
        exit 1
    fi
fi
mkdir -p "$(dirname "$path")"
if test "$#" = 4; then
    # The opt-in fcmcpvterm pin comes only from a local SHA-256 object store.
    # Resolve the path before changing directories; never touch its worktree.
    export GIT_ALLOW_PROTOCOL=file GIT_NO_LAZY_FETCH=1
    origin=$(git -C "$4" rev-parse --absolute-git-dir) || {
        echo "Set FCMCPVTERM to a local $repo clone containing $revision." >&2
        exit 1
    }
fi
stage=$(mktemp -d "$path.attempt.XXXXXXXX")
trap 'echo "Fetch stopped; retained $stage" >&2' EXIT
if test "$#" = 4; then
    git init -q --object-format=sha256 "$stage"
else
    origin="https://github.com/$repo.git"
    git init -q "$stage"
fi
git -C "$stage" fetch --depth=1 --no-tags "$origin" "$revision"
git -C "$stage" checkout -q --detach "$revision"
python3 -B "$(dirname "$0")/verify.py" "$stage" "$revision" "$path"
trap - EXIT
