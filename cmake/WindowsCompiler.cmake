# The desktop launcher can also be configured on its own.
function(ps3_select_compiler)
    if(NOT CMAKE_HOST_WIN32)
        return()
    endif()
    # Configure new trees using the same verified driver as the packaged builder.
    if(NOT Python3_EXECUTABLE AND EXISTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/python/python.exe")
        set(Python3_EXECUTABLE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/python/python.exe")
    endif()
    find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/ps3native/llvm.py"
        OUTPUT_VARIABLE llvm_bin OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(Python3_EXECUTABLE "${Python3_EXECUTABLE}" PARENT_SCOPE)
    set(ENV{PATH} "${llvm_bin};$ENV{PATH}")
    foreach(lang IN LISTS ARGN)
        set(CMAKE_${lang}_COMPILER "${llvm_bin}/clang-cl.exe" CACHE FILEPATH "Pinned Clang driver" FORCE)
    endforeach()
endfunction()

function(ps3_verify_compiler)
    if(NOT WIN32)
        return()
    endif()
    file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../deps.lock.json" pins)
    string(JSON llvm_version GET "${pins}" llvm version)
    foreach(lang IN LISTS ARGN)
        if(NOT CMAKE_${lang}_COMPILER_ID STREQUAL "Clang" OR
           NOT CMAKE_${lang}_COMPILER_VERSION VERSION_EQUAL llvm_version OR
           NOT CMAKE_${lang}_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            message(FATAL_ERROR "Use Ninja with clang-cl ${llvm_version} and the Windows SDK. Reconfigure old builds with --fresh.")
        endif()
    endforeach()
endfunction()
