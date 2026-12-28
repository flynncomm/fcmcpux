"""Verify a dependency's actual build inputs and optionally publish a fresh checkout."""
import errno
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys


def verify(root, revision):
    if root.is_symlink() or (root / ".git").is_symlink() or not (root / ".git").is_dir():
        return False

    def git(*args):
        return subprocess.check_output(["git", "--no-replace-objects", "-C", root, *args])

    if git("rev-parse", "HEAD").strip() != revision.encode("ascii"):
        return False
    blob_hash = hashlib.sha256 if len(revision) == 64 else hashlib.sha1
    git("diff-index", "--cached", "--quiet", revision, "--")
    expected = {}
    for row in git("ls-tree", "-rz", revision).split(b"\0")[:-1]:
        entry, name = row.split(b"\t", 1)
        mode, kind, oid = entry.split()
        if kind != b"blob" or mode not in (b"100644", b"100755"):
            return False
        expected[os.fsdecode(name)] = (mode == b"100755", oid)

    # Earlier releases built ignored object files in the checkout. No build
    # recipe consumes those; reject all other extras, including ignored files.
    legacy = {"src/" + stem + ".o" for stem in
              ("raudio", "rcore", "rglfw", "rmodels", "rshapes", "rtext", "rtextures")}
    ignored = {os.fsdecode(name) for name in
               git("ls-files", "--others", "--ignored", "--exclude-standard", "-z").split(b"\0")
               if os.fsdecode(name) in legacy and "src/raylib.h" in expected}
    pending = [root]
    while pending:
        directory = pending.pop()
        with os.scandir(directory) as entries:
            for entry in entries:
                if directory == root and entry.name == ".git":
                    continue
                path = Path(entry.path)
                if entry.is_dir(follow_symlinks=False):
                    pending.append(path)
                    continue
                info = entry.stat(follow_symlinks=False)
                name = path.relative_to(root).as_posix()
                if not stat.S_ISREG(info.st_mode):
                    raise ValueError(f"unexpected file type: {path}")
                if name in ignored:
                    continue
                if name not in expected:
                    raise ValueError(f"unexpected file: {path}")
                # Git's stat cache, assume-unchanged and skip-worktree can all
                # hide edits from a normal diff. Compare raw bytes without filters.
                digest = blob_hash(b"blob %d\0" % info.st_size)
                with path.open("rb") as data:
                    for chunk in iter(lambda: data.read(262144), b""):
                        digest.update(chunk)
                if expected.pop(name, None) != (bool(info.st_mode & 0o111), digest.hexdigest().encode()):
                    raise ValueError(f"unexpected or modified file: {path}")
    return not expected


def publish(stage, destination, revision):
    # Unlike mv, rename never nests a checkout in an existing directory.
    # A nonempty destination wins atomically; no lock can survive a crash.
    if (stage.parent != destination.parent or destination.parent.is_symlink() or
            not stage.name.startswith(destination.name + ".attempt.")):
        raise ValueError("invalid checkout publication path")
    try:
        stage.rename(destination)
    except OSError as exc:
        if exc.errno not in (errno.EEXIST, errno.ENOTEMPTY) or not verify(destination, revision):
            raise
        # A second fetch finished successfully. Only our verified attempt
        # is disposable; leave the published tree and failed attempts alone.
        shutil.rmtree(stage)


if __name__ == "__main__":
    try:
        root, revision = Path(sys.argv[1]), sys.argv[2]
        if not verify(root, revision):
            sys.exit(1)
        if len(sys.argv) == 4:
            publish(root, Path(sys.argv[3]), revision)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
