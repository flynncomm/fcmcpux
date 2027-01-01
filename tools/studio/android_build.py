"""Shared Android toolchain, packaging and local test signing for ARM64 hosts."""
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import zipfile

import project

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ANDROID = HERE / "android"
APK = ROOT / "build/studio/Studio.apk"


def run(*args):
    subprocess.run(args, check=True)


class Toolchain:
    def __init__(self):
        sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
        if not sdk:
            sys.exit("Set ANDROID_HOME to the Android SDK directory.")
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
                sys.exit(f"Missing {tool}.")
        self.cc, self.tools, self.jar = cc, tools, jar
        self.shaders = ndk / "shader-tools" / host

    def package(self, stage, resources, sources, java, assets=(), manifest=None):
        """Produce an unsigned aligned APK. Signing policy belongs to the caller."""
        cc, tools, jar = self.cc, self.tools, self.jar
        lib = stage / "libfcmcpux.so"
        run(cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
            "-fvisibility=hidden", "-Wl,-z,defs,-z,max-page-size=16384", "-Wl,-s",
            "-I", ROOT / "include", "-I", HERE, *sources, "-landroid", "-lm", "-o", lib)
        run(tools / "aapt2", "compile", "--dir", resources / "res", "-o", stage / "resources.zip")
        manifest = manifest or resources / "AndroidManifest.xml"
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
                               ("assets/LICENSE", ROOT / "LICENSE"), *assets):
                package.writestr(zipfile.ZipInfo(name), path.read_bytes())
        run(tools / "zipalign", "-P", "16", "4", stage / "base.apk", stage / "aligned.apk")

    def sign_test(self, stage, apk, key=None):
        """Generate only a local test identity. An explicit key must already exist."""
        tools = self.tools
        if key is None:
            key = apk.parent / "debug.p12"
        elif not key.is_file():
            raise ValueError(f"Missing test keystore: {key}")
        if not key.exists():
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
        run(tools / "apksigner", "sign", "--ks", key, "--ks-pass", "pass:android",
            "--v4-signing-enabled", "false", "--out", stage / apk.name, stage / "aligned.apk")
        run(tools / "apksigner", "verify", stage / apk.name)
        run(tools / "zipalign", "-c", "-P", "16", "4", stage / apk.name)
        (stage / apk.name).replace(apk)
        print("Verified ARM64 test APK:", apk)


def scene_sources(application, config):
    # Keep the editor's path out of source locations embedded by fcm_region.
    return ["-O3", "-flto", f"-fmacro-prefix-map={application.parent}=app",
            *config.flags(), application, *config.sources,
            ROOT / "src/canvas.c", ROOT / "src/stage.c", ROOT / "src/display.c"]


def build(application):
    config = project.load(application)
    if config.studio_adapter:
        raise ValueError("This scene needs a project-specific Android host. Use the project's build command.")
    sdk = Toolchain()
    APK.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=APK.parent) as tmp:
        stage = Path(tmp)
        sdk.package(stage, ANDROID, [ANDROID / "native.c", *scene_sources(application, config)],
                    [ANDROID / file for file in ("StudioActivity.java", "Contacts.java", "StudioLink.java")])
        sdk.sign_test(stage, APK)
