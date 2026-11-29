#!/usr/bin/env python3
"""Cross-compiles CyPakyr for Android with the local NDK (AndroidApkMount, inotify watcher, posix sources).

    python scripts/build_android.py                       # arm64-v8a, API 26, Release
    python scripts/build_android.py --abi x86_64 --api 30

The NDK is looked up in ANDROID_NDK_ROOT / ANDROID_NDK_HOME, then in <ANDROID_SDK_ROOT>/ndk/<latest>.
Running the produced test binaries requires a device (adb push to /data/local/tmp) and is not done here.
"""

import argparse
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build as builder  # noqa: E402

ROOT = builder.ROOT


def find_ndk() -> Path:
    for var in ("ANDROID_NDK_ROOT", "ANDROID_NDK_HOME"):
        if os.environ.get(var):
            return Path(os.environ[var])
    sdk_candidates = [os.environ.get("ANDROID_SDK_ROOT"), os.environ.get("ANDROID_HOME")]
    if os.name == "nt":
        sdk_candidates.append(str(Path(os.environ.get("LOCALAPPDATA", "")) / "Android" / "Sdk"))
    else:
        sdk_candidates.append(str(Path.home() / "Android" / "Sdk"))
    for sdk in filter(None, sdk_candidates):
        ndk_dir = Path(sdk) / "ndk"
        if ndk_dir.is_dir():
            versions = sorted((p for p in ndk_dir.iterdir() if (p / "build" / "cmake").is_dir()),
                              key=lambda p: [int(x) if x.isdigit() else 0 for x in p.name.split(".")])
            if versions:
                return versions[-1]
    raise RuntimeError("Android NDK not found (set ANDROID_NDK_ROOT)")


def main() -> int:
    parser = argparse.ArgumentParser(description="Build CyPakyr for Android")
    parser.add_argument("--abi", default="arm64-v8a")
    parser.add_argument("--api", default="26")
    parser.add_argument("--config", default="Release", choices=["Debug", "Release"])
    parser.add_argument("--tests", action="store_true", help="also build the (device-run) test binaries")
    args = parser.parse_args()

    ndk = find_ndk()
    env = builder.msvc_environment() if os.name == "nt" else dict(os.environ)
    cmake = builder.find_tool("cmake")
    build_dir = ROOT / "build" / f"android-{args.abi}"
    builder.run([
        cmake, "-S", ROOT, "-B", build_dir, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={builder.find_tool('ninja')}",
        f"-DCMAKE_TOOLCHAIN_FILE={ndk / 'build' / 'cmake' / 'android.toolchain.cmake'}",
        f"-DANDROID_ABI={args.abi}", f"-DANDROID_PLATFORM=android-{args.api}",
        f"-DCMAKE_BUILD_TYPE={args.config}", "-DCYPAKYR_WARNINGS_AS_ERRORS=ON",
        f"-DCYPAKYR_BUILD_TESTS={'ON' if args.tests else 'OFF'}", "-DCYPAKYR_BUILD_CLI=ON",
    ], env)
    builder.run([cmake, "--build", build_dir], env)
    print(f"[build_android.py] OK: {build_dir} (NDK {ndk.name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
