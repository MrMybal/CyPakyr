# One runtime shared with the host application; never instrument dependency sources.
option(CYPAKYR_TRACE "Instrument CyPakyr with CyInsightLib" OFF)
option(CYPAKYR_TRACE_FETCH "Fetch pinned CyInsightLib if no common target/package is available" ON)

if(CYPAKYR_TRACE)
    if(NOT TARGET CyInsightLib::CyInsightLib)
        find_package(CyInsightLib 0.1.0 CONFIG QUIET)
    endif()
    if(NOT TARGET CyInsightLib::CyInsightLib)
        if(NOT CYPAKYR_TRACE_FETCH)
            message(FATAL_ERROR "CYPAKYR_TRACE needs CyInsightLib. Provide its target/package or enable CYPAKYR_TRACE_FETCH.")
        endif()
        include(FetchContent)
        FetchContent_Declare(CyInsightLib
            GIT_REPOSITORY https://github.com/MrMybal/CyInsightLib.git
            GIT_TAG fc67532b4e4d4a848820e537b594ccb003ef3895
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
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:CyInsightLib::CyInsightLib> $<TARGET_FILE_DIR:${target}>
                VERBATIM)
        endif()
    endif()
endfunction()
