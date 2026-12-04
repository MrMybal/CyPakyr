# cmake -DSRC=<file> -DDST=<directory> -P CyPakyrCopyRuntime.cmake
# Copies a runtime DLL next to an executable. Several executables of one build copy the same DLL into the same
# directory, possibly at the same time (parallel links): a copy refused because another one holds the file is
# retried, and the step succeeds as soon as the destination holds the same bytes.
cmake_minimum_required(VERSION 3.21)
get_filename_component(_name "${SRC}" NAME)
set(_dst "${DST}/${_name}")
foreach(_attempt RANGE 1 20)
    file(COPY_FILE "${SRC}" "${_dst}" ONLY_IF_DIFFERENT RESULT _result)
    if(_result STREQUAL "0")
        return()
    endif()
    if(EXISTS "${_dst}")
        file(SHA256 "${SRC}" _want)
        file(SHA256 "${_dst}" _have)
        if(_want STREQUAL _have)
            return()
        endif()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)
endforeach()
message(FATAL_ERROR "cannot copy ${SRC} to ${DST}: ${_result}")
