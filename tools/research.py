"""Offline export of the private FCMCPUx research tree to a new external folder.

Run without arguments for an inventory. After sealing and stopping experiments,
pass --copy /Volumes/NAME/NEW-DIRECTORY. Use --verify with the same path to
compare the entire inventory, including archives predating the first manifest.
"""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import stat
import subprocess


def walk(base):
    """Record empty directories and executable bits too. Never follow links."""
    records = {}
    def fail(error):
        raise error
    for path, dirs, files in os.walk(base, onerror=fail):
        for name in dirs + files:
            p = Path(path) / name
            info = p.lstat()
            kind = stat.S_IFMT(info.st_mode)
            if kind not in (stat.S_IFREG, stat.S_IFDIR):
                raise ValueError(f"unexpected link or special file: {p}")
            records[p.relative_to(base)] = (
                kind, stat.S_IMODE(info.st_mode),
                info.st_size if kind == stat.S_IFREG else 0, info.st_mtime_ns)
    return records


def digest(path, destination=None):
    h = hashlib.sha256()
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW), "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
            if destination:
                destination.write(chunk)
    return h.digest()


def compare(base, dest, inventory, create):
    if base.is_symlink() or not base.is_dir() or dest.resolve().is_relative_to(base.resolve()):
        raise ValueError("choose a directory outside the source")
    if create:
        dest.mkdir(mode=0o700)
    if dest.is_symlink() or not dest.is_dir():
        raise ValueError("destination must be a real directory")
    total = hashlib.sha256()
    for name, (kind, mode, length, _) in sorted(inventory.items()):
        src, dst = base / name, dest / name
        if src.is_symlink() or dst.is_symlink():
            raise ValueError(f"link in source or destination: {name}")
        total.update(os.fsencode(name) + b"\0" + f"{kind}:{mode}:{length}\0".encode())
        if kind == stat.S_IFDIR:
            if create:
                dst.mkdir(mode=0o700)
            if not dst.is_dir():
                raise ValueError(f"directory missing: {name}")
            continue
        if create:
            with dst.open("xb") as f:
                reference = digest(src, f)
                f.flush()
                os.fsync(f.fileno())
            shutil.copystat(src, dst)
        else:
            reference = digest(src)
        if not dst.is_file() or reference != digest(dst):
            raise ValueError(f"read-back mismatch: {name}")
        total.update(reference)
    if create:
        for name in sorted(inventory, reverse=True):
            if inventory[name][0] == stat.S_IFDIR:
                shutil.copystat(base / name, dest / name)
    def content(entries):
        return {name: item[:3] for name, item in entries.items()}
    if content(walk(dest)) != content(inventory) or walk(base) != inventory:
        raise ValueError("inventory changed during verification")
    return total.hexdigest()


def disk(mount):
    return plistlib.loads(subprocess.check_output(
        ["/usr/sbin/diskutil", "info", "-plist", mount]))


def validate(mount, info, physical):
    if info.get("MountPoint") != str(mount) or info.get("Internal") is not False:
        raise ValueError("cannot confirm an external mount")
    if info.get("DiskImage") or info.get("BusProtocol") in (None, "", "Disk Image", "Virtual Interface"):
        raise ValueError("use a directly attached external disk")
    # APFS volumes are synthesized. Confirm all backing stores separately.
    stores = info.get("APFSPhysicalStores")
    devices = ([store.get("APFSPhysicalStore") for store in stores]
               if stores else [info.get("DeviceIdentifier")])
    for device in devices:
        if device not in physical:
            raise ValueError("cannot confirm independent physical storage")


def external(base, dest):
    # A different APFS volume on the built-in SSD is insufficient.
    if not dest.name or dest.name == ".." or dest.is_symlink() or dest.is_mount():
        raise ValueError("choose a dedicated destination directory")
    parent = dest.parent.resolve(strict=True)
    if not parent.is_dir() or parent.stat().st_dev == base.stat().st_dev:
        raise ValueError("same volume: use an independent external disk")
    mount = parent
    while not mount.is_mount():
        mount = mount.parent
    physical = plistlib.loads(subprocess.check_output(
        ["/usr/sbin/diskutil", "list", "-plist", "external", "physical"]))
    validate(mount, disk(mount), physical["AllDisks"])
    return parent / dest.name


def capacity(parent, size):
    if shutil.disk_usage(parent).free < size + 2**30:
        raise ValueError("insufficient space for copy and 1 GiB reserve")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--copy", type=Path)
    modes.add_argument("--verify", type=Path)
    args = parser.parse_args()
    base = Path(__file__).resolve().parents[1] / ".git/research"
    if not base.is_dir() or base.is_symlink():
        raise ValueError("research directory missing")
    dest = args.copy or args.verify
    if dest:
        dest = external(base, dest)
    items = walk(base)
    size = sum(row[2] for row in items.values())
    print("entries", len(items), "logical bytes", size, "local free", shutil.disk_usage(base).free)
    if not dest:
        return
    if args.copy:
        capacity(dest.parent, size)
    print("verified inventory SHA-256", compare(base, dest, items, bool(args.copy)))


if __name__ == "__main__":
    main()
