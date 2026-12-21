#!/usr/bin/env python3
"""Builds the Android app: dist/fjones-<version>-android.apk.

    python scripts/build-android.py [--abi arm64-v8a ...] [--install]

No Gradle: the game is native code (CMake and the NDK), SDL's Java side is
compiled with javac and d8, and the package is put together with the SDK's
aapt2, zipalign and apksigner.

Needs the Android SDK (platform and build-tools), the NDK, a JDK (8 or
later), CMake and Ninja. They are found from ANDROID_HOME, ANDROID_NDK_HOME
and JAVA_HOME, or in the usual places.

The APK is signed with a debug key made on the first run (build/android/
debug.keystore). A release key can be given with FJ_KEYSTORE,
FJ_KEYSTORE_PASS and FJ_KEY_ALIAS. $FJ_VERSION is the version shown (see
CMakeLists.txt); $FJ_SDL3_SRC points at an SDL3 source tree to build with
instead of downloading one.
"""

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "android"
DIST = ROOT / "dist"
ALL_ABIS = ["arm64-v8a", "armeabi-v7a", "x86_64"]
MIN_SDK, TARGET_SDK = 21, 34
EXE = ".exe" if os.name == "nt" else ""


def fail(msg):
    sys.exit(f"build-android: {msg}")


def run(args, **kw):
    print("+", " ".join(str(a) for a in args), flush=True)
    r = subprocess.run([str(a) for a in args], **kw)
    if r.returncode:
        fail(f"command failed ({r.returncode})")


def newest(paths):
    def key(p):
        return [int(n) for n in re.findall(r"\d+", p.name)]
    paths = sorted(paths, key=key)
    return paths[-1] if paths else None


def find_sdk():
    for var in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        if os.environ.get(var):
            return Path(os.environ[var])
    for guess in (Path(os.environ.get("LOCALAPPDATA", "")) / "Android" / "Sdk",
                  Path.home() / "Android" / "Sdk", Path.home() / "Library" / "Android" / "sdk"):
        if guess.is_dir():
            return guess
    fail("Android SDK not found: set ANDROID_HOME")


def find_ndk(sdk):
    if os.environ.get("ANDROID_NDK_HOME"):
        return Path(os.environ["ANDROID_NDK_HOME"])
    found = newest([p for p in (sdk / "ndk").glob("*") if p.is_dir()])
    if not found:
        fail("Android NDK not found: install it (Android Studio's SDK Manager, "
             "SDK Tools, NDK (Side by side)) or set ANDROID_NDK_HOME")
    return found


def find_tool(name):
    jh = os.environ.get("JAVA_HOME")
    for d in ([Path(jh) / "bin"] if jh else []) + [None]:
        p = shutil.which(name, path=str(d) if d else None)
        if p:
            return p
    fail(f"{name} not found: install a JDK or set JAVA_HOME")


def build_native(ndk, abi, sdl_src):
    build = OUT / abi
    args = ["cmake", "-S", ROOT, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
            f"-DANDROID_ABI={abi}", f"-DANDROID_PLATFORM=android-{MIN_SDK}"]
    if sdl_src:
        args.append(f"-DFETCHCONTENT_SOURCE_DIR_SDL3={sdl_src}")
    run(args)
    run(["cmake", "--build", build])
    main = build / "libmain.so"
    sdl = next(build.rglob("libSDL3.so"), None)
    if not main.is_file() or not sdl:
        fail(f"{abi}: libmain.so or libSDL3.so was not built")
    return build, main, sdl


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--abi", action="append", choices=ALL_ABIS, help="default: all three")
    ap.add_argument("--install", action="store_true", help="adb install the result")
    opts = ap.parse_args()
    abis = opts.abi or ALL_ABIS

    sdk = find_sdk()
    ndk = find_ndk(sdk)
    bt = newest([p for p in (sdk / "build-tools").glob("*") if p.is_dir()])
    plat = newest([p for p in (sdk / "platforms").glob("android-*") if (p / "android.jar").is_file()])
    if not bt or not plat:
        fail("the SDK needs a platform and build-tools")
    android_jar = plat / "android.jar"
    javac, java, keytool = find_tool("javac"), find_tool("java"), find_tool("keytool")
    version = os.environ.get("FJ_VERSION", "") or "dev"
    version = re.sub(r"^[vV](?=\d)", "", version)
    version = re.sub(r"[^A-Za-z0-9._+-]", "-", version)
    print(f"SDK {sdk}\nNDK {ndk.name}\nbuild-tools {bt.name}, {plat.name}, version {version}")

    OUT.mkdir(parents=True, exist_ok=True)
    sdl_src = os.environ.get("FJ_SDL3_SRC")
    built = {}
    for abi in abis:
        built[abi] = build_native(ndk, abi, sdl_src)

    first = built[abis[0]][0]
    sdl_tree = Path(sdl_src) if sdl_src else first / "_deps" / "sdl3-src"
    java_src = sdl_tree / "android-project" / "app" / "src" / "main" / "java"
    sources = glob.glob(str(java_src / "org" / "libsdl" / "app" / "*.java")) \
        + glob.glob(str(ROOT / "android" / "java" / "**" / "*.java"), recursive=True)
    if not sources:
        fail(f"SDL's Java files not found under {java_src}")

    # Java -> classes.dex
    classes, dex = OUT / "classes", OUT / "dex"
    for d in (classes, dex):
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
    run([javac, "-nowarn", "--release", "8", "-classpath", android_jar, "-d", classes] + sources,
        stderr=subprocess.DEVNULL)
    class_files = [str(p) for p in classes.rglob("*.class")]
    run([java, "-cp", bt / "lib" / "d8.jar", "com.android.tools.r8.D8", "--release",
         "--min-api", str(MIN_SDK), "--lib", android_jar, "--output", dex] + class_files)

    # Resources, manifest and the game's files.
    assets = OUT / "assets"
    assets.mkdir(exist_ok=True)
    shutil.copyfile(first / "DATA.PAK", assets / "DATA.PAK")
    shutil.copyfile(ROOT / "soundfont" / "TimGM6mb.sf2", assets / "TIMGM6MB.SF2")
    res_zip, base_apk = OUT / "res.zip", OUT / "base.apk"
    run([bt / f"aapt2{EXE}", "compile", "--dir", ROOT / "android" / "res", "-o", res_zip])
    # The version code, which only has to go up: 0.4.0 is 400 (CMakeLists.txt has the version).
    major, minor, patch = (int(n) for n in re.search(
        r"project\(fjones VERSION (\d+)\.(\d+)\.(\d+)", (ROOT / "CMakeLists.txt").read_text()).groups())
    code = int(os.environ.get("FJ_VERSION_CODE") or major * 10000 + minor * 100 + patch)
    run([bt / f"aapt2{EXE}", "link", "-o", base_apk, "-I", android_jar,
         "--manifest", ROOT / "android" / "AndroidManifest.xml",
         "--min-sdk-version", str(MIN_SDK), "--target-sdk-version", str(TARGET_SDK),
         "--version-code", str(code), "--version-name", version,
         "-A", assets, "-0", ".PAK", "-0", ".SF2", res_zip])

    # Add the code and the libraries (stored, not compressed, to be aligned).
    unaligned = OUT / "unaligned.apk"
    shutil.copyfile(base_apk, unaligned)
    strip = next((ndk / "toolchains" / "llvm" / "prebuilt").glob(f"*/bin/llvm-strip{EXE}"), None)
    with zipfile.ZipFile(unaligned, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(dex / "classes.dex", "classes.dex")
        for abi, (build, main_so, sdl_so) in built.items():
            for so in (main_so, sdl_so):
                small = OUT / f"strip-{abi}-{so.name}"
                shutil.copyfile(so, small)
                if strip:
                    subprocess.run([str(strip), "--strip-unneeded", str(small)], check=False)
                z.write(small, f"lib/{abi}/{so.name}", zipfile.ZIP_STORED)

    aligned = OUT / "aligned.apk"
    aligned.unlink(missing_ok=True)
    run([bt / f"zipalign{EXE}", "-p", "-f", "4", unaligned, aligned])

    ks = os.environ.get("FJ_KEYSTORE")
    ks_pass = os.environ.get("FJ_KEYSTORE_PASS") or "android"
    alias = os.environ.get("FJ_KEY_ALIAS") or "fjdebug"
    if not ks:
        ks = str(OUT / "debug.keystore")
        if not Path(ks).is_file():
            run([keytool, "-genkeypair", "-keystore", ks, "-storepass", "android",
                 "-keypass", "android", "-alias", "fjdebug", "-keyalg", "RSA", "-keysize", "2048",
                 "-validity", "10000", "-dname", "CN=Frankie Jones 3D debug"])
    DIST.mkdir(exist_ok=True)
    apk = DIST / f"fjones-{version}-android.apk"
    run([java, "-jar", bt / "lib" / "apksigner.jar", "sign", "--ks", ks, "--ks-pass",
         f"pass:{ks_pass}", "--ks-key-alias", alias, "--out", apk, aligned])
    print(f"\n{apk} ({apk.stat().st_size // 1024} KB)")

    if opts.install:
        adb = sdk / "platform-tools" / f"adb{EXE}"
        run([adb if adb.is_file() else "adb", "install", "-r", apk])


if __name__ == "__main__":
    main()
