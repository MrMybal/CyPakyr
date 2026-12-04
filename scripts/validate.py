#!/usr/bin/env python3
"""Full CyPakyr validation: warnings-as-errors builds, all tests, sanitizers, install + find_package consumer.

    python scripts/validate.py              # host matrix (Debug, Release, ASan)
    python scripts/validate.py --quick      # Debug only
    python scripts/validate.py --wsl        # additionally GCC ASan/UBSan + TSan through WSL (Windows hosts)

Exits non-zero on the first failure. Nothing is downloaded.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build as builder  # noqa: E402

ROOT = builder.ROOT


def run(cmd, env, cwd=ROOT):
    print(f"[validate.py] $ {' '.join(str(c) for c in cmd)}", flush=True)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd), env=env, check=True)


def configure_build_test(name, config, extra, env, run_tests=True):
    cmake = builder.find_tool("cmake")
    build_dir = ROOT / "build" / f"validate-{name}"
    run([cmake, "-S", ROOT, "-B", build_dir, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={builder.find_tool('ninja')}",
         f"-DCMAKE_BUILD_TYPE={config}", "-DCYPAKYR_BUILD_TESTS=ON", "-DCYPAKYR_BUILD_EXAMPLES=ON",
         "-DCYPAKYR_BUILD_CLI=ON", "-DCYPAKYR_WARNINGS_AS_ERRORS=ON", *extra], env)
    run([cmake, "--build", build_dir], env)
    if run_tests:
        run([builder.find_tool("ctest"), "--test-dir", build_dir, "--output-on-failure", "-LE", "measurement"], env)
    return build_dir


def install_and_consume(build_dir, env, config):
    cmake = builder.find_tool("cmake")
    prefix = ROOT / "build" / "validate-install"  # private: the official prefixes come from install_prefixes.py
    run([cmake, "--install", build_dir, "--prefix", prefix, "--config", config], env)
    consumer = Path(tempfile.mkdtemp(prefix="cypakyr_consumer_"))
    (consumer / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.24)\n"
        "project(CyPakyrConsumer LANGUAGES CXX)\n"
        "find_package(CyPakyr 0.2 CONFIG REQUIRED)\n"
        "add_executable(consumer main.cpp)\n"
        "target_link_libraries(consumer PRIVATE CyPakyr::CyPakyr)\n", encoding="utf-8")
    (consumer / "main.cpp").write_text(
        '#include <cypakyr/CyPakyr.h>\n#include <iostream>\n'
        "int main() {\n"
        "    cypakyr::PakWriter w;\n"
        '    (void)w.addFile("hello.txt", cypakyr::ByteBuffer{\'h\', \'i\'});\n'
        "    cypakyr::ByteBuffer pak;\n"
        "    if (!w.writeToMemory(pak).ok()) return 1;\n"
        "    auto r = cypakyr::PakReader::openMemory(pak);\n"
        "    auto vfs = std::make_shared<cypakyr::Vfs>();\n"
        '    (void)vfs->mount("/", std::make_shared<cypakyr::PakArchiveMount>(r.value()), 0);\n'
        "    cypakyr::AsyncIoQueue io(vfs);\n"
        '    auto res = io.readFileAsync(cypakyr::VirtualPath::parse("/hello.txt").value())->take();\n'
        '    std::cout << "consumer read " << res.data.size() << " bytes\\n";\n'
        "    return res.status.ok() && res.data.size() == 2 ? 0 : 1;\n"
        "}\n", encoding="utf-8")
    cbuild = consumer / "build"
    run([cmake, "-S", consumer, "-B", cbuild, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={builder.find_tool('ninja')}",
         f"-DCMAKE_BUILD_TYPE={config}", f"-DCMAKE_PREFIX_PATH={prefix}"], env)
    run([cmake, "--build", cbuild], env)
    exe = cbuild / ("consumer.exe" if os.name == "nt" else "consumer")
    run([exe], env)
    shutil.rmtree(consumer, ignore_errors=True)


def run_wsl(env):
    script = (
        "set -e; cd \"$(wslpath -a '" + str(ROOT) + "')\"; "
        "cmake -S . -B ~/cypakyr-build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCYPAKYR_BUILD_TESTS=ON "
        "-DCYPAKYR_BUILD_CLI=ON -DCYPAKYR_BUILD_EXAMPLES=ON -DCYPAKYR_SANITIZE_ADDRESS=ON -DCYPAKYR_WARNINGS_AS_ERRORS=ON; "
        "cmake --build ~/cypakyr-build/asan; ctest --test-dir ~/cypakyr-build/asan --output-on-failure; "
        "cmake -S . -B ~/cypakyr-build/tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCYPAKYR_BUILD_TESTS=ON "
        "-DCYPAKYR_SANITIZE_THREAD=ON -DCYPAKYR_WARNINGS_AS_ERRORS=ON; cmake --build ~/cypakyr-build/tsan; "
        "for t in Contracts VfsAndPakRegression AsyncIoRegression AssetManagerRegression SecurityCorruptionRegression; do "
        "  TSAN_OPTIONS=halt_on_error=1 setarch \"$(uname -m)\" -R ~/cypakyr-build/tsan/$t; done"
    )
    run(["wsl.exe", "--", "bash", "-lc", script], env)


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate CyPakyr")
    parser.add_argument("--quick", action="store_true")
    parser.add_argument("--wsl", action="store_true", help="also run GCC sanitizers through WSL")
    parser.add_argument("--no-install", action="store_true")
    args = parser.parse_args()
    env = builder.msvc_environment()

    debug = configure_build_test("debug", "Debug", [], env)
    if not args.quick:
        release = configure_build_test("release", "Release", ["-DCYPAKYR_BUILD_MEASUREMENTS=ON"], env)
        configure_build_test("asan", "Debug", ["-DCYPAKYR_SANITIZE_ADDRESS=ON"], env)
        if not args.no_install:
            install_and_consume(release, env, "Release")
    elif not args.no_install:
        install_and_consume(debug, env, "Debug")
    if args.wsl:
        run_wsl(env)
    print("[validate.py] ALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
