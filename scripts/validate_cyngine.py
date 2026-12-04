#!/usr/bin/env python3
"""Build and test CyPakyr the way Cyngine compiles it: the engine's pinned Clang 23.1.7, CMake and
Ninja, its toolchain file, its compiler options (CYPAKYR_CYNGINE_STRICT) and its four build tiers
(Debug, Development, Test, Shipping). See docs/BuildManifest.md.

    python scripts/validate_cyngine.py                          # the four tiers on this host
    python scripts/validate_cyngine.py --wsl                    # (Windows) also on Linux, in WSL
    python scripts/validate_cyngine.py --tiers Test Shipping
    python scripts/validate_cyngine.py --cyinsight-source <CyInsightLib checkout>
        # trace on in Debug / Development / Test, as in the engine (Shipping keeps it off)
    python scripts/validate_cyngine.py --repeat 15              # the I/O suites 15 times per tier

Both bridges are built, as in the engine (CYPAKYR_HAS_CYFOLD, CYPAKYR_HAS_CYKIVE). Their libraries are
compiled for each tier with the same toolchain, from their checkouts (default ../CySokl, ../CySkalyr,
../CyKive, ../CyFold; --<lib>-source or $<LIB>_SOURCE_DIR to change) into build/deps/ of THIS repository:
nothing is written into their checkouts. CySokl, CySkalyr and CyKive get their own <LIB>_CYNGINE_TIER;
CyFold has no tier option yet and is built with the toolchain only. The revision of every checkout is
printed: the engine imports exactly that set.

The engine must have been prepared on this machine (CyngineCore/Scripts/Setup.ps1): the script uses
its toolchain files and never downloads anything. Exit code 0 only if every tier passed.
"""

from __future__ import annotations

import argparse
import os
import platform
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TIERS = ["Debug", "Development", "Test", "Shipping"]
CMAKE_VERSION = "4.5.1"
DEPENDENCIES = ["CySokl", "CySkalyr", "CyKive", "CyFold"]  # build order
IO_SUITES = "^(AsyncIoRegression|AssetManagerRegression)$"


def log(message: str) -> None:
    print(f"[cypakyr-cyngine] {message}", flush=True)


def run(cmd: list[str], cwd: Path = ROOT) -> None:
    log("$ " + " ".join(cmd))
    subprocess.run(cmd, cwd=str(cwd), check=True)


def sibling(env_name: str, folder: str) -> Path:
    env = os.environ.get(env_name)
    return Path(env) if env else ROOT.parent / folder


def revision(source: Path) -> str:
    try:
        out = subprocess.run(["git", "-c", f"safe.directory={source.as_posix()}", "-C", str(source), "log", "-1",
                              "--format=%H %s"], capture_output=True, text=True, check=True).stdout.strip()
        dirty = subprocess.run(["git", "-c", f"safe.directory={source.as_posix()}", "-C", str(source), "status",
                                "--porcelain"], capture_output=True, text=True, check=True).stdout.strip()
        return out + (" (working tree NOT clean)" if dirty else "")
    except (OSError, subprocess.CalledProcessError):
        return "unknown (not a git checkout)"


def host_tools(engine: Path) -> tuple[Path, Path, Path, str]:
    """cmake, ctest, toolchain file, platform name."""
    if platform.system() == "Windows":
        bin_dir = engine / "Toolchains" / "cmake" / CMAKE_VERSION / "Win64" / "bin"
        cmake, ctest = bin_dir / "cmake.exe", bin_dir / "ctest.exe"
        name = "Win64"
    elif platform.system() == "Linux":
        bin_dir = Path.home() / ".cyngine" / "toolchains" / "cmake" / CMAKE_VERSION / "Linux64" / "bin"
        cmake, ctest = bin_dir / "cmake", bin_dir / "ctest"
        name = "Linux64"
    else:
        raise SystemExit(f"error: Cyngine builds on Windows and Linux only (this is {platform.system()})")
    chain = engine / "Intermediate" / "Build" / "CyngineServer" / name / "Development" / "Generated" / \
        f"toolchain-{name}.cmake"
    for path in (cmake, ctest, chain):
        if not path.exists():
            raise SystemExit(f"error: {path} is missing: prepare the engine first (Scripts/Setup.ps1)")
    return cmake, ctest, chain, name


def common_args(chain: Path, tier: str) -> list[str]:
    return ["-G", "Ninja", f"-DCMAKE_TOOLCHAIN_FILE={chain}",
            # The tier decides optimisation and NDEBUG; the build type only names the configuration.
            f"-DCMAKE_BUILD_TYPE={'Debug' if tier == 'Debug' else 'RelWithDebInfo'}",
            "-DCMAKE_CXX_STANDARD=20", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL",
            "-DFETCHCONTENT_FULLY_DISCONNECTED=ON"]


def dependency_options(lib: str, tier: str) -> list[str]:
    up = lib.upper()
    if lib == "CyFold":
        return ["-DCYFOLD_BUILD_TESTS=OFF", "-DCYFOLD_BUILD_GPU_TESTS=OFF", "-DCYFOLD_BUILD_MEASUREMENTS=OFF",
                "-DCYFOLD_BUILD_EXAMPLES=OFF", "-DCYFOLD_BUILD_CLI=OFF", "-DCYFOLD_BUILD_CYKIVE_BRIDGE=OFF",
                "-DCYFOLD_TRACE=OFF"]
    options = [f"-D{up}_BUILD_TESTS=OFF", f"-D{up}_BUILD_EXAMPLES=OFF", f"-D{up}_BUILD_MEASUREMENTS=OFF",
               f"-D{up}_INSTALL=ON", f"-D{up}_TRACE=OFF", f"-D{up}_CYNGINE_TIER={tier}"]
    if lib == "CyKive":
        options += ["-DCYKIVE_BUILD_CLI=OFF", "-DCYKIVE_WITH_CYSKALYR=ON"]
    return options


def build_dependency(lib: str, source: Path, tier: str, engine: Path, prefix: Path) -> None:
    """A dependency compiled for the tier with the engine's toolchain, installed in prefix."""
    cmake, _, chain, name = host_tools(engine)
    if not (source / "CMakeLists.txt").exists():
        raise SystemExit(f"error: {lib} sources not found at {source}")
    build_dir = ROOT / "build" / "deps" / f"{lib.lower()}-cyngine-{name.lower()}-{tier.lower()}"
    run([str(cmake), "-S", str(source), "-B", str(build_dir), *common_args(chain, tier),
         f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}", *dependency_options(lib, tier)])
    run([str(cmake), "--build", str(build_dir), "--parallel"])
    run([str(cmake), "--install", str(build_dir), "--prefix", str(prefix)])


def run_tier(tier: str, args: argparse.Namespace, cyinsight: Path | None) -> None:
    cmake, ctest, chain, name = host_tools(args.engine)
    prefix = ROOT / "build" / "deps" / f"cyngine-{name.lower()}-{tier.lower()}-prefix"
    if prefix.exists():
        shutil.rmtree(prefix)
    for lib in DEPENDENCIES:
        build_dependency(lib, getattr(args, f"{lib.lower()}_source").resolve(), tier, args.engine, prefix)
    build_dir = ROOT / "build" / "cyngine" / f"{name.lower()}-{tier.lower()}"
    trace = cyinsight is not None and tier != "Shipping"
    cmd = [str(cmake), "-S", str(ROOT), "-B", str(build_dir), *common_args(chain, tier),
           f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}",
           "-DCYPAKYR_BUILD_TESTS=ON", "-DCYPAKYR_BUILD_EXAMPLES=ON", "-DCYPAKYR_BUILD_CLI=ON",
           "-DCYPAKYR_BUILD_MEASUREMENTS=ON", "-DCYPAKYR_ENABLE_CYFOLD=ON", "-DCYPAKYR_ENABLE_CYKIVE=ON",
           f"-DCYPAKYR_CYNGINE_TIER={tier}",
           f"-DCYPAKYR_TRACE={'ON' if trace else 'OFF'}"]
    if trace:
        cmd += [f"-DFETCHCONTENT_SOURCE_DIR_CYINSIGHTLIB={cyinsight}"]
    run(cmd)
    run([str(cmake), "--build", str(build_dir), "--parallel"])
    # The measurement suite is built (it must compile) but not timed here.
    run([str(ctest), "--test-dir", str(build_dir), "--output-on-failure", "-LE", "measurement"])
    if args.repeat > 1:
        run([str(ctest), "--test-dir", str(build_dir), "--output-on-failure", "-R", IO_SUITES,
             "--repeat", f"until-fail:{args.repeat}"])


def to_wsl_path(wsl: str, path: Path) -> str:
    return subprocess.run([wsl, "wslpath", "-a", path.resolve().as_posix()], capture_output=True, text=True,
                          check=True).stdout.strip()


def run_wsl(args: argparse.Namespace) -> None:
    wsl = shutil.which("wsl") or shutil.which("wsl.exe")
    if wsl is None:
        raise SystemExit("error: WSL is not available")
    cmd = [wsl, "--cd", to_wsl_path(wsl, ROOT), "--", "python3", "scripts/validate_cyngine.py",
           "--engine", to_wsl_path(wsl, args.engine), "--tiers", *args.tiers, "--repeat", str(args.repeat)]
    for lib in DEPENDENCIES:
        cmd += [f"--{lib.lower()}-source", to_wsl_path(wsl, getattr(args, f"{lib.lower()}_source"))]
    if args.cyinsight_source:
        cmd += ["--cyinsight-source", to_wsl_path(wsl, Path(args.cyinsight_source))]
    run(cmd)


def main() -> int:
    parser = argparse.ArgumentParser(description="Build and test CyPakyr under Cyngine's conditions")
    parser.add_argument("--engine", type=Path, default=sibling("CYNGINE_ROOT", "CyngineCore"),
                        help="CyngineCore checkout (default: $CYNGINE_ROOT or ../CyngineCore)")
    for lib in DEPENDENCIES:
        parser.add_argument(f"--{lib.lower()}-source", type=Path,
                            default=sibling(f"{lib.upper()}_SOURCE_DIR", lib),
                            help=f"{lib} checkout (default: ${lib.upper()}_SOURCE_DIR or ../{lib})")
    parser.add_argument("--tiers", nargs="+", default=TIERS, choices=TIERS)
    parser.add_argument("--cyinsight-source", default=None,
                        help="local CyInsightLib checkout: trace on in every tier but Shipping")
    parser.add_argument("--repeat", type=int, default=1,
                        help="run AsyncIoRegression and AssetManagerRegression this many times per tier")
    parser.add_argument("--wsl", action="store_true", help="Windows: also run the tiers on Linux in WSL")
    args = parser.parse_args()
    cyinsight = Path(args.cyinsight_source).resolve() if args.cyinsight_source else None

    log(f"CyPakyr   {revision(ROOT)}")
    for lib in DEPENDENCIES:
        log(f"{lib:<9} {revision(getattr(args, f'{lib.lower()}_source').resolve())}")
    if cyinsight:
        log(f"CyInsightLib {revision(cyinsight)}")

    rows: list[tuple[str, bool, float]] = []

    def step(label: str, fn) -> None:
        log(f"=== {label}")
        start = time.monotonic()
        try:
            fn()
            ok = True
        except (subprocess.CalledProcessError, SystemExit) as exc:
            log(f"FAILED: {exc}")
            ok = False
        rows.append((label, ok, time.monotonic() - start))

    for tier in args.tiers:
        step(f"{platform.system()} {tier}", lambda t=tier: run_tier(t, args, cyinsight))
    if args.wsl and platform.system() == "Windows":
        step("Linux (WSL), every requested tier", lambda: run_wsl(args))

    print("\n" + "=" * 70)
    for label, ok, seconds in rows:
        print(f"  {'PASS' if ok else 'FAIL'}  {label:<48} {seconds:7.1f}s")
    print("=" * 70)
    all_ok = all(ok for _, ok, _ in rows)
    print("CYNGINE VALIDATION " + ("PASSED" if all_ok else "FAILED"))
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
