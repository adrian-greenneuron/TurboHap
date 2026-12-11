#pragma once

#include "CpuIdentity.hpp"
#include <fstream>
#include <set>

namespace turbohap_probe {
struct ArmIdentity {
    std::string model;
    std::string description;
};

inline ArmIdentity arm_identity(const std::string& product, const std::string& vendor,
                                std::istream& cpuinfo, std::istream& compatible) {
    // Check all visible cores. A single MIDR cannot identify a mixed-core SoC.
    std::set<std::string> parts, vendors;
    for (std::string line; std::getline(cpuinfo, line);) {
        const auto value = line.find("0x");
        if (value == std::string::npos) continue;
        if (line.compare(0, 8, "CPU part") == 0) parts.insert(line.substr(value));
        if (line.compare(0, 15, "CPU implementer") == 0) vendors.insert(line.substr(value));
    }
    ArmIdentity identity{"unknown", product.empty() ? "Linux arm64" : product};
    if (product == "NVIDIA_DGX_Spark") {
        identity.model = "gb10";
    } else if (is_tegra234(compatible)) {
        identity.model = "orin";
        identity.description = "NVIDIA Tegra234 (Jetson Orin)";
    } else if (vendors == std::set<std::string>{"0x41"} &&
               (vendor.find("Google") != std::string::npos || product.find("Google") != std::string::npos)) {
        if (parts == std::set<std::string>{"0xd4f"}) identity.model = "axion";
        if (parts == std::set<std::string>{"0xd8e"}) identity.model = "axion-n3";
    }
    for (const auto& part : parts) identity.description += " " + part;
    return identity;
}

inline ArmIdentity linux_arm_identity() {
    std::string product, vendor;
    std::getline(std::ifstream("/sys/class/dmi/id/product_name"), product);
    std::getline(std::ifstream("/sys/class/dmi/id/sys_vendor"), vendor);
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::ifstream compatible("/sys/firmware/devicetree/base/compatible", std::ios::binary);
    if (!compatible) compatible.open("/proc/device-tree/compatible", std::ios::binary);
    return arm_identity(product, vendor, cpuinfo, compatible);
}
}
