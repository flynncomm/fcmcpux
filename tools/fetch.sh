#!/bin/sh
# A failed checkout stays available for diagnosis. Never reset an existing tree.
set -eu
repo=$1
revision=$2
path=$3
mkdir -p .deps
mkdir "$path"
git init -q "$path"
git -C "$path" fetch --depth=1 --no-tags "https://github.com/$repo.git" "$revision"
git -C "$path" checkout -q --detach "$revision"
test "$(git -C "$path" rev-parse HEAD)" = "$revision"
