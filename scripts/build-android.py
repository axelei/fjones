#!/usr/bin/env python3
"""Builds the Android app: dist/fjones-<version>-android.apk.

    python scripts/build-android.py [--abi arm64-v8a ...] [--install] [--aab]

--aab also makes dist/fjones-<version>-android.aab, the App Bundle that Google
Play takes. It needs bundletool (the jar at $FJ_BUNDLETOOL, or the newest one
in ~/fj-toolchains/bundletool).

No Gradle: the game is native code (CMake and the NDK), SDL's Java side is
compiled with javac and d8, and the package is put together with the SDK's
aapt2, zipalign and apksigner.

Needs the Android SDK (platform and build-tools), the NDK, a JDK (8 or
later), CMake and Ninja. They are found from ANDROID_HOME, ANDROID_NDK_HOME
and JAVA_HOME, or in the usual places.

Both are signed with a debug key made on the first run (build/android/
debug.keystore). A release key can be given with FJ_KEYSTORE,
FJ_KEYSTORE_PASS and FJ_KEY_ALIAS: Google Play refuses the debug key, so a
bundle made without one is named "-debugkey" and is only good for trying
locally. The version code Play wants higher at every upload is made from the
project's version (FJ_VERSION_CODE sets another). $FJ_VERSION is the version shown (see
CMakeLists.txt); $FJ_SDL3_SRC points at an SDL3 source tree to build with
instead of downloading one.
"""

import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "android"
DIST = Path(os.environ.get("FJ_DIST") or ROOT / "dist")
ALL_ABIS = ["arm64-v8a", "armeabi-v7a", "x86_64"]
MIN_SDK, TARGET_SDK = 21, 36 # (Play wants new apps to target API 36)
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


def find_bundletool():
    jar = os.environ.get("FJ_BUNDLETOOL")
    if jar:
        return Path(jar)
    found = newest((Path.home() / "fj-toolchains" / "bundletool").glob("*.jar"))
    if not found:
        fail("--aab needs bundletool: set FJ_BUNDLETOOL to its jar "
             "(https://github.com/google/bundletool/releases)")
    return found


def make_bundle(aapt2, bundletool, java, link_args, files, apk_extra, out):
    """The App Bundle: one module, "base", with its resources in the protocol buffer form."""
    proto = OUT / "proto.apk"
    run([aapt2, "link", "--proto-format", "-o", proto] + link_args)
    module = OUT / "base.zip"
    with zipfile.ZipFile(proto) as src, zipfile.ZipFile(module, "w", zipfile.ZIP_DEFLATED) as z:
        for name in src.namelist():
            to = "manifest/AndroidManifest.xml" if name == "AndroidManifest.xml" else name
            z.writestr(to, src.read(name))
        for path, name in files:
            z.write(path, "dex/" + name if name.endswith(".dex") else name)
    config = OUT / "BundleConfig.json"
    config.write_text(json.dumps({
        "compression": {"uncompressedGlob": apk_extra},
        "optimizations": {"uncompressNativeLibraries": {"enabled": True, "alignment": "PAGE_ALIGNMENT_16K"}},
    }))
    out.unlink(missing_ok=True)
    run([java, "-jar", bundletool, "build-bundle", f"--modules={module}", f"--config={config}", f"--output={out}"])
    run([java, "-jar", bundletool, "validate", f"--bundle={out}"], stdout=subprocess.DEVNULL)


def build_native(ndk, abi, sdl_src):
    build = OUT / abi
    args = ["cmake", "-S", ROOT, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
            f"-DANDROID_ABI={abi}", f"-DANDROID_PLATFORM=android-{MIN_SDK}",
            "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"] # libraries that load with 16 KB memory pages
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
    ap.add_argument("--aab", action="store_true", help="also make the App Bundle for Google Play")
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
    if opts.aab: # (before the long part)
        bundletool, jarsigner = find_bundletool(), find_tool("jarsigner")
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
    notices = {"LICENSE.txt": ROOT / "LICENSE", "CREDITS.txt": ROOT / "CREDITS.txt",
               "TIMGM6MB-LICENSE.txt": ROOT / "soundfont" / "COPYING.GPL2.txt"}
    for name, source in notices.items():
        shutil.copyfile(source, assets / name)
    res_zip, base_apk = OUT / "res.zip", OUT / "base.apk"
    run([bt / f"aapt2{EXE}", "compile", "--dir", ROOT / "android" / "res", "-o", res_zip])
    # The version code, which only has to go up: 0.4.0 is 400 (CMakeLists.txt has the version).
    major, minor, patch = (int(n) for n in re.search(
        r"project\(fjones VERSION (\d+)\.(\d+)\.(\d+)", (ROOT / "CMakeLists.txt").read_text()).groups())
    code = int(os.environ.get("FJ_VERSION_CODE") or major * 10000 + minor * 100 + patch)
    link_args = ["-I", android_jar, "--manifest", ROOT / "android" / "AndroidManifest.xml",
                 "--min-sdk-version", str(MIN_SDK), "--target-sdk-version", str(TARGET_SDK),
                 "--version-code", str(code), "--version-name", version,
                 "-A", assets, "-0", ".PAK", "-0", ".SF2", res_zip]
    run([bt / f"aapt2{EXE}", "link", "-o", base_apk] + link_args)

    # Add the code and the libraries (stored, not compressed, to be aligned).
    unaligned = OUT / "unaligned.apk"
    shutil.copyfile(base_apk, unaligned)
    strip = next((ndk / "toolchains" / "llvm" / "prebuilt").glob(f"*/bin/llvm-strip{EXE}"), None)
    files = [(dex / "classes.dex", "classes.dex")] # (path, name in the package)
    with zipfile.ZipFile(unaligned, "a", zipfile.ZIP_DEFLATED) as z:
        z.write(dex / "classes.dex", "classes.dex")
        for abi, (build, main_so, sdl_so) in built.items():
            for so in (main_so, sdl_so):
                small = OUT / f"strip-{abi}-{so.name}"
                shutil.copyfile(so, small)
                if strip:
                    subprocess.run([str(strip), "--strip-unneeded", str(small)], check=False)
                z.write(small, f"lib/{abi}/{so.name}", zipfile.ZIP_STORED)
                files.append((small, f"lib/{abi}/{so.name}"))

    aligned = OUT / "aligned.apk"
    aligned.unlink(missing_ok=True)
    run([bt / f"zipalign{EXE}", "-P", "16", "-f", "4", unaligned, aligned]) # (libraries on 16 KB)

    ks = os.environ.get("FJ_KEYSTORE")
    release_key = bool(ks)
    # (through the environment: the commands are printed)
    os.environ["FJ_KEYSTORE_PASS"] = os.environ.get("FJ_KEYSTORE_PASS") or "android"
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
         "env:FJ_KEYSTORE_PASS", "--ks-key-alias", alias, "--out", apk, aligned])
    print(f"\n{apk} ({apk.stat().st_size // 1024} KB)")

    if opts.aab:
        aab = DIST / f"fjones-{version}-android{'' if release_key else '-debugkey'}.aab"
        make_bundle(bt / f"aapt2{EXE}", bundletool, java, link_args, files,
                    ["assets/DATA.PAK", "assets/TIMGM6MB.SF2"], aab)
        run([jarsigner, "-keystore", ks, "-storepass:env", "FJ_KEYSTORE_PASS", "-sigalg", "SHA256withRSA",
             "-digestalg", "SHA-256", aab, alias], stdout=subprocess.DEVNULL)
        print(f"\n{aab} ({aab.stat().st_size // 1024} KB)")

    if opts.install:
        adb = sdk / "platform-tools" / f"adb{EXE}"
        run([adb if adb.is_file() else "adb", "install", "-r", apk])


if __name__ == "__main__":
    main()
