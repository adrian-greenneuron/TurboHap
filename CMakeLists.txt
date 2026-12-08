cmake_minimum_required(VERSION 3.16)
include(cmake/LinuxCompiler.cmake)
project(TurboHap VERSION 1.9.0 LANGUAGES CXX)
turbohap_report_linux_compiler()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
    # In GCC 8, the C++17 filesystem implementation is a separate archive.
    link_libraries(stdc++fs)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(cmake/CpuDetection.cmake)
set(turbohap_native_request ${turbohap_can_probe_host})
set(turbohap_explicit_flags FALSE)
if(DEFINED FINDHAP_RELEASE_FLAGS AND NOT FINDHAP_RELEASE_FLAGS STREQUAL FINDHAP_LAST_AUTO_FLAGS)
    set(turbohap_explicit_flags TRUE)
elseif(DEFINED CMAKE_CXX_FLAGS_RELEASE AND NOT DEFINED FINDHAP_RELEASE_FLAGS)
    string(STRIP "${CMAKE_CXX_FLAGS_RELEASE_INIT}" init_flags)
    if(NOT CMAKE_CXX_FLAGS_RELEASE STREQUAL init_flags)
        set(FINDHAP_RELEASE_FLAGS "${CMAKE_CXX_FLAGS_RELEASE}")
        set(turbohap_explicit_flags TRUE)
    endif()
endif()
string(STRIP "${CMAKE_CXX_COMPILER_ARG1} ${CMAKE_CXX_FLAGS}" turbohap_common_flags)
set(turbohap_user_target_flags "${turbohap_common_flags}")
if(turbohap_explicit_flags)
    string(APPEND turbohap_user_target_flags " ${FINDHAP_RELEASE_FLAGS}")
endif()
turbohap_check_target_flags("${turbohap_user_target_flags}" turbohap_explicit_target)
if(turbohap_explicit_flags OR turbohap_explicit_target)
    set(turbohap_native_request FALSE)
    string(TOUPPER "${FINDHAP_MAC_COHORT_PROFILE}" turbohap_requested_mac_profile)
    if(turbohap_can_probe_host AND (turbohap_user_target_flags MATCHES "(^| )-(march|mcpu)=native( |$)"
          OR (turbohap_requested_mac_profile MATCHES "^(ON|TRUE|YES|Y|1)$" AND turbohap_apple_cpu AND
              turbohap_user_target_flags MATCHES "(^| )-mcpu=${turbohap_apple_cpu}( |$)")))
        set(turbohap_native_request TRUE)
    endif()
endif()
include(cmake/MacOSDefaults.cmake)

if(NOT turbohap_can_probe_host OR turbohap_explicit_target)
    string(REPLACE "${turbohap_default_cpu_flag} " "" FINDHAP_DEFAULT_RELEASE_FLAGS "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
endif()
if(FINDHAP_PORTABLE_BUILD AND turbohap_user_target_flags MATCHES "(^| )-(march|mcpu|mtune)=")
    message(FATAL_ERROR "A portable build uses the toolchain baseline. Use a fresh build directory without CPU tuning flags, or turn off FINDHAP_PORTABLE_BUILD for an explicit CPU target.")
endif()
if(NOT turbohap_can_probe_host AND turbohap_user_target_flags MATCHES "(^| )-(march|mcpu|mtune)=native( |$)")
    message(FATAL_ERROR "A cross or portable build needs a declared target; native tuning would describe the build machine.")
endif()
# Validate all configurations the generator can build (including Debug on
# multi-config generators), before using any optional ISA in a recipe.
set(turbohap_enabled_configs ${CMAKE_CONFIGURATION_TYPES} ${CMAKE_BUILD_TYPE})
list(REMOVE_DUPLICATES turbohap_enabled_configs)
foreach(config IN LISTS turbohap_enabled_configs)
    string(TOUPPER "${config}" key)
    turbohap_check_target_flags("${CMAKE_CXX_FLAGS_${key}}" config_has_target)
    if((CMAKE_CROSSCOMPILING OR FINDHAP_PORTABLE_BUILD) AND CMAKE_CXX_FLAGS_${key} MATCHES "(^| )-(march|mcpu|mtune)=native( |$)")
        message(FATAL_ERROR "A cross or portable build needs an explicit target for ${config}")
    endif()
endforeach()
find_package(OpenMP REQUIRED)
include(CMakePushCheckState)
include(CheckCXXSourceCompiles)
cmake_push_check_state(RESET)
set(CMAKE_REQUIRED_LIBRARIES OpenMP::OpenMP_CXX)
unset(turbohap_openmp_language CACHE)
check_cxx_source_compiles([=[
    #ifndef _OPENMP
    #error OpenMP language support is required
    #endif
    #include <omp.h>
    int main() {
        int workers = 0;
        #pragma omp parallel reduction(+:workers)
        workers += omp_get_thread_num() + 1;
        return workers == 0;
    }
]=] turbohap_openmp_language)
cmake_pop_check_state()
if(NOT turbohap_openmp_language)
    message(FATAL_ERROR "The selected OpenMP flags and runtime must enable C++ OpenMP directives")
endif()
include(cmake/PhaseBufferDefaults.cmake)
include(cmake/MacCohortProfile.cmake)
include(cmake/SelectCpuRecipe.cmake)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    if(NOT turbohap_explicit_flags)
        set(FINDHAP_RELEASE_FLAGS "${FINDHAP_DEFAULT_RELEASE_FLAGS}" CACHE STRING "Release optimisation flags" FORCE)
        set(FINDHAP_LAST_AUTO_FLAGS "${FINDHAP_RELEASE_FLAGS}" CACHE INTERNAL "Last automatically selected flags")
    endif()
    set(CMAKE_CXX_FLAGS_RELEASE "${FINDHAP_RELEASE_FLAGS}")
    # All supported configurations must round intermediate products separately.
    # Preserve the original qualified Release command when it already does so.
    foreach(config IN LISTS turbohap_enabled_configs)
        string(TOUPPER "${config}" key)
        set(flags "${turbohap_common_flags} ${CMAKE_CXX_FLAGS_${key}}")
        separate_arguments(options NATIVE_COMMAND "${flags}")
        set(contraction "")
        foreach(option IN LISTS options)
            if(option MATCHES "^-ffp-contract=(.+)$")
                set(contraction "${CMAKE_MATCH_1}")
            elseif(option MATCHES "^(-Ofast|-ffast-math|-funsafe-math-optimizations|-fassociative-math|-ffinite-math-only|-ffp-model=(fast|aggressive))$")
                message(FATAL_ERROR "${config}: ${option} is incompatible with TurboHap's numerical output contract")
            endif()
        endforeach()
        if(NOT contraction STREQUAL "off")
            string(APPEND CMAKE_CXX_FLAGS_${key} " -ffp-contract=off")
        endif()
    endforeach()
endif()


# C++17 support alone does not guarantee a linked floating-point overload.
function(findhap_probe_float_format)
    include(CheckCXXSourceCompiles)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    check_cxx_source_compiles([=[
        #include <charconv>
        int main(int argc, char**) {
            char digits[16];
            auto result = std::to_chars(digits, digits + sizeof digits,
                static_cast<double>(argc), std::chars_format::fixed, 5);
            return static_cast<int>(result.ec);
        }
    ]=] FINDHAP_HAS_FLOAT_TO_CHARS)
endfunction()
findhap_probe_float_format()
if(FINDHAP_HAS_FLOAT_TO_CHARS)
    add_compile_definitions(FINDHAP_HAS_FLOAT_TO_CHARS=1)
else()
    add_compile_definitions(FINDHAP_HAS_FLOAT_TO_CHARS=0)
endif()

if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
    include(CMakePushCheckState)
    include(CheckCXXSourceCompiles)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_LIBRARIES ${OpenMP_CXX_LIBRARIES})
    check_cxx_source_compiles("extern \"C\" void kmp_set_blocktime(int);
        extern \"C\" int kmp_get_blocktime();
        int main() { kmp_set_blocktime(1); return kmp_get_blocktime(); }" FINDHAP_HAS_KMP_BLOCKTIME)
    cmake_pop_check_state()
    if(FINDHAP_HAS_KMP_BLOCKTIME)
        add_compile_definitions(FINDHAP_HAVE_KMP_BLOCKTIME=1)
    endif()
endif()
option(FINDHAP_MODERN_STDOUT_DEFAULT "Use modern STDOUT by default; public source packages must set this OFF" OFF)
if(FINDHAP_MODERN_STDOUT_DEFAULT)
    add_compile_definitions(FINDHAP_MODERN_STDOUT_DEFAULT=1)
else()
    add_compile_definitions(FINDHAP_MODERN_STDOUT_DEFAULT=0)
endif()
if(FINDHAP_MMAP_PHASE_BUFFERS)
    if(NOT UNIX)
        message(FATAL_ERROR "FINDHAP_MMAP_PHASE_BUFFERS requires POSIX anonymous mappings")
    endif()
    add_compile_definitions(FINDHAP_MMAP_PHASE_BUFFERS=1)
endif()
if(FINDHAP_MAC_MEMORY_DEFAULTS)
    # One directory-level marker reaches the launcher and all four engines.
    # Individual feature overrides win.
    add_compile_definitions(FINDHAP_MAC_MEMORY_DEFAULTS=1)
    message(STATUS "TurboHap: native Apple Silicon memory defaults")
endif()
option(FINDHAP_LIGHT_PROFILE "Build coarse phase diagnostics (not for benchmark timing)" OFF)
option(FINDHAP_WORKLOAD_OPTIMISATIONS "Use the qualified workload profile on native Linux DGX Spark" ON)
set(FINDHAP_ENGINE_SOURCE src/findhap.cpp)
if(FINDHAP_LIGHT_PROFILE)
    add_compile_definitions(FINDHAP_PROFILE=1 FINDHAP_LIGHT_PROFILE=1)
endif()
# Resolve qualified ARM profiles at build time. GCC13 recognises V2 but not
# GB10, so native Linux Spark builds also use the exact firmware product ID.
# This selects code paths only; it does not select or bind execution cores.
get_directory_property(turbohap_before_profile COMPILE_DEFINITIONS)
if(FINDHAP_QUALIFIED_APPLE_M4)
    add_compile_definitions(FINDHAP_NATIVE_APPLE_M4PRO=1)
endif()
include(cmake/NativeProfile.cmake)
get_directory_property(turbohap_native_definitions COMPILE_DEFINITIONS)
# Google Axion and Jetson Orin share matching, storage and output settings.
if("FINDHAP_NATIVE_NEOVERSE_V2=1" IN_LIST turbohap_native_definitions OR
        "FINDHAP_NATIVE_NEOVERSE_N3=1" IN_LIST turbohap_native_definitions OR
        "FINDHAP_NATIVE_TEGRA234=1" IN_LIST turbohap_native_definitions)
    add_compile_definitions(
        FINDHAP_LIBRARY_METADATA=1
        FINDHAP_LIBRARY_ACTIVE_BOUND=1
        FINDHAP_PEDIGREE_VECTOR_BASE=1
        FINDHAP_PEDIGREE_NEON_NEAR=1
        FINDHAP_PEDIGREE_EARLY_REJECT=1
        FINDHAP_PEDIGREE_MASK_BACKEND=4
        FINDHAP_POP_VECTOR_SEGMENT=1
        FINDHAP_POP_COMPRESS_SIGNATURE=1
        FINDHAP_POP_FUSED_VALIDITY=1
        FINDHAP_ORDERED_SCAN_ORDER=2
        FINDHAP_PROGENY_SEGMENT_OWNED=1
        FINDHAP_PEDIGREE_REMATCH=2
        FINDHAP_PACKED_INHERITANCE=1
        FINDHAP_NHAP_STRIDE=16
        FINDHAP_AXION_STD_SNAPSHOT=1
        FINDHAP_AXION_STD_SUGGESTIONS=1
        FINDHAP_LM_WRITEBACK_BATCH_BYTES=134217728
        FINDHAP_PARALLEL_ASSIGNMENT_COUNTS=1
        FINDHAP_PARALLEL_ASSIGNMENT_OUTPUT=1
        FINDHAP_ASYNC_DENSE_OUTPUT=1
        FINDHAP_OVERLAP_CROSSOVERS=1
        FINDHAP_GROUP_HAPFOUND=1
    )
endif()
if(FINDHAP_WORKLOAD_OPTIMISATIONS AND NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
        AND "FINDHAP_NATIVE_GB10=1" IN_LIST turbohap_native_definitions)
    add_compile_definitions(FINDHAP_WORKLOAD_OPTIMISATIONS=1)
endif()
# The linked host probes above qualify Release flags only. Other configurations
# retain their own compiler target and its compile-time ISA checks.
get_directory_property(turbohap_profile_definitions COMPILE_DEFINITIONS)
list(REMOVE_ITEM turbohap_profile_definitions ${turbohap_before_profile})
set_property(DIRECTORY PROPERTY COMPILE_DEFINITIONS "${turbohap_before_profile}")
foreach(def IN LISTS turbohap_profile_definitions)
    if(CMAKE_CONFIGURATION_TYPES)
        add_compile_definitions("$<$<CONFIG:Release>:${def}>")
    elseif(CMAKE_BUILD_TYPE MATCHES "^[Rr][Ee][Ll][Ee][Aa][Ss][Ee]$")
        add_compile_definitions("${def}")
    endif()
endforeach()
set(FINDHAP_INDEX_MIN_LENGTH 16 CACHE STRING "Minimum exact-index segment length")
add_compile_definitions(FINDHAP_INDEX_MIN_LENGTH=${FINDHAP_INDEX_MIN_LENGTH})

add_library(findhap-standard-engine OBJECT ${FINDHAP_ENGINE_SOURCE})
target_compile_definitions(findhap-standard-engine PRIVATE
    FINDHAP_HIGH_MEMORY=1 FINDHAP_ENGINE_NAMESPACE=findhap_standard FINDHAP_ENTRY_POINT=run)
target_link_libraries(findhap-standard-engine PRIVATE OpenMP::OpenMP_CXX)

add_library(findhap-low-memory-engine OBJECT ${FINDHAP_ENGINE_SOURCE})
target_compile_definitions(findhap-low-memory-engine PRIVATE
    FINDHAP_LOW_MEMORY=1 FINDHAP_LOW_MEMORY_PLUS=1
    FINDHAP_ENGINE_NAMESPACE=findhap_low_memory FINDHAP_ENTRY_POINT=run)
target_link_libraries(findhap-low-memory-engine PRIVATE OpenMP::OpenMP_CXX)

# Preserve the original static engines and compile the two independent row
# loops separately for dynamic scheduling. Startup selects the engine once.
add_library(findhap-dynamic-standard-engine OBJECT ${FINDHAP_ENGINE_SOURCE})
target_compile_definitions(findhap-dynamic-standard-engine PRIVATE
    FINDHAP_HIGH_MEMORY=1 FINDHAP_ENGINE_NAMESPACE=findhap_dynamic_standard FINDHAP_ENTRY_POINT=run
    "FINDHAP_ROW_SCHEDULE=dynamic,4")
target_link_libraries(findhap-dynamic-standard-engine PRIVATE OpenMP::OpenMP_CXX)
add_library(findhap-dynamic-low-memory-engine OBJECT ${FINDHAP_ENGINE_SOURCE})
target_compile_definitions(findhap-dynamic-low-memory-engine PRIVATE
    FINDHAP_LOW_MEMORY=1 FINDHAP_LOW_MEMORY_PLUS=1
    FINDHAP_ENGINE_NAMESPACE=findhap_dynamic_low_memory FINDHAP_ENTRY_POINT=run
    "FINDHAP_ROW_SCHEDULE=dynamic,4")
target_link_libraries(findhap-dynamic-low-memory-engine PRIVATE OpenMP::OpenMP_CXX)


# Retain the original executable name for existing workflows.
add_executable(findhap src/launcher.cpp
    $<TARGET_OBJECTS:findhap-standard-engine>
    $<TARGET_OBJECTS:findhap-low-memory-engine>
    $<TARGET_OBJECTS:findhap-dynamic-standard-engine>
    $<TARGET_OBJECTS:findhap-dynamic-low-memory-engine>)
target_link_libraries(findhap PRIVATE OpenMP::OpenMP_CXX)
set(TURBOHAP_VERSION_LABEL "${PROJECT_VERSION}" CACHE STRING "Version label displayed by turbohap-build-info")
execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE TURBOHAP_SOURCE_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT TURBOHAP_SOURCE_COMMIT)
    set(TURBOHAP_SOURCE_COMMIT "archive")
endif()
execute_process(COMMAND git status --porcelain --untracked-files=normal -- . WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE turbohap_git_status ERROR_QUIET)
set(TURBOHAP_SOURCE_DIRTY false)
if(turbohap_git_status)
    set(TURBOHAP_SOURCE_DIRTY true)
endif()
file(GLOB_RECURSE turbohap_identity_files CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/*" "${CMAKE_SOURCE_DIR}/cmake/*")
list(APPEND turbohap_identity_files "${CMAKE_SOURCE_DIR}/CMakeLists.txt")
list(SORT turbohap_identity_files)
set(turbohap_identity "")
foreach(identity_file IN LISTS turbohap_identity_files)
    file(SHA256 "${identity_file}" identity_hash)
    file(RELATIVE_PATH identity_name "${CMAKE_SOURCE_DIR}" "${identity_file}")
    string(APPEND turbohap_identity "${identity_name}:${identity_hash}\n")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${turbohap_identity_files})
string(SHA256 TURBOHAP_SOURCE_SHA256 "${turbohap_identity}")
set(TURBOHAP_OPENMP_NAMES "")
foreach(runtime IN LISTS OpenMP_CXX_LIBRARIES)
    get_filename_component(runtime_name "${runtime}" NAME)
    string(APPEND TURBOHAP_OPENMP_NAMES "${runtime_name} ")
endforeach()
set(turbohap_configurations Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE} ${CMAKE_CONFIGURATION_TYPES})
list(REMOVE_DUPLICATES turbohap_configurations)
foreach(config IN LISTS turbohap_configurations)
    string(TOUPPER "${config}" key)
    set(actual_flags "${turbohap_common_flags} ${CMAKE_CXX_FLAGS_${key}}")
    string(REPLACE "\\" "\\\\" actual_flags "${actual_flags}")
    string(REPLACE "\"" "\\\"" actual_flags "${actual_flags}")
    string(APPEND turbohap_actual_flags "$<$<CONFIG:${config}>:${actual_flags}>")
    set(config_native false)
    if(turbohap_can_probe_host AND (actual_flags MATCHES "(^| )-(march|mcpu)=native( |$)" OR
            (turbohap_apple_cpu AND actual_flags MATCHES "(^| )-mcpu=${turbohap_apple_cpu}( |$)") OR
            (turbohap_host_model STREQUAL "orin" AND actual_flags MATCHES "(^| )-mcpu=cortex-a78ae( |$)")))
        set(config_native true)
    endif()
    if(key STREQUAL "RELEASE")
        set(profile_for_config "${turbohap_profile_reason}")
        set(recipe_for_config "${turbohap_recipe_reason}")
    else()
        set(profile_for_config "compiler-target policy for ${config}; no Release profile applied")
        set(recipe_for_config "configuration-specific compiler flags")
    endif()
    string(APPEND turbohap_actual_profile "$<$<CONFIG:${config}>:${profile_for_config}>")
    string(APPEND turbohap_actual_recipe "$<$<CONFIG:${config}>:${recipe_for_config}>")
    string(APPEND turbohap_actual_native "$<$<CONFIG:${config}>:${config_native}>")
endforeach()
get_directory_property(TURBOHAP_COMPILE_DEFINITIONS COMPILE_DEFINITIONS)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/generated/$<CONFIG>/TurboHapConfigIdentity.hpp" CONTENT
"#pragma once\nnamespace turbohap_build {\ninline constexpr const char* flags = \"${turbohap_actual_flags}\";\ninline constexpr const char* profile_reason = \"${turbohap_actual_profile}\";\ninline constexpr const char* recipe_reason = \"${turbohap_actual_recipe}\";\ninline constexpr const char* features = \"${TURBOHAP_COMPILE_DEFINITIONS}\";\ninline constexpr bool native = ${turbohap_actual_native};\n}\n")
foreach(identity_field turbohap_host_identity turbohap_host_features TURBOHAP_VERSION_LABEL TURBOHAP_OPENMP_NAMES)
    string(REPLACE "\\" "\\\\" ${identity_field} "${${identity_field}}")
    string(REPLACE "\"" "\\\"" ${identity_field} "${${identity_field}}")
endforeach()
configure_file(cmake/BuildIdentity.hpp.in generated/TurboHapBuildIdentity.hpp @ONLY)
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/generated/TurboHapExecutableIdentity.hpp"
    COMMAND ${CMAKE_COMMAND} -DFINDHAP_BINARY=$<TARGET_FILE:findhap>
        -DOUTPUT=${CMAKE_BINARY_DIR}/generated/TurboHapExecutableIdentity.hpp
        -P ${CMAKE_SOURCE_DIR}/cmake/ExecutableIdentity.cmake
    DEPENDS findhap ${CMAKE_SOURCE_DIR}/cmake/ExecutableIdentity.cmake)
add_executable(turbohap-build-info src/build_info_main.cpp
    "${CMAKE_BINARY_DIR}/generated/TurboHapExecutableIdentity.hpp")
foreach(engine standard low-memory dynamic-standard dynamic-low-memory)
    string(REPLACE "-" "_" symbol "${engine}")
    add_library(policy-${engine} OBJECT src/report_kernel_policy.cpp)
    get_target_property(definitions findhap-${engine}-engine COMPILE_DEFINITIONS)
    target_compile_definitions(policy-${engine} PRIVATE ${definitions} TURBOHAP_REPORT_POLICY=report_${symbol})
    target_link_libraries(policy-${engine} PRIVATE OpenMP::OpenMP_CXX)
    target_sources(turbohap-build-info PRIVATE $<TARGET_OBJECTS:policy-${engine}>)
endforeach()
target_include_directories(turbohap-build-info PRIVATE "${CMAKE_BINARY_DIR}/generated" "${CMAKE_BINARY_DIR}/generated/$<CONFIG>")
target_link_libraries(turbohap-build-info PRIVATE OpenMP::OpenMP_CXX)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Native Apple Silicon memory builds use the selected single partition;
    # every other default retains the original source-unit layout.
    target_link_options(findhap PRIVATE "-flto-partition=${FINDHAP_GNU_LTO_PARTITION}")
endif()
install(TARGETS findhap turbohap-build-info RUNTIME DESTINATION bin)
add_executable(turbohap-validate-inputs src/validate_inputs_main.cpp)
target_link_libraries(turbohap-validate-inputs PRIVATE OpenMP::OpenMP_CXX)
install(TARGETS turbohap-validate-inputs RUNTIME DESTINATION bin)
install(FILES LICENSE README.md MACOS.md CITATION.cff CHANGELOG.md SHA256SUMS
    DESTINATION share/doc/turbohap)
install(DIRECTORY docs examples DESTINATION share/doc/turbohap PATTERN "__pycache__" EXCLUDE)

option(BUILD_TESTING "Register the bundled installation check with CTest" ON)
if(BUILD_TESTING)
    enable_testing()
    find_package(Python3 3.8 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME installation_example
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/examples/check_installation.py"
                --binary $<TARGET_FILE:findhap>)
    else()
        message(STATUS "Python 3.8 or newer is needed to run the optional installation check")
    endif()
endif()
