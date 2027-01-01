"""Offline maintenance checks. Use fixtures only; never open the research tree."""
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gazetteer
import research
import sdk
from string_pool import StringPool


class Maintenance(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()

    def test_package_rollback(self):
        replace = Path.replace

        def fail_checksum(src, dest):
            if dest == checksum:
                self.assertNotEqual(archive.read_bytes(), original)
                raise PermissionError("checksum blocked")
            return replace(src, dest)

        for name in ("fcmcpux-sdk", "fcmcpux-display"):
            archive = self.root / (name + ".tar.gz")
            checksum = archive.with_suffix(".gz.sha256")
            original = None
            with patch.object(Path, "replace", fail_checksum), self.assertRaisesRegex(PermissionError, "blocked"):
                sdk.package(self.root, {"README.md": b"first"}, name)
            self.assertFalse(archive.exists() or checksum.exists())
            sdk.package(self.root, {"README.md": b"first"}, name)
            original = archive.read_bytes()
            with patch.object(Path, "replace", fail_checksum), self.assertRaisesRegex(PermissionError, "blocked"):
                sdk.package(self.root, {"README.md": b"next"}, name)
            self.assertEqual(archive.read_bytes(), original)
            self.assertEqual(checksum.read_bytes(), sdk.sums({archive.name: original}))
            sdk.package(self.root, {"README.md": b"next"}, name)
            self.assertNotEqual(archive.read_bytes(), original)
            self.assertEqual(checksum.read_bytes(), sdk.sums({archive.name: archive.read_bytes()}))
        self.assertFalse(any(p.is_dir() for p in self.root.iterdir()))

    def test_drives(self):
        def apfs(*stores):
            return dict(Internal=False, BusProtocol="USB",
                        APFSPhysicalStores=[dict(APFSPhysicalStore=s) for s in stores])

        def drive(name):
            return dict(DeviceIdentifier=name, Partitions=[
                dict(DeviceIdentifier=name + suffix) for suffix in ("s1", "s2")])

        def disks(*names):
            return plistlib.dumps(dict(AllDisksAndPartitions=list(map(drive, names))))

        def listing(cmd):
            return disks("disk5", "disk6") if "external" in cmd else disks("disk0", "disk5", "disk6")

        with patch.object(research.subprocess, "check_output", side_effect=listing):
            target = apfs("disk5s2")
            for origin in (apfs("disk5s2"), apfs("disk5s1"), apfs("disk0s2", "disk5s2"),
                           dict(DeviceIdentifier="disk5s1")):
                with self.assertRaisesRegex(ValueError, "share a physical disk"):
                    research.check_drives(origin, target)
            origin = apfs("disk0s2")
            research.check_drives(origin, target)
            for bad in (apfs(), apfs("disk6s1", "disk0s1"), apfs("unknown"),
                        dict(apfs("disk5s1"), Internal=True), dict(apfs("disk5s1"), BusProtocol="Disk Image")):
                with self.assertRaises(ValueError):
                    research.check_drives(origin, bad)

    def test_destination(self):
        with self.assertRaisesRegex(ValueError, "same volume"):
            research.external(self.root, self.root / "new copy")
        alias = self.root / "alias"
        alias.symlink_to(self.root)
        with self.assertRaisesRegex(ValueError, "links"):
            research.external(self.root, alias / "new copy")

    def test_copy(self):
        src, dest = self.root / "source", self.root / "backup"
        src.mkdir()
        (src / "empty").mkdir(mode=0o700)
        (src / "run").write_bytes(b"original")
        (src / "run").chmod(0o750)
        inventory = research.walk(src)
        with patch.object(research, "sync_directory", wraps=research.sync_directory) as sync:
            digest = research.compare(src, dest, inventory, True)
            self.assertEqual([c.args[0] for c in sync.call_args_list], [dest / "empty", dest, self.root])
            sync.assert_called_with(self.root, final=True)
        self.assertEqual(research.compare(src, dest, inventory, False), digest)
        with self.assertRaises(FileExistsError):
            research.compare(src, dest, inventory, True)
        dest.chmod(0o755)
        with self.assertRaisesRegex(ValueError, "private"):
            research.compare(src, dest, inventory, False)
        dest.chmod(0o700)
        (dest / "run").chmod(0o700)
        with self.assertRaisesRegex(ValueError, "inventory"):
            research.compare(src, dest, inventory, False)
        (dest / "run").write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "read-back"):
            research.compare(src, dest, inventory, False)
        (src / "link").symlink_to(src / "run")
        with self.assertRaisesRegex(ValueError, "link"):
            research.walk(src)

    def test_sync_failure(self):
        src, dest = self.root / "source", self.root / "backup"
        src.mkdir()
        (src / "data").write_bytes(b"test")
        (src / "data").chmod(0o640)

        def fail(fd):
            self.assertEqual(os.fstat(fd).st_mode & 0o777, 0o640)
            raise OSError("flush failed")

        with patch.object(os, "fsync", side_effect=fail), self.assertRaisesRegex(OSError, "flush failed"):
            research.compare(src, dest, research.walk(src), True)

    def test_cache(self):
        path = self.root / "places"
        good = b"pinned data"
        pin = (path.name, sha256(good).hexdigest())
        with patch.object(gazetteer, "INPUTS", {path.name: pin}), \
             patch.object(gazetteer, "download", side_effect=lambda url, out: out.write(b"bad")) as fetch:
            with self.assertRaisesRegex(ValueError, "differs"):
                gazetteer.inputs(self.root, True)
            self.assertEqual(list(self.root.iterdir()), [])
            path.write_bytes(b"old, mismatched data")
            with self.assertRaises(ValueError):
                gazetteer.inputs(self.root, False)
            self.assertEqual(fetch.call_count, 1)
            with self.assertRaises(ValueError):
                gazetteer.inputs(self.root, True)
            self.assertEqual(path.read_bytes(), b"old, mismatched data")
            fetch.side_effect = lambda url, out: out.write(good)
            gazetteer.inputs(self.root, True)
            gazetteer.inputs(self.root, True)
            gazetteer.inputs(self.root, False)
            self.assertEqual(path.read_bytes(), good)
            self.assertEqual(fetch.call_count, 3)

    def test_string_pool(self):
        pool = StringPool()
        # Fill the first C literal exactly. Empty fields and a leading digit
        # in the next block must survive implicit and explicit terminators.
        self.assertEqual(pool.offset("A" * 4094), 0)
        self.assertEqual(pool.offset(""), 4095)
        self.assertEqual(pool.offset("M31"), 4096)
        self.assertEqual(pool.offset("007"), 4100)
        self.assertEqual(pool.offset(""), 4095)
        self.assertEqual(pool.offset("M31"), 4096)
        self.assertEqual(pool.size, 4104)
        source = list(pool.definition("TestStrings", "strings"))
        self.assertEqual(source[-6:-2], ['"' + "A"*4094 + r'\0"', '"",', r'"M31\0"', '"007",'])
        for invalid in ("A\0B", "é", '"', "\\", "A"*4096):
            with self.assertRaises(ValueError):
                pool.offset(invalid)


if __name__ == "__main__":
    unittest.main()
