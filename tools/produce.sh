#!/bin/sh
# Build beside the destination, preserving its basename for Mach-O signing.
# Publish only complete files. Each parallel recipe owns a private directory.
set -eu
set -f
target=$1
kind=$2
shift 2
tmp=$(mktemp -d "$target.tmp.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
out=$tmp/${target##*/}
sidecar=
case $kind in
    compile)
        sidecar=${target%.o}.d
        # A forced system include can set a guard before the project header
        # opens. -MMD would then list only the skipped project header.
        deps=-MMD
        for flag do
            case $flag in -include*|-imacros*|-Wp,*|@*) deps=-MD; break ;; esac
        done
        "$@" "$deps" -MP -MT "$target" -MF "$tmp/deps" -o "$out"
        test -s "$tmp/deps"
        python3 -B tools/headers.py record "$target" "$tmp/deps" "$out"
        ;;
    link|archive|sdk-archive)
        # Make supplies a list of relative paths with no whitespace.
        sidecar=$target.inputs
        printf '%s\n' $1 > "$tmp/deps"
        shift
        if test "$kind" != link; then
            objects=$1
            shift
            # Always start empty: ar rcs alone retains obsolete members.
            ZERO_AR_DATE=1 "$@" rcs "$out" $objects
            if test "$kind" = sdk-archive; then
                python3 -B tools/headers.py archive "$target" "$tmp/deps" "$out"
            fi
        else
            "$@" -o "$out"
        fi
        ;;
    copy) cp "$1" "$out" ;;
    patch)
        # Publish the exact input used, even if an editor saves again mid-build.
        sidecar=$target.applied
        cp "$2" "$tmp/deps"
        patch -s -N -F 0 -r "$tmp/rejects" -o "$out" "$1" < "$tmp/deps"
        ;;
    generate) "$@" > "$out" ;;
    *) exit 2 ;;
esac
test -f "$out"
# Interrupted between renames? A missing dependency list forces a rebuild.
if test -n "$sidecar"; then
    test -s "$tmp/deps"
    rm -f "$sidecar"
fi
mv -f "$out" "$target"
if test -n "$sidecar"; then mv -f "$tmp/deps" "$sidecar"; fi
