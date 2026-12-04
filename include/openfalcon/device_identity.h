// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace openfalcon {

namespace detail {

struct RkVendorReq {
    uint32_t tag;
    uint16_t id;
    uint16_t len;
    uint8_t data[256];
};

constexpr uint32_t kRkVendorReqTag = 0x56524551U;
constexpr uint16_t kVendorSnId = 1;
constexpr uint16_t kVendorWifiMacId = 2;
constexpr uint16_t kVendorBtMacId = 4;
constexpr uint16_t kVendorSkuId = 14; // VENDOR_CUSTOM_ID_0E
constexpr const char *kSysConfigPath = "/userdata/cfg/sys_config.conf";

inline std::string trimAscii(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n' || s[b] == '\0')) {
        ++b;
    }
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n' || s[e - 1] == '\0')) {
        --e;
    }
    return s.substr(b, e - b);
}

inline std::string readFirstLine(const char *path) {
    std::ifstream ifs(path);
    if (!ifs) return {};
    std::string line;
    std::getline(ifs, line);
    return trimAscii(line);
}

inline bool readVendorStorageRaw(uint16_t id, std::vector<uint8_t> &out) {
    int fd = open("/dev/vendor_storage", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    RkVendorReq req{};
    req.tag = kRkVendorReqTag;
    req.id = id;
    req.len = sizeof(req.data) - 1;
    unsigned long cmd = _IOW('v', 0x01, uint32_t);
    int rc = ioctl(fd, cmd, &req);
    close(fd);
    if (rc != 0 || req.len == 0 || req.len > sizeof(req.data)) return false;
    out.assign(req.data, req.data + req.len);
    return true;
}

inline std::string readVendorStorageString(uint16_t id) {
    std::vector<uint8_t> raw;
    if (!readVendorStorageRaw(id, raw)) return {};
    std::string out;
    out.reserve(raw.size());
    for (uint8_t c : raw) {
        if (c == 0) break;
        if (c >= 0x20 && c < 0x7f) out.push_back(static_cast<char>(c));
    }
    return trimAscii(out);
}

inline std::string readSysConfigValue(const char *targetKey) {
    std::ifstream ifs(kSysConfigPath);
    if (!ifs) return {};
    std::string ln;
    while (std::getline(ifs, ln)) {
        size_t eq = ln.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimAscii(ln.substr(0, eq));
        if (k == targetKey) {
            return trimAscii(ln.substr(eq + 1));
        }
    }
    return {};
}

} // namespace detail

inline std::string queryDeviceSerial() {
    std::string vs = detail::readVendorStorageString(detail::kVendorSnId);
    if (!vs.empty()) return vs;

    std::string cmdline = detail::readFirstLine("/proc/cmdline");
    for (const char *tag : {"androidboot.serialno=", "serialno="}) {
        size_t pos = cmdline.find(tag);
        if (pos != std::string::npos) {
            pos += strlen(tag);
            size_t end = cmdline.find(' ', pos);
            std::string sn = detail::trimAscii(
                cmdline.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
            if (!sn.empty()) return sn;
        }
    }

    std::string dtSn = detail::readFirstLine("/sys/firmware/devicetree/base/serial-number");
    if (!dtSn.empty()) return dtSn;

    std::string cfgSn = detail::readSysConfigValue("dev_sn");
    if (!cfgSn.empty()) return cfgSn;

    return "OPENPENOS-X3S";
}

inline std::string queryDeviceSku() {
    std::string vs = detail::readVendorStorageString(detail::kVendorSkuId);
    if (!vs.empty()) return vs;

    std::string cfgSku = detail::readSysConfigValue("sku");
    if (!cfgSku.empty()) return cfgSku;

    return "OVERHEAD_X3S_SKU_CHN_STD";
}

inline std::string queryDeviceWifiMac() {
    std::vector<uint8_t> raw;
    if (detail::readVendorStorageRaw(detail::kVendorWifiMacId, raw) && raw.size() >= 6) {
        bool nonZero = false;
        for (int i = 0; i < 6; ++i) {
            if (raw[i] != 0) { nonZero = true; break; }
        }
        if (nonZero) {
            char buf[24];
            snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
                     raw[0], raw[1], raw[2], raw[3], raw[4], raw[5]);
            return buf;
        }
    }
    std::string sysMac = detail::readFirstLine("/sys/class/net/wlan0/address");
    if (!sysMac.empty()) return sysMac;
    return "00:00:00:00:00:00";
}

inline void ensureSysConfigFile() {
    mkdir("/userdata", 0755);
    mkdir("/userdata/cfg", 0755);
    mkdir("/userdata/pstore", 0755);

    std::vector<std::pair<std::string, std::string>> entries;
    bool fileExisted = false;
    {
        std::ifstream ifs(detail::kSysConfigPath);
        if (ifs) {
            fileExisted = true;
            std::string ln;
            while (std::getline(ifs, ln)) {
                size_t eq = ln.find('=');
                if (eq == std::string::npos) continue;
                std::string k = detail::trimAscii(ln.substr(0, eq));
                std::string v = detail::trimAscii(ln.substr(eq + 1));
                if (k.empty() || k[0] == '-') continue;
                bool updated = false;
                for (auto &kv : entries) {
                    if (kv.first == k) {
                        kv.second = v;
                        updated = true;
                        break;
                    }
                }
                if (!updated) entries.emplace_back(k, v);
            }
        }
    }

    bool dirty = !fileExisted;
    auto upsert = [&](const std::string &k, const std::string &v, bool forceIfMismatch) {
        if (v.empty()) return;
        for (auto &kv : entries) {
            if (kv.first == k) {
                if (kv.second.empty() || (forceIfMismatch && kv.second != v)) {
                    kv.second = v;
                    dirty = true;
                }
                return;
            }
        }
        entries.emplace_back(k, v);
        dirty = true;
    };

    const std::string sn = queryDeviceSerial();
    const std::string sku = queryDeviceSku();

    // Hardware identity keys come from vendor_storage/cmdline and must always be populated
    upsert("dev_sn", sn, sn != "OPENPENOS-X3S");
    upsert("sku", sku, false);
    upsert("brightness", "65", false);
    upsert("spk-volume", "60", false);
    upsert("bt-volume", "50", false);
    upsert("hp-volume", "50", false);
    upsert("dig_hp_volume", "50", false);
    upsert("audio_output_dev", "spk", false);
    upsert("wifi", "1", false);
    upsert("bt", "0", false);
    upsert("ble", "client", false);

    if (!dirty) return;

    std::string tmpPath = std::string(detail::kSysConfigPath) + ".tmp";
    FILE *fp = fopen(tmpPath.c_str(), "wb");
    if (!fp) return;
    for (const auto &kv : entries) {
        fprintf(fp, "%s=%s\n", kv.first.c_str(), kv.second.c_str());
    }
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
    chmod(tmpPath.c_str(), 0644);
    rename(tmpPath.c_str(), detail::kSysConfigPath);
}

} // namespace openfalcon
