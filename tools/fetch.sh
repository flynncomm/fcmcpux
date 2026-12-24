#!/bin/sh
# A failed attempt stays in its own directory. Never reset a user's checkout.
set -eu
repo=$1
revision=$2
path=$3
path=${path%/}
verify() {
    test -d "$1/.git" &&
        test "$(git -C "$1" rev-parse HEAD)" = "$revision" &&
        git -C "$1" diff --quiet HEAD -- &&
        extras=$(git -C "$1" ls-files --others --exclude-standard) &&
        test -z "$extras" &&
        # Ignored local objects from older builds are never linked. Ignored
        # headers or sources could still change how a quoted include resolves.
        sources=$(git -C "$1" ls-files --others -- '*.h' '*.inc' '*.c' '*.m') &&
        test -z "$sources"
}
if test -e "$path"; then
    if verify "$path"; then exit 0; fi
    # Only an empty leftover can be unambiguously recovered automatically.
    if ! rmdir "$path" 2>/dev/null; then
        echo "Unverified dependency: $path. Preserve it under another name, then retry." >&2
        exit 1
    fi
fi
mkdir -p "$(dirname "$path")"
stage=$(mktemp -d "$path.attempt.XXXXXXXX")
trap 'echo "Fetch stopped; retained $stage" >&2' EXIT
git init -q "$stage"
git -C "$stage" fetch --depth=1 --no-tags "https://github.com/$repo.git" "$revision"
git -C "$stage" checkout -q --detach "$revision"
verify "$stage"
# Only serialize the final rename. A concurrently completed checkout must
# verify independently; never nest one attempt inside another checkout.
lock=$path.publish
if ! mkdir "$lock"; then
    echo "Publication in progress: $lock. Retry after the publisher finishes." >&2
    exit 1
fi
trap 'rmdir "$lock"; echo "Fetch stopped; retained $stage" >&2' EXIT
if test -e "$path"; then verify "$path"; else mv "$stage" "$path"; fi
rmdir "$lock"
trap - EXIT
