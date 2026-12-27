"""Offline release checks. No SDK, signing identity, network or phone."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
from unittest.mock import patch
import xml.etree.ElementTree as ET

if not __debug__:
    sys.exit("Release tests require Python assertions")
root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "examples/display/android"))
import apk

app = root / "examples/observatory"
android = app / "android"
info = json.loads((android / "release.json").read_bytes())
version = info["version"]
assert apk.version_code("1.0.0") < apk.version_code("1.0.99") < apk.version_code("1.1.0")
assert apk.version_code("1.99.99") < apk.version_code("2.0.0")
assert apk.version_code("1.0.0") == 10000
for bad in ("0.3.2-dev", "01.0.0", "1.100.0", "1.0.100", "1", "../1.0.1"):
    try:
        apk.version_code(bad)
        raise AssertionError(bad)
    except ValueError:
        pass
with tempfile.TemporaryDirectory(prefix="release-test-") as tmp:
    work = Path(tmp)
    attr = "{http://schemas.android.com/apk/res/android}"
    doc = ET.parse(apk.release_manifest(android, work, info))
    assert doc.getroot().get("package") == "com.flynncomm.observatory"
    assert doc.getroot().get(attr+"versionCode") == str(apk.version_code(version))
    assert doc.find("application").get(attr+"allowBackup") == "false"
    assert doc.find("application").get(attr+"icon") == "@mipmap/observatory"
    assert doc.find("application").get(attr+"fullBackupContent") == "false"
    assert doc.find("application").get(attr+"dataExtractionRules") == "@xml/extraction_rules"
    rules = ET.parse(android / "res/xml/extraction_rules.xml")
    for method in ("cloud-backup", "device-transfer"):
        assert rules.find(f"{method}/exclude[@domain='sharedpref']").get("path") == "."
    assert doc.find("application/activity").get(attr+"name") == "com.flynncomm.fcmcpux.observatory.ObservatoryActivity"
    assert [p.get(attr+"name") for p in doc.findall("uses-permission")] == ["android.permission.INTERNET"]
    # Simulate both checks without invoking Keychain, a real signer or Android tools.
    key = work / "mock.p12"
    key.touch(mode=0o600)
    with patch.dict(os.environ, OBSERVATORY_KEYSTORE=str(key)), \
            patch.object(sys.stdin, "isatty", return_value=True), \
            patch.object(apk.getpass, "getpass", return_value="fixture"), \
            patch.object(subprocess, "check_output", return_value=b"wrong certificate") as output, \
            patch.object(subprocess, "run") as run:
        try:
            apk.sign_release(work, work, work / "test.apk", info)
            raise AssertionError("Allowed the wrong keystore")
        except ValueError as error:
            assert "certificate mismatch" in str(error)
        run.assert_not_called()
        output.return_value = "Signer #1 certificate SHA-256 digest: " + "0"*64
        try:
            apk.verify_release(work, work / "test.apk", info)
            raise AssertionError("Allowed the wrong APK signer")
        except ValueError as error:
            assert "Unexpected APK signer" in str(error)
    print("PASS: release manifest, backup exclusions, version numbering and signer checks")
    sources = json.loads((app / "fcm.json").read_bytes())["sources"]
    subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-O2", "-Wall", "-Wextra",
                    "-Werror", *shlex.split(os.environ.get("CFLAGS", "")), "-Iinclude", "-I", app,
                    "-DFCM_CANVAS_LOGICAL_WIDTH=1200", "-DFCM_CANVAS_LOGICAL_HEIGHT=540",
                    f'-DOBSERVATORY_RELEASE="{version}"', "-DFCM_APP_USB_BUTTON=0",
                    "tests/release.c", "src/stage.c", "src/canvas.c", app / "app.c",
                    *(app / path for path in sources), "-lm", "-o", work / "release"], cwd=root, check=True)
    subprocess.run([work / "release"], check=True)
