cmake_minimum_required(VERSION 3.16)
project(LinuxCompilerProbe LANGUAGES CXX)
if(NOT TURBOHAP_TIER STREQUAL "distribution")
    if(NOT TURBOHAP_TIER MATCHES "^(Clang|GNU)-([0-9]+[.][0-9]+[.][0-9]+)$")
        message(FATAL_ERROR "Invalid compiler preference: ${TURBOHAP_TIER}")
    endif()
    set(expected_id "${CMAKE_MATCH_1}")
    set(expected_version "${CMAKE_MATCH_2}")
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL expected_id OR NOT CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL expected_version)
        message(FATAL_ERROR "Expected ${expected_id} ${expected_version}")
    endif()
endif()
find_package(OpenMP REQUIRED COMPONENTS CXX)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(llvm_omp FALSE)
    foreach(lib IN LISTS OpenMP_CXX_LIBRARIES)
        get_filename_component(name "${lib}" NAME)
        if(name MATCHES "^libomp\\.so($|\\.)")
            set(llvm_omp TRUE)
        elseif(name MATCHES "^lib(gomp|iomp5)\\.")
            message(FATAL_ERROR "Unexpected OpenMP runtime: ${lib}")
        endif()
    endforeach()
    if(NOT llvm_omp)
        message(FATAL_ERROR "LLVM libomp is required for this recipe")
    endif()
endif()
include(CheckCXXSourceRuns)
set(CMAKE_REQUIRED_FLAGS "-std=c++17 -O3 -funroll-loops -flto -ffp-contract=off")
if(NOT FINDHAP_PORTABLE_BUILD)
    string(APPEND CMAKE_REQUIRED_FLAGS " -march=native")
endif()
if(TURBOHAP_PROBE_SPARK AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    string(APPEND CMAKE_REQUIRED_FLAGS " -mtune=generic")
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DTURBOHAP_PROBE_SPARK=1)
endif()
set(CMAKE_REQUIRED_LIBRARIES OpenMP::OpenMP_CXX)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    list(APPEND CMAKE_REQUIRED_LIBRARIES stdc++fs)
endif()
unset(recipe_runs CACHE)
check_cxx_source_runs([=[
    #if defined(TURBOHAP_PROBE_SPARK)
    #include <arm_neon.h>
    #endif
    #ifndef _OPENMP
    #error OpenMP language support is required
    #endif
    #include <charconv>
    #include <filesystem>
    #include <omp.h>
    int main() {
        char buffer[16];
        int count = 0;
        #pragma omp parallel reduction(+:count) num_threads(2)
        {
            int thread = omp_get_thread_num() + 1;
            #if defined(TURBOHAP_PROBE_SPARK)
            thread = vgetq_lane_s32(vdupq_n_s32(thread), 0);
            #endif
            count += thread;
        }
        return std::filesystem::current_path().empty() || std::to_chars(buffer, buffer + sizeof buffer, count).ec != std::errc{} || count < 1;
    }
]=] recipe_runs)
if(NOT recipe_runs EQUAL 1)
    message(FATAL_ERROR "Linux C++/OpenMP/LTO probe failed")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/compiler-id.txt" "${CMAKE_CXX_COMPILER_ID}\n")
