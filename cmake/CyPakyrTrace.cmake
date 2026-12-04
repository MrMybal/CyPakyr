# One runtime shared with the host application; never instrument dependency sources.
option(CYPAKYR_TRACE "Instrument CyPakyr with CyInsightLib" OFF)
option(CYPAKYR_TRACE_FETCH "Fetch pinned CyInsightLib if no common target/package is available" ON)

if(CYPAKYR_TRACE)
    if(NOT TARGET CyInsightLib::CyInsightLib)
        find_package(CyInsightLib 0.1.1 CONFIG QUIET)
    endif()
    if(NOT TARGET CyInsightLib::CyInsightLib)
        if(NOT CYPAKYR_TRACE_FETCH)
            message(FATAL_ERROR "CYPAKYR_TRACE needs CyInsightLib. Provide its target/package or enable CYPAKYR_TRACE_FETCH.")
        endif()
        include(FetchContent)
        FetchContent_Declare(CyInsightLib
            GIT_REPOSITORY https://github.com/MrMybal/CyInsightLib.git
            GIT_TAG bc844721f2c1be0d037cc506be4f7d0d921329a4 # v0.1.1
            GIT_SUBMODULES "")
        function(cypakyr_provide_insight)
            set(BUILD_SHARED_LIBS ON)
            set(CYINSIGHTLIB_ENABLED ON)
            set(CYINSIGHTLIB_BUILD_TESTS OFF)
            set(CYINSIGHTLIB_BUILD_EXAMPLE OFF)
            set(CYINSIGHTLIB_BUILD_BENCHMARK OFF)
            # Export the common package with instrumented CyPakyr installations.
            set(CYINSIGHTLIB_INSTALL ${CYPAKYR_INSTALL})
            FetchContent_MakeAvailable(CyInsightLib)
        endfunction()
        cypakyr_provide_insight()
    endif()
endif()

# CyInsightLib's macros name their locals with __COUNTER__, which Clang 23 reports under -Wpedantic as a C2y
# extension: cypakyr_apply_compiler_flags turns the warning off, after -Wpedantic, when the compiler knows it
# (never under clang-cl, whose /W4 does not enable it).
set(CYPAKYR_TRACE_WARNING_OFF "")
if(CYPAKYR_TRACE AND NOT MSVC)
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag(-Wc2y-extensions CYPAKYR_HAS_WC2Y_EXTENSIONS)
    if(CYPAKYR_HAS_WC2Y_EXTENSIONS)
        set(CYPAKYR_TRACE_WARNING_OFF -Wno-c2y-extensions)
    endif()
endif()

function(cypakyr_apply_trace target)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src")
    target_compile_definitions(${target} PRIVATE CYPAKYR_TRACE_ENABLED=$<BOOL:${CYPAKYR_TRACE}>)
    if(CYPAKYR_TRACE)
        target_link_libraries(${target} PRIVATE CyInsightLib::CyInsightLib)
        get_target_property(kind ${target} TYPE)
        get_target_property(runtime_kind CyInsightLib::CyInsightLib TYPE)
        if(WIN32 AND (kind STREQUAL "EXECUTABLE" OR kind STREQUAL "SHARED_LIBRARY")
                AND runtime_kind STREQUAL "SHARED_LIBRARY")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -DSRC=$<TARGET_FILE:CyInsightLib::CyInsightLib>
                    -DDST=$<TARGET_FILE_DIR:${target}>
                    -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CyPakyrCopyRuntime.cmake"
                VERBATIM)
        endif()
    endif()
endfunction()
