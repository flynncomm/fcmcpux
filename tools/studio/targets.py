"""Build a standalone scene in the consuming project. Studio keeps its own identity."""
from contextlib import contextmanager
import fcntl
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from xml.etree import ElementTree as ET
import zlib

from android_build import ANDROID, HERE, ROOT, Toolchain, run, scene_sources
import project


ACTIVITY = "com.flynncomm.fcmcpux.studio.SceneActivity"


@contextmanager
def output_lock(folder):
    """Use the directory itself so a stopped build cannot leave a stale lock."""
    fd = os.open(folder, os.O_RDONLY)
    try:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise ValueError(f"Another build is writing to {folder}; retry when it finishes") from error
        yield
    finally:
        os.close(fd)


def check_pixels(header, compressed, palette):
    # Check the deflated row lengths and filter bytes, including Adam7 passes.
    depth, color, method, filtering, interlace = header
    depths = {0: (1, 2, 4, 8, 16), 2: (8, 16), 3: (1, 2, 4, 8), 4: (8, 16), 6: (8, 16)}
    if (depth not in depths.get(color, ()) or method or filtering or interlace > 1 or
            (color == 3 and not 0 < palette <= 1 << depth) or (color in (0, 4) and palette)):
        raise ValueError("invalid color format or palette")
    bits = depth * {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    passes = [(512, 512)] if not interlace else [
        (64, 64), (64, 64), (128, 64), (128, 128), (256, 128), (256, 256), (512, 256)]
    rows = [1 + (width * bits + 7)//8 for width, height in passes for _ in range(height)]
    size = sum(rows)
    stream = zlib.decompressobj()
    pixels = stream.decompress(compressed, size + 1)
    if not stream.eof or stream.unused_data or len(pixels) != size:
        raise ValueError("incomplete or extra image data")
    pos = 0
    for row in rows:
        if pixels[pos] > 4:
            raise ValueError("invalid scanline filter")
        pos += row


def icon(entry, app):
    if not app.icon:
        return None
    path = entry.parent / app.icon
    data = path.read_bytes()
    if (data[:16] != b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" or
            data[16:24] != struct.pack(">II", 512, 512) or data[-8:] != b"IEND\xaeB`\x82"):
        raise ValueError(f"{path}: expected a 512 × 512 PNG")
    offset, palette = 8, 0
    image = bytearray()
    previous = None
    while offset < len(data):
        n = int.from_bytes(data[offset:offset+4], "big")
        end = offset + 8 + n
        if end + 4 > len(data) or zlib.crc32(data[offset+4:end]) != int.from_bytes(data[end:end+4], "big"):
            raise ValueError(f"{path}: damaged PNG chunk")
        kind = data[offset+4:offset+8]
        if kind == b"IDAT":
            if image and previous != kind:
                raise ValueError(f"{path}: separated PNG image chunks")
            image.extend(data[offset+8:end])
        elif kind == b"PLTE":
            if image or palette or n % 3 or not 3 <= n <= 768:
                raise ValueError(f"{path}: invalid PNG palette")
            palette = n//3
        elif kind == b"IEND":
            if n or end+4 != len(data):
                raise ValueError(f"{path}: invalid PNG end")
        elif offset != 8 and not kind[0] & 32:
            raise ValueError(f"{path}: unexpected critical PNG chunk {kind!r}")
        previous = kind
        offset = end + 4
    try:
        if previous != b"IEND":
            raise ValueError("missing end chunk")
        check_pixels(data[24:29], image, palette)
    except (zlib.error, ValueError) as error:
        raise ValueError(f"{path}: invalid PNG: {error}") from error
    return data


def android_id(app, release=False):
    return app.id if release else app.id + ".dev"


def android_path(entry, app, release=False):
    stem = f"{app.id}-{app.version}-{app.build}" if release else android_id(app)
    return entry.parent / "build/android" / (stem + ".apk")


def android_manifest(stage, app, png, release):
    res = stage / "res/drawable"
    res.mkdir(parents=True)
    if png:
        (res / "icon.png").write_bytes(png)
    else:
        shutil.copyfile(ANDROID / "res/drawable/meter.xml", res / "icon.xml")
    manifest = ET.Element("manifest", {
        "xmlns:android": "http://schemas.android.com/apk/res/android",
        "package": android_id(app, release), "android:versionCode": str(app.build),
        "android:versionName": app.version})
    ET.SubElement(manifest, "uses-sdk", {"android:minSdkVersion": "26", "android:targetSdkVersion": "35"})
    application = ET.SubElement(manifest, "application", {
        "android:label": app.name + ("" if release else " (Dev)"),
        "android:icon": "@drawable/icon", "android:allowBackup": "false",
        "android:theme": "@android:style/Theme.Material.NoActionBar.Fullscreen"})
    activity = ET.SubElement(application, "activity", {
        "android:name": ACTIVITY, "android:exported": "true",
        "android:configChanges": "orientation|screenSize|screenLayout|smallestScreenSize|keyboardHidden",
        "android:screenOrientation": "unspecified" if app.viewport == "adaptive" else "sensorLandscape"})
    intent = ET.SubElement(activity, "intent-filter")
    ET.SubElement(intent, "action", {"android:name": "android.intent.action.MAIN"})
    ET.SubElement(intent, "category", {"android:name": "android.intent.category.LAUNCHER"})
    path = stage / "AndroidManifest.xml"
    ET.ElementTree(manifest).write(path, encoding="utf-8", xml_declaration=True)
    return path


def signer(tools, apk):
    report = subprocess.check_output([tools / "apksigner", "verify", "--print-certs", apk], text=True)
    digests = re.findall(r"^Signer #\d+ certificate SHA-256 digest: ([0-9a-fA-F]{64})$", report, re.M)
    if len(digests) != 1:
        raise ValueError(f"{apk}: expected one verified signing certificate")
    return digests[0]


def check_package(tools, apk, identifier, version, build):
    info = subprocess.check_output([tools / "aapt2", "dump", "badging", apk], text=True)
    expected = f"package: name='{identifier}' versionCode='{build}' versionName='{version}'"
    if not info.startswith(expected) or f"launchable-activity: name='{ACTIVITY}'" not in info:
        raise ValueError(f"{apk}: Android package identity, version or launch activity differs from the project")


def previous_release(tools, apk, app):
    # Compare against retained local releases. The publisher keeps the durable
    # release history when artifacts are archived outside the build directory.
    pattern = re.compile(re.escape(app.id) + r"-(\d+\.\d+\.\d+)-(\d+)\.apk(?:\.sha256)?")
    history = {}
    for path in apk.parent.iterdir():
        match = pattern.fullmatch(path.name)
        if not match:
            continue
        previous = path.with_suffix("") if path.suffix == ".sha256" else path
        build = int(match[2])
        if build in history and history[build][0] != previous:
            raise ValueError(f"Conflicting release APKs for application.build {build} in {apk.parent}")
        history[build] = previous, match[1]
    if not history:
        return None
    latest = max(history)
    previous, version = history[latest]
    if app.build <= latest:
        raise ValueError(f"Increment application.build above {latest} to upgrade {previous.name}")
    checksum = previous.with_suffix(".apk.sha256")
    if not all(p.is_file() and not p.is_symlink() for p in (previous, checksum)):
        raise ValueError(f"Restore the original release APK and checksum for {previous.name}")
    expected = f"{sha256(previous.read_bytes()).hexdigest()}  {previous.name}\n"
    if checksum.read_bytes() != expected.encode():
        raise ValueError(f"Release checksum mismatch for {previous.name}; restore the original pair")
    check_package(tools, previous, app.id, version, latest)
    return previous


def sign_release(tools, stage, apk, key, alias, previous, development):
    # Passwords are prompted for by apksigner or supplied through its env:
    # interface. Neither the descriptor nor the command line contains a password.
    options = []
    for flag, var in (("--ks-pass", "FCM_STORE_PASS"), ("--key-pass", "FCM_KEY_PASS")):
        if var in os.environ:
            options.extend([flag, "env:" + var])
    signed = stage / apk.name
    run(tools / "apksigner", "sign", "--ks", key, "--ks-key-alias", alias, *options,
        "--v4-signing-enabled", "false", "--out", signed, stage / "aligned.apk")
    certificate = signer(tools, signed)
    if previous and certificate != signer(tools, previous):
        raise ValueError(f"Signing certificate differs from {previous.name}; select the original key")
    if development.is_file() and certificate == signer(tools, development):
        raise ValueError("Use a release signing certificate separate from the development APK")
    run(tools / "zipalign", "-c", "-P", "16", "4", signed)
    digest = signed.with_suffix(".apk.sha256")
    digest.write_text(f"{sha256(signed.read_bytes()).hexdigest()}  {apk.name}\n")
    # Files are staged on the same volume. Never displace an earlier artifact.
    os.link(signed, apk)
    try:
        os.link(digest, apk.with_suffix(".apk.sha256"))
    except OSError:
        apk.unlink()
        raise
    print("Signing certificate SHA-256:", certificate)
    print("Verified ARM64 release APK and checksum:", apk)


def android(entry, config, release, key, alias):
    app = config.application
    apk = android_path(entry, app, release)
    if release:
        if not key or not alias or not key.is_file():
            raise ValueError("--release needs --keystore PATH and --alias NAME for an existing signing key")
        if key.resolve().name == "debug.p12" or apk.parent.parent.resolve() in key.resolve().parents:
            raise ValueError("Keep the release keystore outside the build directory, separate from debug.p12")
    png = icon(entry, app)
    sdk = Toolchain()
    apk.parent.mkdir(parents=True, exist_ok=True)
    with output_lock(apk.parent), tempfile.TemporaryDirectory(dir=apk.parent) as tmp:
        if release:
            if any(os.path.lexists(p) for p in (apk, apk.with_suffix(".apk.sha256"))):
                raise ValueError(f"Preserve the existing release or checksum at {apk}; increment application.build")
            previous = previous_release(sdk.tools, apk, app)
        stage = Path(tmp)
        manifest = android_manifest(stage, app, png, release)
        sdk.package(stage, stage, [ANDROID / "scene.c", HERE / "scene.c", *app.defines(),
                                  *scene_sources(entry, config)],
                    [ANDROID / "SceneActivity.java", ANDROID / "Contacts.java"], manifest=manifest)
        check_package(sdk.tools, stage / "aligned.apk", android_id(app, release), app.version, app.build)
        if release:
            sign_release(sdk.tools, stage, apk, key, alias, previous, android_path(entry, app))
        else:
            sdk.sign_test(stage, apk)


def macos(entry, config):
    if sys.platform != "darwin":
        raise ValueError("Build macOS applications on a Mac with Xcode Command Line Tools")
    app = config.application
    png = icon(entry, app)
    out = entry.parent / "build/macos"
    out.mkdir(parents=True, exist_ok=True)
    dest = out / (app.name + ".app")
    with output_lock(out):
        build_bundle(entry, config, png, dest)


def build_bundle(entry, config, png, dest):
    app, out = config.application, dest.parent
    if os.path.lexists(dest):
        try:
            info = plistlib.loads((dest / "Contents/Info.plist").read_bytes())
        except (OSError, plistlib.InvalidFileException):
            info = {}
        if (dest.is_symlink() or not isinstance(info, dict) or info.get("FCMCPUxScene") != 1 or
                info.get("CFBundleIdentifier") != app.id):
            raise ValueError(f"Refusing to replace an unmanaged bundle: {dest}")
        run("codesign", "--verify", "--strict", dest)
        signature = subprocess.check_output(["codesign", "-dv", dest], stderr=subprocess.STDOUT, text=True)
        if "Signature=adhoc" not in signature.splitlines():
            raise ValueError(f"Refusing to replace a publisher-signed bundle: {dest}")
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        bundle = Path(tmp) / dest.name
        contents = bundle / "Contents"
        resources = contents / "Resources"
        resources.mkdir(parents=True)
        executable = contents / "MacOS/scene"
        executable.parent.mkdir()
        info = dict(CFBundleName=app.name, CFBundleDisplayName=app.name, CFBundleIdentifier=app.id,
                    CFBundleShortVersionString=app.version, CFBundleVersion=str(app.build),
                    CFBundleExecutable="scene", CFBundlePackageType="APPL", NSHighResolutionCapable=True,
                    LSMinimumSystemVersion="13.0", FCMCPUxScene=1)
        if png:
            info["CFBundleIconFile"] = "Icon.icns"
            (resources / "Icon.icns").write_bytes(struct.pack(">4sI4sI", b"icns", len(png)+16,
                                                                b"ic09", len(png)+8) + png)
        (contents / "Info.plist").write_bytes(plistlib.dumps(info))
        shutil.copyfile(ROOT / "LICENSE", resources / "LICENSE")
        run("clang", "-std=c11", "-mmacosx-version-min=13.0", "-Wall", "-Wextra", "-Werror",
            "-fobjc-arc", "-O2", "-I", ROOT / "include", "-I", HERE,
            f"-fmacro-prefix-map={ROOT}=fcmcpux", f"-fmacro-prefix-map={entry.parent}=app",
            *config.flags(), *app.defines(), entry, *config.sources, HERE / "scene.c", HERE / "macos.m",
            ROOT / "src/canvas.c", ROOT / "src/stage.c", ROOT / "src/display.c",
            "-framework", "Cocoa", "-o", executable)
        run("codesign", "--force", "--sign", "-", bundle)
        run("codesign", "--verify", "--strict", bundle)
        try:
            subprocess.run([executable, "--check"], check=True, timeout=5)
        except subprocess.TimeoutExpired as error:
            raise ValueError("Native scene check timed out after 5 seconds; check the frame callback") from error
        previous = out / (Path(tmp).name + ".previous")
        if dest.exists():
            dest.rename(previous)
        try:
            bundle.rename(dest)
        except OSError:
            if previous.exists():
                previous.rename(dest)
            raise
        if previous.exists():
            shutil.rmtree(previous)
    print("Verified local macOS application:", dest)


def build(entry, args):
    if (args.keystore or args.alias) and not args.release:
        raise ValueError("Use --keystore and --alias only with --target android --release")
    if args.release and args.target != "android":
        raise ValueError("--release requires --target android")
    config = project.standalone(entry)
    if args.target == "macos":
        macos(entry, config)
    else:
        android(entry, config, args.release, args.keystore, args.alias)
