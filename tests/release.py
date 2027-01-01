"""Offline release checks. No SDK, signing identity, network or phone."""
import json
from hashlib import sha256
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
history = apk.release_history(android, info)
latest = max(history, key=apk.version_code)
assert history["1.0.0"] == "6ccb53ef840a89902b757a119acab9c56fc49e2f5158ed7f9aa3cd4cabbb3422"
assert history["1.0.1"] == "456ae3f72fc73bd0701ebac97761ffb1a2527914af24fc2be0149853d02f72fb"
assert history["1.1.1"] == "5a082530e7e3fb7434793f4bee49d8c315a6104670d75e6fc4f7c72d8fb15c9b"
assert sha256((app / "sky_v1.inc").read_bytes()).hexdigest() == (
    "7275f18e27208ad4e614e5d53a8f25e0607bbecc7eab59567e923765d6a9bd27")


def reject(fn, *args, **kwargs):
    try:
        fn(*args, **kwargs)
    except (ValueError, FileExistsError):
        return
    raise AssertionError(f"{fn.__name__} accepted invalid release inputs")


reject(apk.release_history, android, dict(info, version="1.0.0"))
reject(apk.release_history, android, dict(info, version=latest), candidate=True)
reject(apk.release_history, android, dict(info, certificate_sha256="0"*64))
reject(apk.release_history, android, dict(info, package="com.example.test"))
candidate = dict(info, version=f"{int(latest.split('.')[0])+1}.0.0")
assert apk.release_history(android, candidate, candidate=True) == history
releases = []
for v, digest in history.items():
    name = apk.release_name(v)
    assets = [dict(name=n, state="uploaded", digest="sha256:"+h) for n, h in
              ((name, digest), (name+".sha256", sha256(apk.checksum(name, digest)).hexdigest()))]
    releases.append(dict(tag_name="observatory-v"+v, draft=False, prerelease=False, assets=assets))
apk.check_published(history, releases)
reject(apk.check_published, history, releases[:-1])
reject(apk.check_published, history, releases+[dict(releases[0], tag_name="observatory-v"+candidate["version"])])
for field in ("draft", "prerelease"):
    reject(apk.check_published, history, [dict(releases[0], **{field: True}), *releases[1:]])
for asset in releases[0]["assets"]:
    for invalid in ({"state": "partial"}, {"digest": None}, {"digest": "sha256:"+"0"*64}):
        with patch.dict(asset, invalid):
            reject(apk.check_published, history, releases)
evidence = dict(previous=latest, version=candidate["version"], sha256="1"*64, clean_install=True,
                certificate_sha256=info["certificate_sha256"], in_place_upgrade=True, preferences_retained=True)
apk.check_evidence(evidence, latest, candidate, "1"*64)
for key in evidence:
    reject(apk.check_evidence, {k: v for k, v in evidence.items() if k != key}, latest, candidate, "1"*64)
    wrong = 1 if evidence[key] is True else "0"*64
    reject(apk.check_evidence, dict(evidence, **{key: wrong}), latest, candidate, "1"*64)
print("PASS: release progression, pinned identity, rollback digests and upgrade evidence")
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
    source = work / "candidate.apk"
    dest = work / "release.apk"
    checksum = dest.with_suffix(".apk.sha256")
    source.write_bytes(b"fixture")
    checksum.write_bytes(b"rollback")
    reject(apk.publish_pair, source, dest)
    assert not dest.exists() and checksum.read_bytes() == b"rollback"
    checksum.unlink()
    digest = apk.publish_pair(source, dest)
    assert not source.exists()
    source.write_bytes(b"changed")
    reject(apk.publish_pair, source, dest)
    assert dest.read_bytes() == b"fixture" and checksum.read_bytes() == apk.checksum(dest.name, digest)
    print("PASS: no overwrite of existing APK or checksum")
    attr = "{http://schemas.android.com/apk/res/android}"
    doc = ET.parse(apk.release_manifest(android, work, info))
    assert doc.getroot().get("package") == "com.flynncomm.observatory"
    assert doc.getroot().get(attr+"versionName") == version
    assert doc.getroot().get(attr+"versionCode") == str(apk.version_code(version))
    assert doc.find("uses-sdk").get(attr+"minSdkVersion") == "26"
    assert doc.find("uses-sdk").get(attr+"targetSdkVersion") == "35"
    assert doc.find("application").get(attr+"label") == "Observatory"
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
