set(turbohap_recipe_reason "toolchain default")
set(turbohap_auto_x86_v3 FALSE)
if(turbohap_native_request AND turbohap_can_probe_host AND NOT turbohap_explicit_flags AND NOT turbohap_explicit_target
        AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND turbohap_host_features STREQUAL "unknown"
        AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|arm64|aarch64)$")
    message(FATAL_ERROR "Host capability discovery failed. Check execution of the CMake host probe before using automatic CPU selection.")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$"
        AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$"
        AND turbohap_can_probe_host AND turbohap_native_request
        AND NOT turbohap_explicit_flags AND NOT turbohap_explicit_target
        AND turbohap_host_model STREQUAL "unknown"
        AND " ${turbohap_host_features} " MATCHES " x86-64-v3 "
        AND FINDHAP_DEFAULT_RELEASE_FLAGS MATCHES "(^| )-march=native( |$)")
    set(tiers x86-64-v3)
    if(" ${turbohap_host_features} " MATCHES " x86-64-v4 ")
        list(PREPEND tiers x86-64-v4)
    endif()
    foreach(tier IN LISTS tiers)
        string(REPLACE "-march=native" "-march=${tier}" candidate "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
        turbohap_check_x86_rematch("${candidate}" tier_linked)
        if(tier_linked)
            set(turbohap_auto_x86_v3 TRUE) # At least the complete v3 feature set
            set(FINDHAP_DEFAULT_RELEASE_FLAGS "${candidate}")
            set(turbohap_recipe_reason "${tier} selected for an unrecognised processor after CPU, OS and link checks")
            break()
        endif()
    endforeach()
endif()
# A VM can expose AVX2 while masking MOVBE or BMI2. If native targeting
# fails, retry the precise compiler target supported by its other CPUID bits.
if(turbohap_native_request AND turbohap_can_probe_host AND NOT turbohap_explicit_flags AND NOT turbohap_explicit_target
        AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$"
        AND turbohap_host_model STREQUAL "unknown" AND NOT turbohap_auto_x86_v3
        AND " ${turbohap_host_features} " MATCHES " avx2-target ")
    turbohap_check_x86_rematch("${FINDHAP_DEFAULT_RELEASE_FLAGS}" native_rematch_ok)
    if(NOT native_rematch_ok)
        string(REPLACE "-march=native" "-march=x86-64 -mavx2" candidate "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
        turbohap_check_x86_rematch("${candidate}" avx2_linked)
        if(NOT avx2_linked)
            message(FATAL_ERROR "Host exposes AVX2 but native and generic matching kernels failed to link. Check the compiler and OpenMP.")
        endif()
        set(FINDHAP_DEFAULT_RELEASE_FLAGS "${candidate}")
        set(turbohap_auto_x86_avx2 TRUE)
    endif()
endif()
# Older CPUs may be unknown to the compiler as well as to TurboHap.
# Retain native tuning when it links. If there is no AVX2 matching path to
# lose, an explicitly linked x86-64 baseline remains a valid configuration.
if(turbohap_native_request AND turbohap_can_probe_host AND NOT turbohap_explicit_flags AND NOT turbohap_explicit_target
        AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$"
        AND turbohap_host_model STREQUAL "unknown" AND NOT " ${turbohap_host_features} " MATCHES " avx2 "
        AND FINDHAP_DEFAULT_RELEASE_FLAGS MATCHES "(^| )-march=native( |$)")
    set(baseline_probe "#include <omp.h>\nint main() { return omp_get_max_threads(); }")
    turbohap_check_recipe("${FINDHAP_DEFAULT_RELEASE_FLAGS}" "${baseline_probe}" native_baseline_ok)
    if(NOT native_baseline_ok)
        string(REPLACE "-march=native" "-march=x86-64" candidate "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
        turbohap_check_recipe("${candidate}" "${baseline_probe}" baseline_linked)
        if(NOT baseline_linked)
            message(FATAL_ERROR "Neither the native nor x86-64 baseline target could link OpenMP. Check the compiler and OpenMP runtime.")
        endif()
        set(FINDHAP_DEFAULT_RELEASE_FLAGS "${candidate}")
        set(turbohap_auto_x86_baseline TRUE)
        set(turbohap_recipe_reason "baseline x86-64 host; native target failed and x86-64 linked with OpenMP")
    endif()
endif()
set(turbohap_arm_test [=[
    #include "population_segment.hpp"
    #if !defined(__ARM_NEON)
    #error This recipe requires ARM64 NEON
    #endif
    #include <omp.h>
    int main(int argc, char**) {
        int8_t raw[64]{}, segment[64]{};
        raw[0] = static_cast<int8_t>(argc);
        int result = findhap_population::normalise(raw, segment, 64) + omp_get_max_threads();
        #if FINDHAP_POP_FINAL_SCAN_NEON
        int fills[64]{}, count = 0;
        result += findhap_population::final_fill_positions(raw, segment, 64, fills, count);
        #endif
        return result;
    }
]=])
# Pick a generic Arm ISA by the features Linux exposes. Check the compiler's
# resulting feature macros as well as linking the inference and OpenMP code.
if(turbohap_can_probe_host AND turbohap_native_request AND NOT turbohap_explicit_flags AND NOT turbohap_explicit_target
        AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$"
        AND turbohap_host_model STREQUAL "unknown" AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    if(NOT " ${turbohap_host_features} " MATCHES " neon ")
        message(FATAL_ERROR "Cannot establish the Linux Arm64 FP/NEON execution requirements. Check host capability discovery.")
    endif()
    set(targets "")
    if(" ${turbohap_host_features} " MATCHES " sve2 ")
        if(" ${turbohap_host_features} " MATCHES " lse ")
            list(APPEND targets "armv8-a+sve2+lse")
        endif()
        list(APPEND targets "armv8-a+sve2+nolse")
    endif()
    if(" ${turbohap_host_features} " MATCHES " lse ")
        list(APPEND targets "armv8-a+lse")
    endif()
    if(NOT targets)
        list(APPEND targets "armv8-a")
    endif()
    list(GET targets 0 preferred)
    foreach(target IN LISTS targets)
        set(feature_check "")
        if(target MATCHES "sve2")
            string(APPEND feature_check "#ifndef __ARM_FEATURE_SVE2\n#error SVE2 target unavailable\n#endif\n")
        endif()
        if(target MATCHES "[+]lse")
            string(APPEND feature_check "#ifndef __ARM_FEATURE_ATOMICS\n#error LSE target unavailable\n#endif\n")
        elseif(NOT " ${turbohap_host_features} " MATCHES " lse ")
            string(APPEND feature_check "#ifdef __ARM_FEATURE_ATOMICS\n#error LSE unavailable on this host\n#endif\n")
        endif()
        string(REPLACE "-march=native" "-march=${target}" candidate "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
        turbohap_check_recipe("${candidate}" "${feature_check}${turbohap_arm_test}" arm_linked)
        if(arm_linked)
            set(FINDHAP_DEFAULT_RELEASE_FLAGS "${candidate}")
        elseif(target STREQUAL preferred)
            turbohap_check_recipe("${FINDHAP_DEFAULT_RELEASE_FLAGS}" "${feature_check}${turbohap_arm_test}" arm_linked)
        endif()
        if(arm_linked)
            set(turbohap_generic_arm_target "${target}")
            break()
        endif()
    endforeach()
    if(NOT turbohap_generic_arm_target)
        message(FATAL_ERROR "Eligible Arm targets (${targets}) and native failed the NEON/OpenMP or ISA link check. Check the compiler and OpenMP runtime.")
    endif()
    if(NOT turbohap_generic_arm_target STREQUAL preferred)
        message(STATUS "TurboHap: preferred ${preferred} did not link; using accelerated ${turbohap_generic_arm_target}.")
    endif()
    set(turbohap_recipe_reason "unrecognised Arm64 processor; linked ${turbohap_generic_arm_target} workload")
endif()
# The same qualified Spark toolchain can be selected automatically or through CXX.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
        AND (FINDHAP_AUTO_SPARK_CLANG STREQUAL CMAKE_CXX_COMPILER OR
             ((CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL "22.1.8" OR CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL "20.1.2")
              AND "omp" IN_LIST OpenMP_CXX_LIB_NAMES))
        AND turbohap_native_request AND turbohap_host_model STREQUAL "gb10" AND NOT turbohap_explicit_flags
        AND NOT CMAKE_CXX_FLAGS MATCHES "(^| )-(mtune|march|mcpu)=")
    string(APPEND FINDHAP_DEFAULT_RELEASE_FLAGS " -mtune=generic")
    set(turbohap_recipe_reason "native DGX Spark; generic Clang scheduling and LLVM OpenMP")
endif()
if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$" AND
        (NOT CMAKE_OSX_ARCHITECTURES OR CMAKE_OSX_ARCHITECTURES STREQUAL "arm64"))
    if(turbohap_explicit_flags)
        set(selected "${FINDHAP_RELEASE_FLAGS}")
    else()
        set(selected "${FINDHAP_DEFAULT_RELEASE_FLAGS}")
    endif()
    turbohap_check_recipe("${selected}" "${turbohap_arm_test}" recipe_ok)
    if(recipe_ok)
        set(turbohap_recipe_reason "selected ARM64 recipe linked with NEON and OpenMP")
    elseif(turbohap_explicit_flags OR turbohap_mac_engine_required)
        message(FATAL_ERROR "The requested Apple ARM64 recipe could not link the NEON and OpenMP probe. See the CMake configure log.")
    else()
        # Older toolchains may lack either a CPU spelling or the matching LTO linker.
        set(cpu_flags "")
        if(turbohap_native_request AND NOT CMAKE_CXX_FLAGS MATCHES "(^| )-(march|mcpu)=")
            if(turbohap_apple_cpu AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                list(APPEND cpu_flags "-mcpu=${turbohap_apple_cpu}" "-mcpu=native")
            else()
                list(APPEND cpu_flags "-mcpu=native")
                if(turbohap_apple_cpu)
                    list(APPEND cpu_flags "-mcpu=${turbohap_apple_cpu}")
                endif()
            endif()
        endif()
        list(APPEND cpu_flags "baseline")
        foreach(target IN LISTS cpu_flags)
            if(target STREQUAL "baseline")
                set(cpu_flag "")
            else()
                set(cpu_flag "${target} ")
            endif()
            foreach(lto "-flto " "without-lto")
                set(flags "-O3 ${cpu_flag}-funroll-loops ")
                if(NOT lto STREQUAL "without-lto")
                    string(APPEND flags "${lto}")
                endif()
                string(APPEND flags "-ffp-contract=off")
                if(flags STREQUAL selected)
                    continue()
                endif()
                turbohap_check_recipe("${flags}" "${turbohap_arm_test}" recipe_ok)
                if(recipe_ok)
                    set(FINDHAP_DEFAULT_RELEASE_FLAGS "${flags}")
                    set(turbohap_recipe_reason "original recipe failed to link; selected ${target} ${lto}")
                    set(FINDHAP_QUALIFIED_APPLE_M4 FALSE)
                    break()
                endif()
            endforeach()
            if(recipe_ok)
                break()
            endif()
        endforeach()
        if(NOT recipe_ok)
            message(FATAL_ERROR "Apple ARM64 baseline failed to link NEON and OpenMP. Check the SDK, native compiler and OpenMP runtime in MACOS.md.")
        endif()
    endif()
    if(turbohap_mac_engine_enabled)
        string(APPEND turbohap_recipe_reason "; shared Apple Silicon engine")
    endif()
endif()
