#!/usr/bin/env python3
"""Installs CyPakyr into the official prefixes of this checkout, named like the sibling packages:

  build/install          Windows (MSVC), Debug and Release side by side (Debug libraries carry a "d" suffix)
  build/install-linux    Linux (WSL on Windows, the distribution's GCC), Debug and Release

The default build is installed (no bridge, no trace): the package needs nothing but the C++ standard library
and the system. The CLI is installed with it.

An official prefix is never deleted: each variant is installed into <prefix>.staging, the installed package is
verified there (a find_package consumer asking for this exact version is built with warnings as errors and run,
in Debug and in Release), and only then are the staged files copied over the official prefix one by one. Files
present only in the official prefix are listed, not removed.

Usage: python scripts/install_prefixes.py [--only windows,linux]
"""

from __future__ import annotations

import argparse
import filecmp
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build as builder  # noqa: E402

ROOT = builder.ROOT
BUILD = ROOT / "build"
CONFIGS = ("Debug", "Release")
OPTIONS = ["-DCYPAKYR_BUILD_TESTS=OFF", "-DCYPAKYR_BUILD_EXAMPLES=OFF", "-DCYPAKYR_BUILD_MEASUREMENTS=OFF",
           "-DCYPAKYR_BUILD_CLI=ON", "-DCYPAKYR_INSTALL=ON", "-DCYPAKYR_WARNINGS_AS_ERRORS=ON"]
VARIANTS = {"windows": "install", "linux": "install-linux"}


def run(cmd: list, env: dict, cwd: Path = ROOT) -> None:
    print(f"[install] $ {' '.join(str(c) for c in cmd)}", flush=True)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=env, check=True)


def project_version() -> str:
    for line in (ROOT / "CMakeLists.txt").read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line.startswith("VERSION "):
            return line.split()[1]
    raise RuntimeError("project version not found in CMakeLists.txt")


def write_consumer(folder: Path, version: str) -> None:
    (folder / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.24)\n"
        "project(CyPakyrConsumer LANGUAGES CXX)\n"
        f"find_package(CyPakyr {version} EXACT CONFIG REQUIRED)\n"
        "add_executable(consumer main.cpp)\n"
        "target_compile_features(consumer PRIVATE cxx_std_20)\n"
        "target_link_libraries(consumer PRIVATE CyPakyr::CyPakyr)\n"
        "if(MSVC)\n  target_compile_options(consumer PRIVATE /W4 /WX)\n"
        "else()\n  target_compile_options(consumer PRIVATE -Wall -Wextra -Werror)\nendif()\n", encoding="utf-8")
    (folder / "main.cpp").write_text(
        '#include <cypakyr/CyPakyr.h>\n#include <cstring>\n#include <iostream>\n'
        "int main() {\n"
        f'    if (std::strcmp(cypakyr::libraryVersion().text, "{version}") != 0) return 2;\n'
        "    cypakyr::PakWriter w;\n"
        '    (void)w.addFile("hello.txt", cypakyr::ByteBuffer{\'h\', \'i\'});\n'
        "    cypakyr::ByteBuffer pak;\n"
        "    if (!w.writeToMemory(pak).ok()) return 1;\n"
        "    auto r = cypakyr::PakReader::openMemory(pak);\n"
        "    auto vfs = std::make_shared<cypakyr::Vfs>();\n"
        '    (void)vfs->mount("/", std::make_shared<cypakyr::PakArchiveMount>(r.value()), 0);\n'
        "    cypakyr::ThreadIoExecutor executor(2);\n"
        "    cypakyr::AsyncIoQueue io(vfs, executor);\n"
        '    auto res = io.readFileAsync(cypakyr::VirtualPath::parse("/hello.txt").value())->take();\n'
        '    std::cout << "consumer " << cypakyr::libraryVersion().text << " read " << res.data.size() << " bytes\\n";\n'
        "    return res.status.ok() && res.data.size() == 2 ? 0 : 1;\n"
        "}\n", encoding="utf-8")


def promote(staging: Path, official: Path) -> str:
    """Copies every staged file over the official prefix (never deletes anything)."""
    copied = 0
    for src in sorted(p for p in staging.rglob("*") if p.is_file()):
        dst = official / src.relative_to(staging)
        if dst.exists() and filecmp.cmp(src, dst, shallow=False):
            continue
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
        copied += 1
    staged = {p.relative_to(staging) for p in staging.rglob("*") if p.is_file()}
    extra = sorted(str(p.relative_to(official)) for p in official.rglob("*")
                   if p.is_file() and p.relative_to(official) not in staged)
    note = f"; {len(extra)} older file(s) only in the official prefix kept: {', '.join(extra[:5])}" if extra else ""
    return f"{copied} file(s) copied{note}"


def install_variant(name: str) -> None:
    env = builder.msvc_environment()
    cmake, ninja = builder.find_tool("cmake"), builder.find_tool("ninja")
    official = BUILD / VARIANTS[name]
    staging = BUILD / f"{VARIANTS[name]}.staging"
    if staging.exists():
        shutil.rmtree(staging)  # the staging copy is ours, never an official prefix
    version = project_version()
    for config in CONFIGS:
        build_dir = BUILD / f"{VARIANTS[name]}-work-{config.lower()}"
        run([cmake, "-S", ROOT, "-B", build_dir, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}",
             f"-DCMAKE_BUILD_TYPE={config}", *OPTIONS], env)
        run([cmake, "--build", build_dir], env)
        run([cmake, "--install", build_dir, "--prefix", staging, "--config", config], env)
    consumer = Path(tempfile.mkdtemp(prefix="cypakyr_consumer_"))
    try:
        write_consumer(consumer, version)
        for config in CONFIGS:
            cbuild = consumer / f"build-{config.lower()}"
            run([cmake, "-S", consumer, "-B", cbuild, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}",
                 f"-DCMAKE_BUILD_TYPE={config}", f"-DCMAKE_PREFIX_PATH={staging.as_posix()}"], env)
            run([cmake, "--build", cbuild], env)
            run([cbuild / ("consumer.exe" if os.name == "nt" else "consumer")], env)
    finally:
        shutil.rmtree(consumer, ignore_errors=True)
    official.mkdir(parents=True, exist_ok=True)
    print(f"[install] {VARIANTS[name]}: {version} verified; {promote(staging, official)}", flush=True)
    shutil.rmtree(staging)


def run_in_wsl() -> None:
    wsl = shutil.which("wsl") or shutil.which("wsl.exe")
    if wsl is None:
        raise RuntimeError("WSL not found: the Linux prefix needs a Linux host")
    root = subprocess.run([wsl, "wslpath", "-a", ROOT.as_posix()], capture_output=True, text=True,
                          check=True).stdout.strip()
    subprocess.run([wsl, "--cd", root, "--", "python3", "scripts/install_prefixes.py", "--only", "linux"],
                   check=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Install CyPakyr into the official prefixes of this checkout")
    parser.add_argument("--only", default="windows,linux", help="comma-separated: windows, linux")
    wanted = [v.strip() for v in parser.parse_args().only.split(",") if v.strip()]
    host = "windows" if platform.system() == "Windows" else "linux"
    failed = []
    for name in wanted:
        if name not in VARIANTS:
            parser.error(f"unknown variant {name}")
        try:
            if name == host:
                install_variant(name)
            elif name == "linux" and host == "windows":
                run_in_wsl()
            else:
                raise RuntimeError(f"{name} cannot be installed from {host}")
        except (subprocess.CalledProcessError, RuntimeError) as e:
            print(f"[install] {name}: FAILED (official prefix untouched)\n{e}", flush=True)
            failed.append(name)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
