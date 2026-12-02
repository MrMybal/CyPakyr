#!/usr/bin/env python3
"""Portable CyPakyr build helper (no third-party Python packages; --trace may fetch CyInsightLib)."""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VS_ROOT = Path(r"C:\Program Files\Microsoft Visual Studio\2022")


def find_tool(name: str) -> str:
    found = shutil.which(name)
    if found:
        return found
    if os.name == "nt":
        for edition in ("Community", "Professional", "Enterprise", "BuildTools"):
            base = VS_ROOT / edition / "Common7" / "IDE" / "CommonExtensions" / "Microsoft" / "CMake"
            candidate = base / ("Ninja" if name == "ninja" else "CMake/bin") / f"{name}.exe"
            if candidate.exists():
                return str(candidate)
    raise RuntimeError(f"{name} not found in PATH or in a Visual Studio 2022 installation")


def msvc_environment() -> dict:
    """Returns the environment of vcvars64.bat when cl.exe is not already available (Windows only)."""
    env = {key.upper(): value for key, value in os.environ.items()} if os.name == "nt" else dict(os.environ)
    if os.name != "nt" or shutil.which("cl"):
        return env
    for edition in ("Community", "Professional", "Enterprise", "BuildTools"):
        vcvars = VS_ROOT / edition / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
        if vcvars.exists():
            out = subprocess.run(f'"{vcvars}" >nul && set', shell=True, capture_output=True, text=True, check=True)
            for line in out.stdout.splitlines():
                key, sep, value = line.partition("=")
                if sep:
                    env[key.upper()] = value
            return env
    return env


def run(cmd: list, env: dict, cwd: Path = ROOT) -> None:
    print(f"[build.py] $ {' '.join(str(c) for c in cmd)}", flush=True)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=env, check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Build CyPakyr")
    parser.add_argument("--build-dir", default=None, help="default: build/<config-lower>")
    parser.add_argument("--config", default="Release", choices=["Debug", "Release", "RelWithDebInfo"])
    parser.add_argument("--tests", action="store_true")
    parser.add_argument("--measurements", action="store_true")
    parser.add_argument("--examples", action="store_true")
    parser.add_argument("--cli", action="store_true")
    parser.add_argument("--trace", action="store_true", help="instrument CyPakyr with the common CyInsightLib runtime")
    parser.add_argument("--asan", action="store_true", help="AddressSanitizer (+UBSan on GCC/Clang)")
    parser.add_argument("--tsan", action="store_true", help="ThreadSanitizer (GCC/Clang only)")
    parser.add_argument("--werror", action="store_true")
    parser.add_argument("--with-cyfold", action="store_true", help="CYPAKYR_ENABLE_CYFOLD=ON")
    parser.add_argument("--with-cykive", action="store_true", help="CYPAKYR_ENABLE_CYKIVE=ON")
    parser.add_argument("--install-prefix", default=None)
    parser.add_argument("--test-after-build", action="store_true")
    args = parser.parse_args()

    env = msvc_environment()
    cmake = find_tool("cmake")
    build_dir = ROOT / (args.build_dir or f"build/{args.config.lower()}")
    on = lambda flag: "ON" if flag else "OFF"  # noqa: E731
    cfg = [
        cmake, "-S", ROOT, "-B", build_dir, "-G", "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={find_tool('ninja')}",
        f"-DCMAKE_BUILD_TYPE={args.config}",
        f"-DCYPAKYR_TRACE={on(args.trace)}",
        f"-DCYPAKYR_BUILD_TESTS={on(args.tests or args.test_after_build)}",
        f"-DCYPAKYR_BUILD_MEASUREMENTS={on(args.measurements)}",
        f"-DCYPAKYR_BUILD_EXAMPLES={on(args.examples)}",
        f"-DCYPAKYR_BUILD_CLI={on(args.cli)}",
        f"-DCYPAKYR_SANITIZE_ADDRESS={on(args.asan)}",
        f"-DCYPAKYR_SANITIZE_THREAD={on(args.tsan)}",
        f"-DCYPAKYR_WARNINGS_AS_ERRORS={on(args.werror)}",
        f"-DCYPAKYR_ENABLE_CYFOLD={on(args.with_cyfold)}",
        f"-DCYPAKYR_ENABLE_CYKIVE={on(args.with_cykive)}",
    ]
    run(cfg, env)
    run([cmake, "--build", build_dir, "--config", args.config], env)
    if args.test_after_build:
        run([find_tool("ctest"), "--test-dir", build_dir, "--output-on-failure", "-LE", "measurement"], env)
    if args.install_prefix:
        prefix = (ROOT / args.install_prefix).resolve()
        run([cmake, "--install", build_dir, "--prefix", prefix, "--config", args.config], env)
    return 0


if __name__ == "__main__":
    sys.exit(main())
