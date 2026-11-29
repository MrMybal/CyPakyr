#!/usr/bin/env python3
"""On-device test of AndroidApkMount: builds a Java-free NativeActivity APK, installs it, runs it, reads the result.

    python scripts/android_apk_test.py                  # first adb device, arm64-v8a
    python scripts/android_apk_test.py --serial XYZ --keep

Steps (no Gradle, nothing downloaded):
  1. host cypakyr_cli (Release) packs the test .cypak;
  2. NDK build of libcypakyr_apktest.so (tests/android/ApkMountTest.cpp);
  3. aapt2 link (assets, .cypak stored uncompressed) + .so + zipalign + apksigner (debug keystore);
  4. adb install, am start, wait for "RESULT" in logcat (tag CyPakyrApkTest), adb uninstall.
"""

import argparse
import os
import shutil
import subprocess
import sys
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build as builder  # noqa: E402
import build_android  # noqa: E402

ROOT = builder.ROOT
PACKAGE = "com.cyngine.cypakyr.apktest"
TAG = "CyPakyrApkTest"


def sdk_root() -> Path:
    for var in ("ANDROID_SDK_ROOT", "ANDROID_HOME"):
        if os.environ.get(var):
            return Path(os.environ[var])
    if os.name == "nt":
        return Path(os.environ.get("LOCALAPPDATA", "")) / "Android" / "Sdk"
    return Path.home() / "Android" / "Sdk"


def latest(dir_: Path, prefix: str = "") -> Path:
    items = sorted((p for p in dir_.iterdir() if p.name.startswith(prefix)),
                   key=lambda p: [int(x) if x.isdigit() else 0 for x in p.name.replace("android-", "").split(".")])
    if not items:
        raise RuntimeError(f"nothing found in {dir_}")
    return items[-1]


def pattern(size: int, mul: int, add: int) -> bytes:
    return bytes(((i * mul + add) & 0xFF) for i in range(size))


def run(cmd, env=None, check=True, capture=False):
    print(f"[apk-test] $ {' '.join(str(c) for c in cmd)}", flush=True)
    return subprocess.run([str(c) for c in cmd], env=env, check=check, capture_output=capture, text=capture)


def write(path: Path, data) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description="Run the AndroidApkMount test on a device")
    parser.add_argument("--serial", default=None)
    parser.add_argument("--abi", default="arm64-v8a")
    parser.add_argument("--keep", action="store_true", help="leave the APK installed")
    parser.add_argument("--timeout", type=int, default=90)
    args = parser.parse_args()

    env = builder.msvc_environment() if os.name == "nt" else dict(os.environ)
    cmake = builder.find_tool("cmake")
    ninja = builder.find_tool("ninja")
    work = ROOT / "build" / "apk-test"
    shutil.rmtree(work / "assets", ignore_errors=True)
    shutil.rmtree(work / "pakdir", ignore_errors=True)

    # 1. Host CLI.
    host = work / "host"
    run([cmake, "-S", ROOT, "-B", host, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}", "-DCMAKE_BUILD_TYPE=Release",
         "-DCYPAKYR_BUILD_CLI=ON"], env)
    run([cmake, "--build", host, "--target", "cypakyr_cli"], env)
    cli = host / ("cypakyr_cli.exe" if os.name == "nt" else "cypakyr_cli")

    # 2. Native library.
    ndk = build_android.find_ndk()
    native = work / f"android-{args.abi}"
    run([cmake, "-S", ROOT, "-B", native, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}",
         f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
         f"-DANDROID_ABI={args.abi}", "-DANDROID_PLATFORM=android-26", "-DCMAKE_BUILD_TYPE=Release",
         "-DCYPAKYR_WARNINGS_AS_ERRORS=ON", "-DCYPAKYR_BUILD_ANDROID_APK_TEST=ON"], env)
    run([cmake, "--build", native, "--target", "cypakyr_apktest"], env)
    so = native / "libcypakyr_apktest.so"

    # 3. Assets (contents must match tests/android/ApkMountTest.cpp).
    assets = work / "assets" / "cypakyr"
    write(assets / "hello.txt", "hello from apk")
    write(assets / "sub" / "data.bin", pattern(70000, 31, 7))
    write(assets / "compressible.txt", "cypakyr compressible line\n" * 2000)
    write(assets / "override" / "meshes" / "ship.bin", "ship overridden by apk asset")
    pakdir = work / "pakdir"
    write(pakdir / "meshes" / "ship.bin", "ship from pak")
    write(pakdir / "big.bin", pattern(100000, 13, 5))
    run([cli, "pack", pakdir, assets / "base.cypak"], env)

    # 4. Package.
    sdk = sdk_root()
    tools = latest(sdk / "build-tools")
    platform = latest(sdk / "platforms", "android-")
    exe = ".exe" if os.name == "nt" else ""
    bat = ".bat" if os.name == "nt" else ""
    unsigned = work / "unsigned.apk"
    aligned = work / "aligned.apk"
    signed = work / "CyPakyrApkTest.apk"
    run([tools / f"aapt2{exe}", "link", "-o", unsigned, "--manifest", ROOT / "tests" / "android" / "AndroidManifest.xml",
         "-I", platform / "android.jar", "-A", work / "assets", "--min-sdk-version", "26", "--target-sdk-version", "34",
         "-0", "cypak", "--debug-mode"], env)
    # Rewrite the archive (no append mode: keeps local and central headers consistent for zipalign/apksigner).
    with_lib = work / "with-lib.apk"
    with zipfile.ZipFile(unsigned) as src, zipfile.ZipFile(with_lib, "w") as dst:
        for item in src.infolist():
            dst.writestr(item, src.read(item.filename), compress_type=item.compress_type)
        dst.write(so, f"lib/{args.abi}/libcypakyr_apktest.so", compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(with_lib) as check:
        pak = check.getinfo("assets/cypakyr/base.cypak")
        if pak.compress_type != zipfile.ZIP_STORED:
            raise RuntimeError("base.cypak must be stored uncompressed in the APK")
    unsigned = with_lib
    run([tools / f"zipalign{exe}", "-f", "-P", "16", "4", unsigned, aligned], env)
    keystore = Path.home() / ".android" / "debug.keystore"
    sign_env = dict(env)
    jbr = Path(r"C:\Program Files\Android\Android Studio\jbr")
    if os.name == "nt" and jbr.is_dir():
        sign_env["JAVA_HOME"] = str(jbr)
        sign_env["PATH"] = str(jbr / "bin") + os.pathsep + sign_env.get("PATH", "")
    # Standard, publicly documented Android debug keystore credentials.
    run([tools / f"apksigner{bat}", "sign", "--ks", keystore, "--ks-pass", "pass:android", "--ks-key-alias",
         "androiddebugkey", "--key-pass", "pass:android", "--out", signed, aligned], sign_env)

    # 5. Run on the device.
    adb = ["adb"] + (["-s", args.serial] if args.serial else [])
    run(adb + ["install", "-r", "-t", signed])
    try:
        run(adb + ["logcat", "-c"])
        run(adb + ["shell", "am", "start", "-W", "-n", f"{PACKAGE}/android.app.NativeActivity"])
        deadline = time.time() + args.timeout
        lines = []
        while time.time() < deadline:
            out = run(adb + ["logcat", "-d", "-s", f"{TAG}:*"], capture=True).stdout
            lines = [l for l in out.splitlines() if TAG in l]
            if any("RESULT" in l for l in lines):
                break
            time.sleep(1)
        for line in lines:
            print("  " + line.strip())
        result = next((l for l in lines if "RESULT" in l), None)
        if result is None:
            print("[apk-test] no RESULT line: the activity did not run (is the device awake?)")
            return 2
        return 0 if "failed=0" in result else 1
    finally:
        if not args.keep:
            run(adb + ["uninstall", PACKAGE], check=False)


if __name__ == "__main__":
    sys.exit(main())
