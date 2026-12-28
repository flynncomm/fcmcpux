"""Build ARM64 samples and the separately signed Observatory release."""
import getpass
import os
from hashlib import sha256
import io
import json
from pathlib import Path
import platform
import re
import shlex
import struct
import subprocess
import sys
import tarfile
import tempfile
from urllib.request import urlopen
import xml.etree.ElementTree as ET
import zipfile


def run(*args):
    subprocess.run(args, check=True)


def box2d(stage, version, checksum):
    """Only the explicit showcase targets fetch the pinned MIT physics dependency."""
    name = "box2d-" + version
    archive = Path("build") / (name + ".tar.gz")
    if archive.exists():
        data = archive.read_bytes()
    else:
        url = "https://codeload.github.com/erincatto/box2d/tar.gz/refs/tags/v" + version
        with urlopen(url, timeout=40) as response:
            data = response.read()
    if sha256(data).hexdigest() != checksum:
        sys.exit(f"Unexpected Box2D checksum. Check {archive} before rebuilding.")
    if not archive.exists():
        cached = stage / archive.name
        cached.write_bytes(data)
        cached.replace(archive)
    with tarfile.open(fileobj=io.BytesIO(data)) as files:
        for entry in files:
            path = Path(entry.name)
            if not entry.isfile() or ".." in path.parts or path.parts[0] != name:
                continue
            if path != Path(name, "LICENSE") and not (
                    path.parts[1] in ("src", "include") and path.suffix in (".h", ".c")):
                continue
            dest = stage / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(files.extractfile(entry).read())
    return stage / name


def physics(cc, stage, version, checksum):
    root = box2d(stage, version, checksum)
    # Keep third-party flags and C17 code separate from the portable C11 renderer.
    sources = sorted((root / "src").glob("*.c"))
    subprocess.run([*cc, "-std=gnu17", "-O2", "-DNDEBUG", "-ffp-contract=off", "-fPIC",
                    "-fvisibility=hidden", "-I", root.resolve() / "include", "-I", root.resolve() / "src",
                    "-c", *(src.resolve() for src in sources)], cwd=stage, check=True)
    return root, sorted(stage.glob("*.o"))


def check_physics(version, checksum):
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        stage = Path(tmp)
        cc = shlex.split(os.environ.get("CC", "cc"))
        root, lib = physics(cc, stage, version, checksum)
        run(*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", root / "include",
            "-I../../../include", "-I..", "physics.c", "check_physics.c", "../../../src/display.c",
            *lib, "-lm", "-o", "build/check-physics")
        run("build/check-physics")


def globe_shaders(stage, tools, source):
    """Validate and embed SPIR-V in the ARM64 library, with no runtime file I/O."""
    with (stage / "globe_spv.h").open("w") as header:
        for weather, name in enumerate(("orbit", "weather")):
            binary = stage / (name + ".spv")
            run(tools / "glslc", "--target-env=vulkan1.1", "-O", f"-DWEATHER={weather}",
                source, "-o", binary)
            run(tools / "spirv-val", "--target-env", "vulkan1.1", binary)
            words = struct.iter_unpack("<I", binary.read_bytes())
            header.write(f"static const uint32_t {name}_spv[] = {{\n")
            header.write("".join(f"0x{word:08x},\n" for word, in words))
            header.write("};\n")


def version_code(version):
    # Two decimal digits per minor and patch; no aliases like 01.0.0.
    if not re.fullmatch(r"[1-9][0-9]{0,4}(?:\.(?:0|[1-9][0-9]?)){2}", version):
        raise ValueError("Expected release version MAJOR.MINOR.PATCH with minor and patch below 100")
    major, minor, patch = map(int, version.split("."))
    return major * 10000 + minor * 100 + patch


def release_history(resources, info, *, candidate=False):
    published = json.loads((resources / "published.json").read_bytes())
    if (published["package"] != "com.flynncomm.observatory" or
            any(info[k] != published[k] for k in ("package", "certificate_sha256"))):
        raise ValueError("Published Observatory identity changed")
    history = published["apks"]
    if not history or any(not re.fullmatch("[0-9a-f]{64}", h) for h in history.values()):
        raise ValueError("Missing or malformed published APK digest")
    latest = max(history, key=version_code)
    if version_code(info["version"]) < version_code(latest) or (candidate and info["version"] == latest):
        raise ValueError(f"Release must advance past published version {latest}")
    return history


def release_name(version):
    version_code(version)
    return f"Observatory-{version}-arm64-v8a.apk"


def checksum(name, digest):
    return f"{digest}  {name}\n".encode("ascii")


def publish_pair(source, apk):
    """Stage complete files on the same volume. Never replace either existing name."""
    digest = sha256(source.read_bytes()).hexdigest()
    with tempfile.NamedTemporaryFile(dir=source.parent) as check:
        check.write(checksum(apk.name, digest))
        check.flush()
        os.link(source, apk)
        try:
            os.link(check.name, apk.with_suffix(".apk.sha256"))
        except OSError:
            if apk.samefile(source):
                apk.unlink()
            raise
    source.unlink()
    return digest


def check_published(history, releases):
    """Compare both GitHub assets for every previously published version."""
    found = set()
    for release in releases:
        tag = release["tag_name"]
        if not tag.startswith("observatory-v"):
            continue
        version = tag[len("observatory-v"):]
        if version not in history or version in found or release["draft"] or release["prerelease"]:
            raise ValueError(f"Review unrecorded or unpublished release: {tag}")
        name = release_name(version)
        expected = {name: history[version], name+".sha256": sha256(checksum(name, history[version])).hexdigest()}
        assets = {a["name"]: a.get("digest") for a in release["assets"] if a["state"] == "uploaded"}
        if any(assets.get(n) != "sha256:"+h for n, h in expected.items()):
            raise ValueError(f"Missing or changed rollback artifact: {tag}")
        found.add(version)
    if found != set(history):
        raise ValueError("Published release missing from GitHub")


def check_evidence(record, previous, info, digest):
    expected = dict(previous=previous, version=info["version"], sha256=digest,
                    certificate_sha256=info["certificate_sha256"])
    if (any(record.get(k) != value for k, value in expected.items()) or
            any(record.get(k) is not True for k in ("clean_install", "in_place_upgrade", "preferences_retained"))):
        raise ValueError("Require clean install and in-place upgrade evidence for this exact APK")


def verify_candidate(evidence):
    """Read-only pre-publication gate. No ADB, signing access, tag or upload."""
    resources = Path("../../observatory/android")
    info = json.loads((resources / "release.json").read_bytes())
    history = release_history(resources, info, candidate=True)
    apk = Path("build") / release_name(info["version"])
    digest = sha256(apk.read_bytes()).hexdigest()
    if apk.with_suffix(".apk.sha256").read_bytes() != checksum(apk.name, digest):
        raise ValueError("Release checksum mismatch")
    check_evidence(json.loads(evidence.read_bytes()), max(history, key=version_code), info, digest)
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not sdk:
        raise ValueError("Set ANDROID_HOME to the Android SDK directory")
    tools = Path(sdk) / "build-tools/35.0.0"
    if "JAVA_HOME" in os.environ:
        os.environ["PATH"] = str(Path(os.environ["JAVA_HOME"]) / "bin") + os.pathsep + os.environ["PATH"]
    verify_release(tools, apk, info)
    run(tools / "zipalign", "-c", "-P", "16", "4", apk)
    pages = json.loads(subprocess.check_output(["gh", "api", "--paginate", "--slurp",
                                               "repos/flynncomm-llc/fcmcpux/releases"]))
    check_published(history, [release for page in pages for release in page])
    print(f"Verified {apk.name}, {digest}, upgrade record and {len(history)} rollback releases")


def release_manifest(resources, stage, info):
    android = "{http://schemas.android.com/apk/res/android}"
    manifest = ET.parse(resources / "AndroidManifest.xml")
    root = manifest.getroot()
    activity = root.find("application/activity")
    activity.set(android + "name", root.get("package") + ".ObservatoryActivity")
    activity.set(android + "configChanges", "orientation|screenSize|screenLayout|smallestScreenSize|density")
    app = root.find("application")
    app.set(android + "icon", "@mipmap/observatory")
    app.set(android + "roundIcon", "@mipmap/observatory")
    app.set(android + "fullBackupContent", "false")
    app.set(android + "dataExtractionRules", "@xml/extraction_rules")
    app.set(android + "usesCleartextTraffic", "false")
    root.set("package", info["package"])
    root.set(android + "versionCode", str(version_code(info["version"])))
    root.set(android + "versionName", info["version"])
    path = stage / "AndroidManifest.xml"
    ET.register_namespace("android", android[1:-1])
    manifest.write(path, encoding="utf-8", xml_declaration=True)
    return path


def sign_release(tools, stage, apk, info):
    # The login Keychain holds the password; neither it nor the key is
    # copied into a build tree, a command line or the distributable.
    alias = "observatory"
    custom = os.environ.get("OBSERVATORY_KEYSTORE")
    key = Path(custom) if custom else Path.home() / "Library/Application Support/Observatory/Signing/observatory.p12"
    key = key.expanduser().resolve(strict=True)
    if not key.is_file() or key.stat().st_mode & 0o077 or Path(__file__).resolve().parents[3] in key.parents:
        raise ValueError("Keep the private release key outside the project with mode 0600")
    if custom:
        if not sys.stdin.isatty():
            raise ValueError("Use an interactive terminal for the release keystore password")
        password = getpass.getpass("Observatory signing password: ").encode() + b"\n"
    else:
        password = subprocess.check_output(["/usr/bin/security", "find-generic-password",
                                            "-s", info["package"] + ".release", "-a", alias, "-w"])
    cert = subprocess.check_output(["keytool", "-exportcert", "-alias", alias, "-keystore", key,
                                    "-storepass:file", "/dev/stdin"], input=password)
    if sha256(cert).hexdigest() != info["certificate_sha256"]:
        raise ValueError("Release certificate mismatch")
    subprocess.run([tools / "apksigner", "sign", "--ks", key, "--ks-key-alias", alias,
                    "--ks-pass", "stdin", "--v4-signing-enabled", "false", "--out", stage / apk.name,
                    stage / "aligned.apk"], input=password, check=True)
    verify_release(tools, stage / apk.name, info)


def verify_release(tools, apk, info):
    signed = subprocess.check_output([tools / "apksigner", "verify", "--print-certs", apk], text=True)
    if re.findall(r"certificate SHA-256 digest: (\w+)", signed) != [info["certificate_sha256"]]:
        raise ValueError("Unexpected APK signer")
    verify_layout(tools, apk, info)


def verify_layout(tools, apk, info):
    metadata = subprocess.check_output([tools / "aapt2", "dump", "badging", apk], text=True)
    identity = (f"package: name='{info['package']}' versionCode='{version_code(info['version'])}' "
                f"versionName='{info['version']}'")
    permissions = [line for line in metadata.splitlines() if line.startswith("uses-permission")]
    if (not metadata.startswith(identity) or "application-debuggable" in metadata or
            permissions != ["uses-permission: name='android.permission.INTERNET'"] or
            "minSdkVersion:'26'" not in metadata or "native-code: 'arm64-v8a'" not in metadata or
            "launchable-activity: name='com.flynncomm.fcmcpux.observatory.ObservatoryActivity'" not in metadata):
        raise ValueError("Unexpected release metadata")
    # zipalign checks the offset in the archive. Each ELF LOAD segment also
    # needs 16 KiB alignment for devices using larger memory pages.
    with zipfile.ZipFile(apk) as archive:
        if archive.testzip() is not None:
            raise ValueError("Damaged APK")
        lib = archive.read("lib/arm64-v8a/libfcmcpux.so")
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", lib)
    if not header[0].startswith(b"\x7fELF\x02\x01") or header[2] != 183:
        raise ValueError("Expected a little-endian ARM64 library")
    for i in range(header[10]):
        kind, _, offset, addr, _, _, _, alignment = struct.unpack_from("<IIQQQQQQ", lib,
                                                                       header[5] + i*header[9])
        if kind == 1 and (alignment < 16384 or (addr - offset) % 16384):
            raise ValueError("Native library requires 16 KiB alignment")


def build(version=None, checksum=None, *, application=None, double_size=False, cpu_only=False,
          release=False, recovery=False, check_only=False):
    if (recovery or check_only) and (not release or (recovery and check_only)):
        raise ValueError("Expected one release verification mode")
    if release and (version or application or cpu_only or double_size):
        raise ValueError("Release is only available for the bundled Observatory")
    if release:
        application = Path("../../observatory/app.c")
        double_size = True
        resources = application.parent / "android"
        info = json.loads((resources / "release.json").read_bytes())
        release_history(resources, info, candidate=not (recovery or check_only))
        if recovery:
            restored = os.environ.get("OBSERVATORY_KEYSTORE")
            primary = Path.home() / "Library/Application Support/Observatory/Signing/observatory.p12"
            if not restored or (primary.exists() and primary.samefile(Path(restored).expanduser())):
                raise ValueError("Select a separately restored keystore with OBSERVATORY_KEYSTORE")
        elif not check_only:
            dest = Path("build") / release_name(info["version"])
            if any(os.path.lexists(p) for p in (dest, dest.with_suffix(".apk.sha256"))):
                raise ValueError(f"Preserve the existing release and checksum at {dest}")
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not sdk:
        sys.exit("Set ANDROID_HOME to the Android SDK directory; see the display guide.")
    tools = Path(sdk) / "build-tools/35.0.0"
    jar = Path(sdk) / "platforms/android-35/android.jar"
    ndk = Path(os.environ.get("ANDROID_NDK_HOME", Path(sdk) / "ndk/28.2.13676358"))
    host = {"Darwin": "darwin-x86_64", "Linux": "linux-x86_64"}.get(platform.system())
    if not host:
        sys.exit("Use the macOS or Linux Android NDK.")
    cc = ndk / "toolchains/llvm/prebuilt" / host / "bin/aarch64-linux-android26-clang"
    if "JAVA_HOME" in os.environ:
        os.environ["PATH"] = str(Path(os.environ["JAVA_HOME"]) / "bin") + os.pathsep + os.environ["PATH"]
    for tool in (cc, jar, tools / "aapt2", tools / "d8", tools / "zipalign", tools / "apksigner"):
        if not tool.is_file():
            sys.exit(f"Missing {tool}. See the display guide for SDK packages.")

    out = Path("build")
    out.mkdir(exist_ok=True)
    key = out / "debug.p12"
    apk = out / ("Showcase.apk" if version else "FCMCPUx.apk")
    resources = Path(".")
    sources = ["native.c", "panel.c", "../../../src/display.c"]
    java = ["DisplayActivity.java", "DisplayLink.java"]
    if application:
        sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/studio"))
        import project
        apk = out / "Observatory.apk"
        scene = Path("../../observatory")
        resources = scene / "android"
        # Region file names are embedded in the native code. Remap the
        # editor's local directory, including when building an external app.
        application = application.resolve(strict=True)
        config = project.load(application)
        sources = ["-O3", "-flto", f"-fmacro-prefix-map={application.parent}=app",
                   *config.flags(), "-I", scene, resources / "native.c", application, *config.sources,
                   "../../../src/canvas.c", "../../../src/stage.c", "../../../src/display.c"]
        if release:
            apk = out / release_name(info["version"])
            sources += ["-UFCM_APP_USB_BUTTON", "-DFCM_APP_USB_BUTTON=0",
                        f'-DOBSERVATORY_RELEASE="{info["version"]}"',
                        "-DFCM_CANVAS_LOGICAL_WIDTH=1200", "-DFCM_CANVAS_LOGICAL_HEIGHT=540",
                        "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"]
        elif double_size:
            # Other scenes can write raw pixels assuming Studio's fixed stride.
            if application != (scene / "app.c").resolve():
                raise ValueError("2x rendering requires the bundled Observatory scene")
            sources.insert(0, "-DFCM_CANVAS_2X")
        java = [resources / name for name in
                ("ObservatoryActivity.java", "YouTubeDialog.java", "WeatherFeeds.java", "Callisto.java",
                 "MissionFeeds.java", "LaunchSchedule.java",
                 "Contacts.java", "FrameClock.java", "Viewport.java", "Places.java")]
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp)
        lib = stage / "libfcmcpux.so"
        extra = []
        if version:
            root, obj = physics([cc], stage, version, checksum)
            extra = ["-DFCM_SHOWCASE", "-I", root / "include", "physics.c", "monitor.c", *obj]
        if application and double_size and not cpu_only:
            globe_shaders(stage, ndk / "shader-tools" / host, resources / "globe.comp")
            extra = ["-DFCM_GLOBE_VULKAN", "-I", stage, resources / "globe.c", "-lvulkan", "-llog"]
        run(cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
            "-fvisibility=hidden", "-Wl,-z,defs,-z,max-page-size=16384", "-Wl,-s",
            "-I../../../include", "-I..", *sources,
            *extra, "-landroid", "-lm", "-o", lib)
        run(tools / "aapt2", "compile", "--dir", resources / "res", "-o", stage / "resources.zip")
        manifest = release_manifest(resources, stage, info) if release else resources / "AndroidManifest.xml"
        run(tools / "aapt2", "link", "-I", jar, "--manifest", manifest,
            "--java", stage, "-o", stage / "base.apk", stage / "resources.zip")
        classes = stage / "classes"
        classes.mkdir()
        boot = str(jar) + os.pathsep + str(tools / "core-lambda-stubs.jar")
        run("javac", "-encoding", "UTF-8", "-source", "8", "-target", "8", "-bootclasspath",
            boot, "-d", classes, *java, *stage.rglob("R.java"))
        run(tools / "d8", "--min-api", "26", "--lib", jar, "--output", stage,
            *sorted(classes.rglob("*.class")))
        with zipfile.ZipFile(stage / "base.apk", "a") as package:
            # The portable tarball sets file times to 1970, before ZIP's epoch.
            for name, path in (("classes.dex", stage / "classes.dex"),
                               ("lib/arm64-v8a/" + lib.name, lib),
                               ("assets/LICENSE", Path("../../../LICENSE"))):
                package.writestr(zipfile.ZipInfo(name), path.read_bytes())
            if version:
                package.writestr(zipfile.ZipInfo("assets/Box2D.LICENSE"), (root / "LICENSE").read_bytes())
            if application:
                for source, credits in (("catalog.c", "SKY.md"), ("gazetteer.c", "PLACES.md"),
                                        ("orbit.c", "ORBIT.md"), ("solar_radio.c", "RADIO.md"),
                                        ("missions.c", "MISSIONS.md")):
                    if application.with_name(source) in config.sources:
                        # Use the project's credits, including in copied examples.
                        notice = application.with_name(credits)
                        if notice.is_file() or application.parent == scene.resolve():
                            package.writestr(zipfile.ZipInfo("assets/" + credits), notice.read_bytes())
        run(tools / "zipalign", "-P", "16", "4", stage / "base.apk", stage / "aligned.apk")
        if check_only:
            verify_layout(tools, stage / "aligned.apk", info)
            run(tools / "zipalign", "-c", "-P", "16", "4", stage / "aligned.apk")
            print("PASS: unsigned Observatory release, manifest, ABI and 16 KiB alignment")
            return
        if release:
            sign_release(tools, stage, apk, info)
        elif not key.exists():
            # Local test identity only. Reuse it for subsequent test updates.
            run("keytool", "-genkeypair", "-keystore", stage / "debug.p12", "-storetype", "PKCS12",
                "-storepass", "android", "-alias", "local", "-keyalg", "RSA", "-keysize", "2048",
                "-validity", "3650", "-dname", "CN=FCMCPUx local test")
            (stage / "debug.p12").chmod(0o600)
            # Parallel first builds of both variants must use the same key.
            try:
                os.link(stage / "debug.p12", key)
            except FileExistsError:
                pass
        if not release:
            run(tools / "apksigner", "sign", "--ks", key, "--ks-pass", "pass:android",
                "--v4-signing-enabled", "false", "--out", stage / apk.name, stage / "aligned.apk")
            run(tools / "apksigner", "verify", stage / apk.name)
        run(tools / "zipalign", "-c", "-P", "16", "4", stage / apk.name)
        if recovery:
            print("Restored key signed and verified a temporary APK. No release files published.")
            return
        if release:
            digest = publish_pair(stage / apk.name, apk)
        else:
            (stage / apk.name).replace(apk)
    if release:
        print(f"Verified Observatory {info['version']}: {apk.resolve()}\nSHA-256: {digest}")
    else:
        print("Verified ARM64 test APK:", apk)


if __name__ == "__main__":
    try:
        if len(sys.argv) == 1:
            build()
        elif sys.argv[1:] in (["release"], ["release", "--verify-recovery"]):
            build(release=True, recovery=len(sys.argv)==3)
        elif sys.argv[1:] == ["check-release"]:
            build(release=True, check_only=True)
        elif len(sys.argv)==3 and sys.argv[1]=="verify-release":
            verify_candidate(Path(sys.argv[2]))
        elif len(sys.argv) in (2, 3) and sys.argv[1] in ("observatory", "observatory-2x", "observatory-2x-cpu"):
            build(application=Path(sys.argv[2] if len(sys.argv) == 3 else "../../observatory/app.c"),
                  double_size=sys.argv[1] != "observatory", cpu_only=sys.argv[1] == "observatory-2x-cpu")
        elif len(sys.argv) == 4 and sys.argv[1] in ("showcase", "check-physics"):
            action = check_physics if sys.argv[1] == "check-physics" else build
            action(*sys.argv[2:])
        else:
            sys.exit("Use make apk, make observatory, make showcase or make check-physics.")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
