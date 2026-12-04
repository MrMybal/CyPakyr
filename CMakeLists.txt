cmake_minimum_required(VERSION 3.24)

project(CyPakyr
    VERSION 0.2.1
    DESCRIPTION "Standalone C++20 VFS, .cypak archives, async streaming I/O, UUID asset manager and hot-reload"
    LANGUAGES CXX
)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
option(CYPAKYR_INSTALL "Install CyPakyr targets, headers and documentation" ${PROJECT_IS_TOP_LEVEL})
include(cmake/CyPakyrTrace.cmake)

option(CYPAKYR_BUILD_TESTS "Build CyPakyr unit and regression tests" OFF)
option(CYPAKYR_BUILD_MEASUREMENTS "Build CyPakyr performance measurement suite" OFF)
option(CYPAKYR_BUILD_EXAMPLES "Build CyPakyr example programs" OFF)
option(CYPAKYR_BUILD_CLI "Build the cypakyr_cli command-line tool" OFF)
option(CYPAKYR_SANITIZE_ADDRESS "Enable AddressSanitizer (and UBSan where supported)" OFF)
option(CYPAKYR_SANITIZE_THREAD "Enable ThreadSanitizer (GCC/Clang only)" OFF)
option(CYPAKYR_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(CYPAKYR_BUILD_ANDROID_APK_TEST "Android only: build libcypakyr_apktest.so (on-device AndroidApkMount test)" OFF)
# Optional bridges to sibling Cyngine libraries. CyPakyr never requires them.
option(CYPAKYR_ENABLE_CYFOLD "Build CyPakyr::CyFoldBridge (IPakCompressor backed by CyFold)" OFF)
option(CYPAKYR_ENABLE_CYKIVE "Build CyPakyr::CyKiveBridge (IMetaCodec backed by CyKive)" OFF)

if(CYPAKYR_BUILD_TESTS OR CYPAKYR_BUILD_MEASUREMENTS)
    enable_testing()
endif()

# Cyngine build conditions (docs/BuildManifest.md). The engine compiles CyPakyr's sources itself; these options
# reproduce its compiler options and its four build tiers in a standalone build.
option(CYPAKYR_CYNGINE_STRICT "Compile CyPakyr targets with the warning, floating-point and C runtime options of Cyngine (Clang only)" OFF)
set(CYPAKYR_CYNGINE_TIER "" CACHE STRING "Reproduce a Cyngine build tier: empty, Debug, Development, Test or Shipping (implies CYPAKYR_CYNGINE_STRICT)")
set_property(CACHE CYPAKYR_CYNGINE_TIER PROPERTY STRINGS "" Debug Development Test Shipping)
if(NOT CYPAKYR_CYNGINE_TIER STREQUAL "")
    if(NOT CYPAKYR_CYNGINE_TIER MATCHES "^(Debug|Development|Test|Shipping)$")
        message(FATAL_ERROR "CYPAKYR_CYNGINE_TIER must be empty, Debug, Development, Test or Shipping (got '${CYPAKYR_CYNGINE_TIER}')")
    endif()
    if(NOT PROJECT_IS_TOP_LEVEL)
        message(FATAL_ERROR "CYPAKYR_CYNGINE_TIER is for a standalone CyPakyr build only")
    endif()
    if(CYPAKYR_SANITIZE_ADDRESS OR CYPAKYR_SANITIZE_THREAD)
        message(FATAL_ERROR "CYPAKYR_CYNGINE_TIER does not combine with the sanitizers")
    endif()
    set(CYPAKYR_CYNGINE_STRICT ON)
    # The tier alone decides optimisation and NDEBUG, whatever CMAKE_BUILD_TYPE says.
    foreach(_cfg IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        set(CMAKE_CXX_FLAGS_${_cfg} "")
        set(CMAKE_EXE_LINKER_FLAGS_${_cfg} "")
        set(CMAKE_SHARED_LINKER_FLAGS_${_cfg} "")
    endforeach()
endif()
if(CYPAKYR_CYNGINE_STRICT)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "CYPAKYR_CYNGINE_STRICT needs Clang (clang-cl on Windows), as Cyngine does (found ${CMAKE_CXX_COMPILER_ID})")
    endif()
    set(CYPAKYR_WARNINGS_AS_ERRORS ON)
endif()

# No floating-point contraction anywhere (CyPakyr computes little in floating point: telemetry, budgets), so that
# no result depends on the compiler's choice to fuse. MSVC never contracts; Clang does by default.
set(CYPAKYR_FP_MODEL "")
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if(MSVC)
        set(CYPAKYR_FP_MODEL /clang:-ffp-contract=off /clang:-fno-fast-math)
    else()
        set(CYPAKYR_FP_MODEL -ffp-contract=off -fno-fast-math)
    endif()
endif()

find_package(Threads REQUIRED)

function(cypakyr_apply_compiler_flags TARGET_NAME)
    cypakyr_apply_trace(${TARGET_NAME})
    target_compile_features(${TARGET_NAME} PUBLIC cxx_std_20)
    set_target_properties(${TARGET_NAME} PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(MSVC)
        target_compile_options(${TARGET_NAME} PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /EHsc)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
            # clang-cl: same strictness as the GCC/Clang branch on top of /W4.
            target_compile_options(${TARGET_NAME} PRIVATE
                -Wshadow -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Wextra-semi -Wimplicit-fallthrough)
        endif()
        if(CYPAKYR_WARNINGS_AS_ERRORS)
            target_compile_options(${TARGET_NAME} PRIVATE /WX)
        endif()
        if(CYPAKYR_CYNGINE_STRICT)
            target_compile_options(${TARGET_NAME} PRIVATE /Zi)
            target_compile_definitions(${TARGET_NAME} PRIVATE _ITERATOR_DEBUG_LEVEL=0)
            set_target_properties(${TARGET_NAME} PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
            target_link_options(${TARGET_NAME} PRIVATE /DEBUG)
        endif()
        if(CYPAKYR_SANITIZE_ADDRESS)
            target_compile_options(${TARGET_NAME} PUBLIC /fsanitize=address /Zi)
            target_link_options(${TARGET_NAME} PUBLIC /INCREMENTAL:NO /DEBUG)
        endif()
    else()
        target_compile_options(${TARGET_NAME} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Wnon-virtual-dtor
        )
        if(CYPAKYR_WARNINGS_AS_ERRORS)
            target_compile_options(${TARGET_NAME} PRIVATE -Werror)
        endif()
        if(CYPAKYR_CYNGINE_STRICT)
            target_compile_options(${TARGET_NAME} PRIVATE -g -fno-omit-frame-pointer)
            set_target_properties(${TARGET_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)
            target_link_options(${TARGET_NAME} PRIVATE -fuse-ld=lld)
            # Cyngine links libstdc++ into the executable; not when the shared trace runtime (another C++ shared
            # library) shares the process: one copy of libstdc++ only.
            get_target_property(_type ${TARGET_NAME} TYPE)
            if(_type STREQUAL "EXECUTABLE" AND NOT CYPAKYR_TRACE)
                target_link_options(${TARGET_NAME} PRIVATE -static-libstdc++ -static-libgcc)
            endif()
        endif()
        if(CYPAKYR_SANITIZE_ADDRESS)
            target_compile_options(${TARGET_NAME} PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer
                -fno-sanitize-recover=undefined)
            target_link_options(${TARGET_NAME} PUBLIC -fsanitize=address,undefined)
        elseif(CYPAKYR_SANITIZE_THREAD)
            target_compile_options(${TARGET_NAME} PUBLIC -fsanitize=thread -fno-omit-frame-pointer)
            target_link_options(${TARGET_NAME} PUBLIC -fsanitize=thread)
        endif()
    endif()
    if(CYPAKYR_FP_MODEL)
        target_compile_options(${TARGET_NAME} PRIVATE ${CYPAKYR_FP_MODEL})
    endif()
    if(CYPAKYR_TRACE_WARNING_OFF)
        target_compile_options(${TARGET_NAME} PRIVATE ${CYPAKYR_TRACE_WARNING_OFF})  # after -Wpedantic
    endif()
    cypakyr_apply_cyngine_tier(${TARGET_NAME})
endfunction()

# cypakyr_apply_cyngine_tier(<target>): optimisation and definitions of a Cyngine build tier.
function(cypakyr_apply_cyngine_tier TARGET_NAME)
    if(CYPAKYR_CYNGINE_TIER STREQUAL "")
        return()
    endif()
    string(TOUPPER "${CYPAKYR_CYNGINE_TIER}" _tier)
    target_compile_definitions(${TARGET_NAME} PRIVATE CYNGINE_BUILD_${_tier}=1)
    if(CYPAKYR_CYNGINE_TIER MATCHES "^(Debug|Development)$")
        target_compile_definitions(${TARGET_NAME} PRIVATE CYNGINE_ASSERTS=1)
    else()
        target_compile_definitions(${TARGET_NAME} PRIVATE CYNGINE_ASSERTS=0 NDEBUG)
    endif()
    if(CYPAKYR_CYNGINE_TIER STREQUAL "Debug")
        target_compile_options(${TARGET_NAME} PRIVATE $<IF:$<BOOL:${MSVC}>,/Od,-O0>)
    elseif(CYPAKYR_CYNGINE_TIER STREQUAL "Shipping")
        # ThinLTO: the archiver must be llvm-lib / llvm-ar (the Cyngine toolchain file sets them).
        target_compile_options(${TARGET_NAME} PRIVATE $<IF:$<BOOL:${MSVC}>,/clang:-O3,-O3> -flto=thin)
        if(NOT MSVC)
            target_link_options(${TARGET_NAME} PRIVATE -flto=thin)
        endif()
    else()
        target_compile_options(${TARGET_NAME} PRIVATE $<IF:$<BOOL:${MSVC}>,/O2,-O2>)
    endif()
endfunction()

function(cypakyr_library TARGET_NAME EXPORT_NAME)
    add_library(${TARGET_NAME} STATIC ${ARGN})
    add_library(CyPakyr::${EXPORT_NAME} ALIAS ${TARGET_NAME})
    # Debug libraries get a "d" suffix so that Debug and Release can be installed side by side in one prefix.
    set_target_properties(${TARGET_NAME} PROPERTIES EXPORT_NAME ${EXPORT_NAME} OUTPUT_NAME ${TARGET_NAME}
        DEBUG_POSTFIX d)
    target_include_directories(${TARGET_NAME} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    cypakyr_apply_compiler_flags(${TARGET_NAME})
endfunction()

# ---------------------------------------------------------------------------
# Platform sources (OS APIs are isolated in src/platform)
# ---------------------------------------------------------------------------
if(WIN32)
    set(CYPAKYR_PLATFORM_SOURCES
        src/platform/FileSource_win32.cpp
        src/platform/FileWatcher_win32.cpp
    )
elseif(APPLE)
    set(CYPAKYR_PLATFORM_SOURCES
        src/platform/FileSource_posix.cpp
        src/platform/FileWatcher_macos.cpp
    )
elseif(ANDROID)
    set(CYPAKYR_PLATFORM_SOURCES
        src/platform/FileSource_posix.cpp
        src/platform/FileWatcher_inotify.cpp
        src/platform/AndroidApkMount_android.cpp
    )
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(CYPAKYR_PLATFORM_SOURCES
        src/platform/FileSource_posix.cpp
        src/platform/FileWatcher_inotify.cpp
    )
else()
    set(CYPAKYR_PLATFORM_SOURCES
        src/platform/FileSource_posix.cpp
        src/platform/FileWatcher_fallback.cpp
    )
endif()

# ---------------------------------------------------------------------------
# CyPakyr::Vfs — core types, virtual paths, mounts, VFS
# ---------------------------------------------------------------------------
cypakyr_library(cypakyr_vfs Vfs
    src/core/Status.cpp
    src/core/Hash.cpp
    src/core/Uuid.cpp
    src/core/ByteSource.cpp
    src/vfs/VirtualPath.cpp
    src/vfs/MountPoint.cpp
    src/vfs/Vfs.cpp
    src/pak/PakFormat.cpp
    src/pak/PakCompressor.cpp
    src/pak/PakReader.cpp
    src/io/AsyncIoQueue.cpp
    src/io/ThreadIoExecutor.cpp
    src/vfs/FileWatcher.cpp
    ${CYPAKYR_PLATFORM_SOURCES}
)
target_link_libraries(cypakyr_vfs PUBLIC Threads::Threads)
if(APPLE)
    target_link_libraries(cypakyr_vfs PUBLIC "-framework CoreServices")
elseif(ANDROID)
    target_link_libraries(cypakyr_vfs PUBLIC android)
endif()

# ---------------------------------------------------------------------------
# CyPakyr::Packer — deterministic archive construction, patch paks, diff
# ---------------------------------------------------------------------------
cypakyr_library(cypakyr_packer Packer
    src/pak/PakWriter.cpp
)
target_link_libraries(cypakyr_packer PUBLIC cypakyr_vfs)

# ---------------------------------------------------------------------------
# CyPakyr::Assets — UUID catalogue, handles, async loading, budgets, hot-reload
# ---------------------------------------------------------------------------
cypakyr_library(cypakyr_assets Assets
    src/assets/AssetMeta.cpp
    src/assets/AssetRegistry.cpp
    src/assets/MemoryBudget.cpp
    src/assets/AssetManager.cpp
)
target_link_libraries(cypakyr_assets PUBLIC cypakyr_vfs)

# ---------------------------------------------------------------------------
# Optional bridges (OFF by default; nothing is ever downloaded: sibling checkouts / installed packages only)
# ---------------------------------------------------------------------------
set(CYPAKYR_CYFOLD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../CyFold" CACHE PATH "CyFold checkout or install prefix")
set(CYPAKYR_CYKIVE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../CyKive" CACHE PATH "CyKive checkout or install prefix")
set(CYPAKYR_BRIDGE_TARGETS "")
# The sibling checkouts install one official prefix per platform: build/install (Windows),
# build/install-linux, build/install-android-<abi>. A CMAKE_PREFIX_PATH given by the caller comes first.
if(ANDROID)
    set(CYPAKYR_SIBLING_PREFIX "install-android-${CMAKE_ANDROID_ARCH_ABI}")
elseif(UNIX AND NOT APPLE)
    set(CYPAKYR_SIBLING_PREFIX "install-linux")
else()
    set(CYPAKYR_SIBLING_PREFIX "install")
endif()
if(CYPAKYR_ENABLE_CYKIVE OR CYPAKYR_ENABLE_CYFOLD)
    # CyKive's package looks for CySkalyr and CySokl (its schema adapter): their sibling prefixes come last.
    foreach(sibling CySkalyr CySokl)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../${sibling}/build/${CYPAKYR_SIBLING_PREFIX}/lib/cmake")
            list(APPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../${sibling}/build/${CYPAKYR_SIBLING_PREFIX}")
        endif()
    endforeach()
    # CyFold's package may itself look for CyKive (its optional CyKiveCodec bridge).
    find_package(CyKive CONFIG QUIET
        HINTS "${CYPAKYR_CYKIVE_ROOT}/build/${CYPAKYR_SIBLING_PREFIX}" "${CYPAKYR_CYKIVE_ROOT}")
endif()
if(CYPAKYR_ENABLE_CYFOLD)
    find_package(CyFold CONFIG REQUIRED
        HINTS "${CYPAKYR_CYFOLD_ROOT}/build/${CYPAKYR_SIBLING_PREFIX}" "${CYPAKYR_CYFOLD_ROOT}")
    cypakyr_library(cypakyr_cyfold_bridge CyFoldBridge src/bridges/CyFoldBridge.cpp)
    target_link_libraries(cypakyr_cyfold_bridge PUBLIC cypakyr_vfs CyFold::Core)
    target_compile_definitions(cypakyr_cyfold_bridge PUBLIC CYPAKYR_HAS_CYFOLD=1)
    list(APPEND CYPAKYR_BRIDGE_TARGETS cypakyr_cyfold_bridge)
endif()
if(CYPAKYR_ENABLE_CYKIVE)
    if(NOT CyKive_FOUND)
        find_package(CyKive CONFIG REQUIRED)
    endif()
    cypakyr_library(cypakyr_cykive_bridge CyKiveBridge src/bridges/CyKiveBridge.cpp)
    target_link_libraries(cypakyr_cykive_bridge PUBLIC cypakyr_assets CyKive::Core)
    target_compile_definitions(cypakyr_cykive_bridge PUBLIC CYPAKYR_HAS_CYKIVE=1)
    list(APPEND CYPAKYR_BRIDGE_TARGETS cypakyr_cykive_bridge)
endif()

# ---------------------------------------------------------------------------
# Umbrella target
# ---------------------------------------------------------------------------
add_library(cypakyr INTERFACE)
add_library(CyPakyr::CyPakyr ALIAS cypakyr)
set_target_properties(cypakyr PROPERTIES EXPORT_NAME CyPakyr)
target_link_libraries(cypakyr INTERFACE cypakyr_vfs cypakyr_packer cypakyr_assets ${CYPAKYR_BRIDGE_TARGETS})

set(CYPAKYR_INSTALL_TARGETS cypakyr_vfs cypakyr_packer cypakyr_assets ${CYPAKYR_BRIDGE_TARGETS} cypakyr)

# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
if(CYPAKYR_BUILD_CLI)
    add_executable(cypakyr_cli cli/main.cpp)
    target_link_libraries(cypakyr_cli PRIVATE CyPakyr::CyPakyr)
    cypakyr_apply_compiler_flags(cypakyr_cli)
    list(APPEND CYPAKYR_INSTALL_TARGETS cypakyr_cli)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(CYPAKYR_BUILD_TESTS)
    function(cypakyr_test NAME)
        add_executable(${NAME} tests/${NAME}.cpp)
        target_link_libraries(${NAME} PRIVATE CyPakyr::CyPakyr)
        target_include_directories(${NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        cypakyr_apply_compiler_flags(${NAME})
        add_test(NAME ${NAME} COMMAND ${NAME})
        set_tests_properties(${NAME} PROPERTIES TIMEOUT 300)
    endfunction()

    if(CYPAKYR_TRACE)
        cypakyr_test(TraceRegression)
        target_link_libraries(TraceRegression PRIVATE CyInsightLib::Trace)
        if(CYPAKYR_INSTALL AND NOT CMAKE_CROSSCOMPILING)
            add_test(NAME TraceInstalledConsumer COMMAND ${CMAKE_COMMAND}
                -DBINARY=${CMAKE_CURRENT_BINARY_DIR} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/trace_package
                -DGENERATOR=${CMAKE_GENERATOR} -DCOMPILER=${CMAKE_CXX_COMPILER}
                -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} -DCONFIG=$<CONFIG>
                -DEXE_SUFFIX=${CMAKE_EXECUTABLE_SUFFIX} "-DDEPENDENCY_PREFIX=${CMAKE_PREFIX_PATH}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/TracePackage.cmake)
        endif()
    endif()
    if(NOT CYPAKYR_TRACE)
        cypakyr_test(TraceDisabled)
    endif()
    cypakyr_test(Contracts)
    cypakyr_test(VfsAndPakRegression)
    cypakyr_test(AsyncIoRegression)
    cypakyr_test(AssetManagerRegression)
    cypakyr_test(SecurityCorruptionRegression)
    if(CYPAKYR_BRIDGE_TARGETS)
        cypakyr_test(BridgesRegression)
        target_link_libraries(BridgesRegression PRIVATE ${CYPAKYR_BRIDGE_TARGETS})
    endif()

    if(CYPAKYR_BUILD_CLI)
        set(trace_reader "")
        if(CYPAKYR_TRACE)
            set(trace_reader "$<TARGET_FILE:TraceRegression>")
        endif()
        add_test(NAME TraceCliSmoke COMMAND ${CMAKE_COMMAND}
            -DCLI=$<TARGET_FILE:cypakyr_cli> -DTRACE_ENABLED=${CYPAKYR_TRACE}
            -DREADER=${trace_reader} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/trace_cli_smoke
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/TraceCliSmoke.cmake)
        add_test(NAME CliSmoke
            COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:cypakyr_cli> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli_smoke
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/CliSmoke.cmake)
    endif()
endif()

if(CYPAKYR_BUILD_ANDROID_APK_TEST)
    if(NOT ANDROID)
        message(FATAL_ERROR "CYPAKYR_BUILD_ANDROID_APK_TEST requires the Android NDK toolchain")
    endif()
    add_library(cypakyr_apktest SHARED tests/android/ApkMountTest.cpp)
    target_link_libraries(cypakyr_apktest PRIVATE CyPakyr::CyPakyr android log)
    cypakyr_apply_compiler_flags(cypakyr_apktest)
endif()

# ---------------------------------------------------------------------------
# Measurements & examples
# ---------------------------------------------------------------------------
if(CYPAKYR_BUILD_MEASUREMENTS)
    add_executable(Measurements tests/Measurements.cpp)
    target_link_libraries(Measurements PRIVATE CyPakyr::CyPakyr)
    target_include_directories(Measurements PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    cypakyr_apply_compiler_flags(Measurements)
    add_test(NAME Measurements COMMAND Measurements)
    set_tests_properties(Measurements PROPERTIES LABELS measurement TIMEOUT 600)
endif()

if(CYPAKYR_BUILD_EXAMPLES)
    foreach(example VfsModsAndPatchPak AsyncRangeStreaming AssetDependenciesAndHotReload)
        add_executable(${example} examples/${example}.cpp)
        target_link_libraries(${example} PRIVATE CyPakyr::CyPakyr)
        cypakyr_apply_compiler_flags(${example})
        if(CYPAKYR_BUILD_TESTS)
            add_test(NAME example_${example} COMMAND ${example})
            set_tests_properties(example_${example} PROPERTIES LABELS example TIMEOUT 120)
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Install & package export
# ---------------------------------------------------------------------------
if(CYPAKYR_INSTALL)
install(TARGETS ${CYPAKYR_INSTALL_TARGETS}
    EXPORT CyPakyrTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
set(CYPAKYR_HEADER_EXCLUDES "")
if(NOT CYPAKYR_ENABLE_CYFOLD)
    list(APPEND CYPAKYR_HEADER_EXCLUDES PATTERN "CyFoldBridge.h" EXCLUDE)
endif()
if(NOT CYPAKYR_ENABLE_CYKIVE)
    list(APPEND CYPAKYR_HEADER_EXCLUDES PATTERN "CyKiveBridge.h" EXCLUDE)
endif()
install(DIRECTORY include/cypakyr DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} ${CYPAKYR_HEADER_EXCLUDES})
install(EXPORT CyPakyrTargets
    NAMESPACE CyPakyr::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyPakyr
)
configure_package_config_file(
    cmake/CyPakyrConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/CyPakyrConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyPakyr
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/CyPakyrConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/CyPakyrConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/CyPakyrConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyPakyr
)
install(FILES third_party/licenses/CyInsightLib.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/CyPakyr/licenses)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/CyPakyr OPTIONAL)
install(DIRECTORY Documentation/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/CyPakyr/Documentation
    OPTIONAL
)
endif()
