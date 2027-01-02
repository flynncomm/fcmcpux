"""Build a standalone application twice with isolated test keys. Never start adb."""
from hashlib import sha256
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/studio"))
import targets


def icon():
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name+data))
    raw = (b"\0" + b"\x20\x77\xbc"*512)*512
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB",512,512,8,2,0,0,0)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def check():
    if not os.environ.get("ANDROID_HOME") or not os.environ.get("JAVA_HOME"):
        raise SystemExit("Set ANDROID_HOME to the Android SDK directory and JAVA_HOME to JDK 17")
    tools = Path(os.environ["ANDROID_HOME"]) / "build-tools/35.0.0"
    with tempfile.TemporaryDirectory(prefix="FCM fixture ") as tmp:
        root = Path(tmp)
        app = root / "My Meter"
        key = root / "fixture.p12"
        env = dict(os.environ, HOME=tmp, FCM_STORE_PASS="temporary-fixture", ADB="/no/implicit/device")
        env.pop("FCM_KEY_PASS", None)
        env["PATH"] = str(Path(env["JAVA_HOME"]) / "bin") + os.pathsep + env["PATH"]

        def run(*args, fails=False):
            result = subprocess.run(args, env=env, timeout=90, cwd=ROOT, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            assert bool(result.returncode) == fails, result.stdout
            return result.stdout

        run("keytool", "-genkeypair", "-keystore", key, "-storetype", "PKCS12",
            "-storepass:env", "FCM_STORE_PASS", "-alias", "fixture", "-keyalg", "RSA",
            "-keysize", "2048", "-validity", "2", "-dname", "CN=Disposable test")
        run("./fcm", "new", app, "--id", "org.example.meter", "--name", "Test & Verify")
        (app / "icon.png").write_bytes(icon())
        desc = app / "fcm.json"
        config = json.loads(desc.read_bytes())
        config["application"].update(persist=True, icon="icon.png")
        desc.write_text(json.dumps(config))
        run("./fcm", "doctor", "--app", app, "--target", "android")
        build = ("./fcm", "build", "--app", app, "--target", "android")
        signed = (*build, "--release", "--keystore", key, "--alias", "fixture")
        dest = app / "build/android"
        development = dest / "org.example.meter.dev.apk"
        release = dest / "org.example.meter-1.0.0-1.apk"

        def verify(apk, identifier, version):
            info = run(tools / "aapt2", "dump", "badging", apk)
            assert f"name='{identifier}' versionCode='{version}'" in info
            assert "Test & Verify" in info and "android.permission.INTERNET" not in info
            with zipfile.ZipFile(apk) as archive:
                assert "res/drawable/icon.png" in archive.namelist()
                assert not any(name.endswith((".p12", ".jks", ".keystore")) for name in archive.namelist())
                assert b"StudioLink" not in archive.read("classes.dex")
            return run(tools / "apksigner", "verify", "--print-certs", apk)

        run(*build)
        debug = verify(development, "org.example.meter.dev", 1)
        run(*signed)
        signer = verify(release, "org.example.meter", 1)
        assert signer != debug
        digest = release.with_suffix(".apk.sha256").read_text()
        assert "Preserve" in run(*signed, fails=True)
        assert digest == f"{sha256(release.read_bytes()).hexdigest()}  {release.name}\n"
        config["application"].update(version="1.0.1")
        desc.write_text(json.dumps(config))
        assert "above 1" in run(*signed, fails=True)
        config["application"].update(build=2)
        desc.write_text(json.dumps(config))
        # Hold the directory lock in this process while a second publisher
        # tries a different filename. A versionCode must have one owner.
        with targets.output_lock(dest):
            assert "Another build" in run(*signed, fails=True)
        checksum = release.with_suffix(".apk.sha256")
        checksum.write_text("0"*64 + "  " + release.name + "\n")
        assert "checksum mismatch" in run(*signed, fails=True)
        checksum.unlink()
        assert "APK and checksum" in run(*signed, fails=True)
        checksum.write_text(digest)
        archived = release.rename(root / release.name)
        assert "APK and checksum" in run(*signed, fails=True)
        archived.rename(release)
        assert not (dest / "org.example.meter-1.0.1-2.apk").exists()
        run(*build)
        assert verify(development, "org.example.meter.dev", 2) == debug
        other = root / "other.p12"
        run("keytool", "-genkeypair", "-keystore", other, "-storetype", "PKCS12",
            "-storepass:env", "FCM_STORE_PASS", "-alias", "other", "-keyalg", "RSA",
            "-keysize", "2048", "-validity", "2", "-dname", "CN=Other test")
        assert "original key" in run(*build, "--release", "--keystore", other, "--alias", "other", fails=True)
        run(*signed)
        assert verify(dest / "org.example.meter-1.0.1-2.apk", "org.example.meter", 2) == signer
        assert checksum.read_text() == digest == f"{sha256(release.read_bytes()).hexdigest()}  {release.name}\n"
        print("PASS: standalone Android identities, icons, signing, upgrade and release preservation")
        print("PASS: competing builds and incomplete or mismatched release pairs")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Android checks require Python assertions")
    check()
