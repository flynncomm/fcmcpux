"""Offline export of the private FCMCPUx research tree to a new external folder.

Run without arguments for an inventory. After sealing and stopping experiments,
pass --copy /Volumes/NAME/NEW-DIRECTORY. Use --verify with the same path to
compare the entire inventory, including archives predating the first manifest.
"""
import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import stat
import subprocess


def walk(base):
    """Record empty directories and executable bits too. Never follow links."""
    device = base.stat().st_dev
    records = {}
    def fail(error):
        raise error
    for path, dirs, files in os.walk(base, onerror=fail):
        for name in dirs + files:
            p = Path(path) / name
            info = p.lstat()
            if info.st_dev != device:
                raise ValueError(f"unexpected volume boundary: {p}")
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


def sync_directory(path, *, final=False):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        os.fsync(fd)
        # One drive flush after syncing file contents, metadata and directory entries.
        if final and hasattr(fcntl, "F_FULLFSYNC"):
            fcntl.fcntl(fd, fcntl.F_FULLFSYNC)
    finally:
        os.close(fd)


def compare(base, dest, inventory, create):
    if base.is_symlink() or not base.is_dir() or dest.resolve().is_relative_to(base.resolve()):
        raise ValueError("choose a directory outside the source")
    if create:
        dest.mkdir(mode=0o700)
    if dest.is_symlink() or not dest.is_dir() or dest.stat().st_mode & 0o077:
        raise ValueError("destination must be a private directory (mode 0700)")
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
            with os.fdopen(os.open(dst, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
                reference = digest(src, f)
                f.flush()
                shutil.copystat(src, dst)
                os.fsync(f.fileno())
        else:
            reference = digest(src)
        if not dst.is_file() or reference != digest(dst):
            raise ValueError(f"read-back mismatch: {name}")
        total.update(reference)
    if create:
        for name in sorted(inventory, reverse=True):
            if inventory[name][0] == stat.S_IFDIR:
                shutil.copystat(base / name, dest / name)
                sync_directory(dest / name)
        sync_directory(dest)
        sync_directory(dest.parent, final=True)
    def content(entries):
        return {name: item[:3] for name, item in entries.items()}
    if content(walk(dest)) != content(inventory) or walk(base) != inventory:
        raise ValueError("inventory changed during verification")
    return total.hexdigest()


def volume(path):
    # On macOS a checkout under /Users can be on the Data volume even
    # though walking its ancestors finds the system mount at /.
    lines = subprocess.check_output(["/bin/df", "-P", path]).splitlines()
    fields = lines[1].split() if len(lines) >= 2 else []
    if not fields or not fields[0].startswith(b"/dev/disk"):
        raise ValueError("cannot identify a local disk for the directory")
    device = Path(os.fsdecode(fields[0]))
    number = path.stat().st_dev
    if device.stat().st_rdev != number:
        raise ValueError("volume changed during disk identification")
    info = plistlib.loads(subprocess.check_output(["/usr/sbin/diskutil", "info", "-plist", device]))
    mount = info.get("MountPoint")
    if (info.get("DeviceIdentifier") != device.name or info.get("DiskImage")
            or not mount or Path(mount).stat().st_dev != number):
        raise ValueError("cannot confirm the mounted disk")
    return info


def backing_disks(info, physical):
    # Compare whole devices. Two APFS containers, or two ordinary partitions,
    # can have distinct store IDs while sharing a single physical drive.
    owners = {}
    for drive in physical["AllDisksAndPartitions"]:
        whole = drive["DeviceIdentifier"]
        owners[whole] = whole
        for part in drive.get("Partitions", []):
            owners[part["DeviceIdentifier"]] = whole
    stores = info.get("APFSPhysicalStores")
    devices = ([store.get("APFSPhysicalStore") for store in stores] if stores is not None
               else [info.get("DeviceIdentifier")])
    if not devices or any(device not in owners for device in devices):
        raise ValueError("cannot confirm physical storage for every volume")
    return {owners[device] for device in devices}


def check_drives(source, target):
    if target.get("Internal") is not False or target.get("BusProtocol") in (
            None, "", "Disk Image", "Virtual Interface"):
        raise ValueError("use a directly attached external disk")
    physical = plistlib.loads(subprocess.check_output(["/usr/sbin/diskutil", "list", "-plist", "physical"]))
    attached = plistlib.loads(subprocess.check_output(
        ["/usr/sbin/diskutil", "list", "-plist", "external", "physical"]))
    if backing_disks(source, physical) & backing_disks(target, attached):
        raise ValueError("source and destination share a physical disk")


def external(base, dest):
    if not dest.name or ".." in dest.parts or dest.is_symlink() or dest.is_mount():
        raise ValueError("choose a dedicated destination directory")
    parent = dest.parent.resolve(strict=True)
    if parent != dest.parent.absolute():
        raise ValueError("use the direct destination path without links")
    if not parent.is_dir() or parent.stat().st_dev == base.stat().st_dev:
        raise ValueError("same volume: use an independent external disk")
    check_drives(volume(base), volume(parent))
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
    if not base.is_dir() or base.resolve() != base:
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
