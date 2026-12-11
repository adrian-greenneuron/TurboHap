#pragma once
#include "CpuIdentity.hpp"
#include <cpuid.h>

namespace turbohap_probe {
// This probe is built for the x86-64 baseline in both the launcher and CMake.
struct X86Features {
    std::string model = "unknown", identity = "unknown", tokens;
    bool detected = false, avx2 = false, generic_avx2 = false, v3 = false, v4 = false;
    bool vbmi = false, vp2intersect = false;
};

inline X86Features linux_x86_features() {
    X86Features host;
    unsigned a, b, c, d;
    if (!__get_cpuid(0, &a, &b, &c, &d)) return host;
    char vendor[13]{};
    std::memcpy(vendor, &b, 4);
    std::memcpy(vendor + 4, &d, 4);
    std::memcpy(vendor + 8, &c, 4);
    if (!__get_cpuid(1, &a, &b, &c, &d)) return host;
    host.model = x86_model(vendor, a, host.identity);
    host.detected = true;
    const unsigned leaf1 = c;
    unsigned state = 0;
    if ((leaf1 & (bit_XSAVE | bit_OSXSAVE | bit_AVX)) == (bit_XSAVE | bit_OSXSAVE | bit_AVX)) {
        unsigned high;
        __asm__("xgetbv" : "=a"(state), "=d"(high) : "c"(0));
    }
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return host;
    host.tokens = x86_features(state, b, c, d);
    host.avx2 = (state & 6) == 6 && (b & bit_AVX2);
    // Both compilers also enable these instructions under -march=x86-64 -mavx2.
    constexpr unsigned floor = bit_SSE3 | bit_SSSE3 | bit_SSE4_1 | bit_SSE4_2 | bit_POPCNT;
    host.generic_avx2 = host.avx2 && (leaf1 & floor) == floor;
    if (host.generic_avx2) host.tokens += " avx2-target";
    const unsigned leaf7 = b;
    const bool zmm = (state & 0xe6) == 0xe6 && (b & bit_AVX512F);
    host.vbmi = zmm && (c & (1u << 1));
    host.vp2intersect = zmm && (d & (1u << 8));
    host.v3 = __get_cpuid(0x80000001u, &a, &b, &c, &d) && x86_v3(state, leaf1, leaf7, c);
    constexpr unsigned wide = bit_AVX512F | bit_AVX512DQ | bit_AVX512CD | bit_AVX512BW | bit_AVX512VL;
    host.v4 = host.v3 && zmm && (leaf7 & wide) == wide;
    if (host.v3) host.tokens += " x86-64-v3";
    if (host.v4) host.tokens += " x86-64-v4";
    return host;
}
}
