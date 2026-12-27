"""Build and locally sign the ARM64 sample using the installed Android tools."""
import os
from hashlib import sha256
import io
from pathlib import Path
import platform
import struct
import subprocess
import sys
import tarfile
import tempfile
from urllib.request import urlopen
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
    subprocess.run([cc, "-std=gnu17", "-O2", "-DNDEBUG", "-ffp-contract=off", "-fPIC",
                    "-fvisibility=hidden", "-I", root.resolve() / "include", "-I", root.resolve() / "src",
                    "-c", *(src.resolve() for src in sources)], cwd=stage, check=True)
    return root, sorted(stage.glob("*.o"))


def check_physics(version, checksum):
    Path("build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir="build") as tmp:
        stage = Path(tmp)
        cc = os.environ.get("CC", "cc")
        root, lib = physics(cc, stage, version, checksum)
        run(cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", root / "include",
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


def build(version=None, checksum=None, *, application=None, double_size=False, cpu_only=False):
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
        if double_size:
            # Other scenes can write raw pixels assuming Studio's fixed stride.
            if application != (scene / "app.c").resolve():
                raise ValueError("2x rendering requires the bundled Observatory scene")
            sources.insert(0, "-DFCM_CANVAS_2X")
        java = [resources / name for name in
                ("ObservatoryActivity.java", "WeatherFeeds.java", "Callisto.java", "MissionFeeds.java",
                 "Contacts.java", "FrameClock.java", "Places.java")]
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp)
        lib = stage / "libfcmcpux.so"
        extra = []
        if version:
            root, obj = physics(cc, stage, version, checksum)
            extra = ["-DFCM_SHOWCASE", "-I", root / "include", "physics.c", "monitor.c", *obj]
        if application and double_size and not cpu_only:
            globe_shaders(stage, ndk / "shader-tools" / host, resources / "globe.comp")
            extra = ["-DFCM_GLOBE_VULKAN", "-I", stage, resources / "globe.c", "-lvulkan", "-llog"]
        run(cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
            "-fvisibility=hidden", "-Wl,-z,defs,-z,max-page-size=16384", "-Wl,-s",
            "-I../../../include", "-I..", *sources,
            *extra, "-landroid", "-lm", "-o", lib)
        run(tools / "aapt2", "compile", "--dir", resources / "res", "-o", stage / "resources.zip")
        run(tools / "aapt2", "link", "-I", jar, "--manifest", resources / "AndroidManifest.xml",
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
        # Local test identity only. Reuse it so subsequent builds can update this install.
        if not key.exists():
            run("keytool", "-genkeypair", "-keystore", stage / "debug.p12", "-storetype", "PKCS12",
                "-storepass", "android", "-alias", "local", "-keyalg", "RSA", "-keysize", "2048",
                "-validity", "3650", "-dname", "CN=FCMCPUx local test")
            (stage / "debug.p12").chmod(0o600)
            # Parallel first builds of both variants must use the same key.
            try:
                os.link(stage / "debug.p12", key)
            except FileExistsError:
                pass
        run(tools / "apksigner", "sign", "--ks", key, "--ks-pass", "pass:android",
            "--v4-signing-enabled", "false", "--out", stage / apk.name, stage / "aligned.apk")
        run(tools / "apksigner", "verify", stage / apk.name)
        run(tools / "zipalign", "-c", "-P", "16", "4", stage / apk.name)
        (stage / apk.name).replace(apk)
    print("Verified ARM64 test APK:", apk)


if __name__ == "__main__":
    try:
        if len(sys.argv) == 1:
            build()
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
