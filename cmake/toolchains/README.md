# Toolchains

CyPakyr needs no custom toolchain file:

* **Windows** — MSVC 2022 (x64), Ninja (shipped with Visual Studio). `scripts/build.py` loads `vcvars64.bat` itself.
* **Linux / macOS** — GCC 12+ or Clang 15+ with Ninja or Make.
* **Android** — use the NDK toolchain directly:
  `-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26`
  (`scripts/build_android.py` finds the NDK and does this for you).
