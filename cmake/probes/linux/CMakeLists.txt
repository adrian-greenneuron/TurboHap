cmake_minimum_required(VERSION 3.16)
project(NativeClangProbe LANGUAGES CXX)
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Expected LLVM Clang")
endif()
find_package(OpenMP REQUIRED COMPONENTS CXX)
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
include(CheckCXXSourceRuns)
set(CMAKE_REQUIRED_FLAGS "-std=c++17 -O3 -march=native -funroll-loops -flto -ffp-contract=off")
if(TURBOHAP_PROBE_SPARK)
    string(APPEND CMAKE_REQUIRED_FLAGS " -mtune=generic")
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -DTURBOHAP_PROBE_SPARK=1)
endif()
set(CMAKE_REQUIRED_LIBRARIES OpenMP::OpenMP_CXX)
unset(recipe_runs CACHE)
check_cxx_source_runs([=[
    #if defined(TURBOHAP_PROBE_SPARK)
    #include <arm_neon.h>
    #endif
    #include <charconv>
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
        return std::to_chars(buffer, buffer + sizeof buffer, count).ec != std::errc{} || count < 1;
    }
]=] recipe_runs)
if(NOT recipe_runs EQUAL 1)
    message(FATAL_ERROR "Native Clang/OpenMP/LTO probe failed")
endif()
