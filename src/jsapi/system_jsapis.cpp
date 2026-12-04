// SPDX-License-Identifier: MIT
#include "openfalcon/system_jsapis.h"
#include "openfalcon/device_identity.h"
#include "openfalcon/power_manager.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <sys/statvfs.h>
#include <thread>
#include <unordered_map>
#include <vector>
#include <unistd.h>

namespace openfalcon {

namespace {

static WlCairoWindow *g_win = nullptr;
static DomBridge *g_dom = nullptr;
static PackageManager *g_pkg = nullptr;
static PowerManager *g_pwr = nullptr;
static uint64_t g_imeSeq = 1;
static std::atomic<uint64_t> g_wifiSessionEpoch{1};
static uint64_t g_wifiScanSeq = 1;

std::string readSysLine(const char *path, const std::string &fallback = "") {
    std::ifstream ifs(path);
    if (!ifs) return fallback;
    std::string line;
    std::getline(ifs, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == '\0' || line.back() == ' ')) {
        line.pop_back();
    }
    return line.empty() ? fallback : line;
}

std::string runCmdCapture(const std::string &cmd) {
    FILE *fp = popen(cmd.c_str(), "r");
    if (!fp) return {};
    std::string out;
    char buf[512];
    while (fgets(buf, sizeof(buf), fp)) {
        out += buf;
    }
    pclose(fp);
    return out;
}

std::string readDeviceSerial() {
    return queryDeviceSerial();
}

std::string escapeJson(const std::string &s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c >= 0x20) out.push_back(static_cast<char>(c));
    }
    return out;
}

void invokeSuccessIfPresent(JSContext *ctx, int argc, JSValueConst *argv, JSValue payload) {
    if (argc > 0 && JS_IsObject(argv[0])) {
        JSValue suc = JS_GetPropertyStr(ctx, argv[0], "success");
        if (JS_IsFunction(ctx, suc)) {
            JSValue r = JS_Call(ctx, suc, argv[0], 1, &payload);
            JS_FreeValue(ctx, r);
        }
        JS_FreeValue(ctx, suc);
        JSValue comp = JS_GetPropertyStr(ctx, argv[0], "complete");
        if (JS_IsFunction(ctx, comp)) {
            JSValue r = JS_Call(ctx, comp, argv[0], 0, nullptr);
            JS_FreeValue(ctx, r);
        }
        JS_FreeValue(ctx, comp);
    } else if (argc > 0 && JS_IsFunction(ctx, argv[0])) {
        JSValue r = JS_Call(ctx, argv[0], JS_UNDEFINED, 1, &payload);
        JS_FreeValue(ctx, r);
    }
}

// ======================= "global" module (Text Input / System Controls) =======================
JSValue js_global_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (!ev) return JS_UNDEFINED;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, "__of_global_evmap");
    if (!JS_IsObject(map)) {
        JS_FreeValue(ctx, map);
        map = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, "__of_global_evmap", JS_DupValue(ctx, map));
    }
    JSValue arr = JS_GetPropertyStr(ctx, map, ev);
    if (!JS_IsArray(ctx, arr)) {
        JS_FreeValue(ctx, arr);
        arr = JS_NewArray(ctx);
        JS_SetPropertyStr(ctx, map, ev, JS_DupValue(ctx, arr));
    }
    uint32_t len = 0;
    JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
    JS_ToUint32(ctx, &len, lv);
    JS_FreeValue(ctx, lv);
    JS_SetPropertyUint32(ctx, arr, len, JS_DupValue(ctx, argv[1]));

    JS_FreeValue(ctx, arr);
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);
    JS_FreeCString(ctx, ev);
    return JS_UNDEFINED;
}

JSValue js_global_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (argc < 1) return JS_UNDEFINED;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (!ev) return JS_UNDEFINED;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, "__of_global_evmap");
    if (JS_IsObject(map)) {
        if (argc < 2 || JS_IsUndefined(argv[1]) || JS_IsNull(argv[1])) {
            JS_SetPropertyStr(ctx, map, ev, JS_NewArray(ctx));
        } else {
            JSValue arr = JS_GetPropertyStr(ctx, map, ev);
            if (JS_IsArray(ctx, arr)) {
                JSValue nextArr = JS_NewArray(ctx);
                uint32_t len = 0, outIdx = 0;
                JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
                JS_ToUint32(ctx, &len, lv);
                JS_FreeValue(ctx, lv);
                for (uint32_t i = 0; i < len; ++i) {
                    JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
                    if (JS_VALUE_GET_PTR(fn) != JS_VALUE_GET_PTR(argv[1])) {
                        JS_SetPropertyUint32(ctx, nextArr, outIdx++, fn);
                    } else {
                        JS_FreeValue(ctx, fn);
                    }
                }
                JS_SetPropertyStr(ctx, map, ev, nextArr);
            }
            JS_FreeValue(ctx, arr);
        }
    }
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);
    JS_FreeCString(ctx, ev);
    return JS_UNDEFINED;
}

JSValue js_global_startTextEdit(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (!g_win) return JS_NewString(ctx, "");

    std::string initText;
    std::string placeholder = "输入文字...";
    int32_t maxLen = -1;

    JSValue opts = JS_UNDEFINED;
    bool freeOpts = false;
    if (argc > 0) {
        if (JS_IsString(argv[0])) {
            const char *s = JS_ToCString(ctx, argv[0]);
            if (s) {
                opts = JS_ParseJSON(ctx, s, strlen(s), "<ime_opts>");
                freeOpts = true;
                JS_FreeCString(ctx, s);
            }
        } else if (JS_IsObject(argv[0])) {
            opts = argv[0];
        }
    }
    if (JS_IsObject(opts)) {
        JSValue tv = JS_GetPropertyStr(ctx, opts, "text");
        if (JS_IsString(tv)) {
            const char *s = JS_ToCString(ctx, tv);
            if (s) { initText = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, tv);

        JSValue pv = JS_GetPropertyStr(ctx, opts, "placeholder");
        if (JS_IsString(pv)) {
            const char *s = JS_ToCString(ctx, pv);
            if (s) { placeholder = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, pv);

        JSValue mv = JS_GetPropertyStr(ctx, opts, "maxlength");
        if (JS_IsNumber(mv)) JS_ToInt32(ctx, &maxLen, mv);
        JS_FreeValue(ctx, mv);
    }
    if (freeOpts) JS_FreeValue(ctx, opts);

    std::string uuid = "openfalcon-ime-" + std::to_string(g_imeSeq++);
    g_win->openIme(uuid, initText, placeholder, maxLen,
        [ctx](const std::string &id, const std::string &finalText, bool confirmed) {
            if (!g_dom || g_dom->context() != ctx) return;
            std::string jsonPayload =
                std::string("{\"text\":\"") + escapeJson(finalText) +
                "\",\"editConfirmed\":" + (confirmed ? "true" : "false") + "}";

            JSValue global = JS_GetGlobalObject(ctx);
            JSValue map = JS_GetPropertyStr(ctx, global, "__of_global_evmap");
            if (JS_IsObject(map)) {
                JSValue arr = JS_GetPropertyStr(ctx, map, "textEditFinished");
                if (JS_IsArray(ctx, arr)) {
                    uint32_t len = 0;
                    JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
                    JS_ToUint32(ctx, &len, lv);
                    JS_FreeValue(ctx, lv);
                    for (uint32_t i = 0; i < len; ++i) {
                        JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
                        if (JS_IsFunction(ctx, fn)) {
                            JSValue cbArgs[2] = {
                                JS_NewString(ctx, id.c_str()),
                                JS_NewString(ctx, jsonPayload.c_str())
                            };
                            JSValue r = JS_Call(ctx, fn, global, 2, cbArgs);
                            JS_FreeValue(ctx, r);
                            JS_FreeValue(ctx, cbArgs[0]);
                            JS_FreeValue(ctx, cbArgs[1]);
                        }
                        JS_FreeValue(ctx, fn);
                    }
                    JSContext *c1 = nullptr;
                    while (JS_ExecutePendingJob(JS_GetRuntime(ctx), &c1) > 0) {}
                }
                JS_FreeValue(ctx, arr);
            }
            JS_FreeValue(ctx, map);
            JS_FreeValue(ctx, global);
        });

    return JS_NewString(ctx, uuid.c_str());
}

JSValue js_global_closeTextEdit(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid;
    if (argc > 0 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { uuid = s; JS_FreeCString(ctx, s); }
    }
    if (g_win) g_win->closeIme(uuid, false);
    return JS_TRUE;
}

JSValue js_global_getBrightness(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    return JS_NewInt32(ctx, g_pwr ? g_pwr->brightness() : 65);
}

JSValue js_global_setBrightness(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    int32_t lvl = 65;
    if (argc > 0) JS_ToInt32(ctx, &lvl, argv[0]);
    if (g_pwr) g_pwr->setBrightness(lvl);
    return JS_TRUE;
}

JSValue js_global_openPowerMenu(JSContext *, JSValueConst, int, JSValueConst *) {
    if (g_win && g_pwr) {
        g_win->openPowerMenu([](PowerAction act) {
            if (g_pwr) g_pwr->executePowerAction(act);
        });
    }
    return JS_TRUE;
}

// ======================= "systemInfo" module =======================
JSValue js_sysinfo_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue obj = JS_NewObject(ctx);
    std::string sn = queryDeviceSerial();
    std::string sku = queryDeviceSku();
    std::string mac = queryDeviceWifiMac();
    JS_SetPropertyStr(ctx, obj, "sn", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "SN", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "deviceId", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "uuid", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "mac", JS_NewString(ctx, mac.c_str()));
    JS_SetPropertyStr(ctx, obj, "model", JS_NewString(ctx, "Youdao X3S"));
    JS_SetPropertyStr(ctx, obj, "deviceName", JS_NewString(ctx, "Youdao Dictionary Pen X3S"));
    JS_SetPropertyStr(ctx, obj, "deviceType", JS_NewString(ctx, "Youdao Dictionary Pen X3S"));
    JS_SetPropertyStr(ctx, obj, "sku", JS_NewString(ctx, sku.c_str()));
    JS_SetPropertyStr(ctx, obj, "SKU", JS_NewString(ctx, sku.c_str()));
    JS_SetPropertyStr(ctx, obj, "platform", JS_NewString(ctx, "x3s_platform"));
    JS_SetPropertyStr(ctx, obj, "version", JS_NewString(ctx, "OpenPenOS 1.0"));
    JS_SetPropertyStr(ctx, obj, "screenWidth", JS_NewInt32(ctx, 800));
    JS_SetPropertyStr(ctx, obj, "screenHeight", JS_NewInt32(ctx, 254));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_sysinfo_getSNInfo(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, queryDeviceSerial().c_str());
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getSKU(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, queryDeviceSku().c_str());
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getMacInfo(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, queryDeviceWifiMac().c_str());
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getVersion(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, "OpenPenOS 1.0");
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getDeviceName(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, "Youdao Dictionary Pen X3S");
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getSystemTime(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewInt64(ctx, static_cast<int64_t>(std::time(nullptr)) * 1000LL);
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_sysinfo_getAvailableSpace(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    struct statvfs vfs{};
    int64_t avail = 0;
    if (statvfs("/userdisk", &vfs) == 0 || statvfs("/", &vfs) == 0) {
        avail = static_cast<int64_t>(vfs.f_bavail) * static_cast<int64_t>(vfs.f_frsize);
    }
    JSValue v = JS_NewInt64(ctx, avail);
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

// ======================= "batteryInfo" module =======================
JSValue js_battery_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string capStr = readSysLine("/sys/class/power_supply/battery/capacity", "");
    if (capStr.empty()) capStr = readSysLine("/sys/class/power_supply/rk817-battery/capacity", "100");
    int cap = std::atoi(capStr.c_str());

    std::string status = readSysLine("/sys/class/power_supply/battery/status", "");
    if (status.empty()) status = readSysLine("/sys/class/power_supply/rk817-battery/status", "Discharging");
    bool charging = (status == "Charging" || status == "Full");

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "level", JS_NewInt32(ctx, std::clamp(cap, 0, 100)));
    JS_SetPropertyStr(ctx, obj, "capacity", JS_NewInt32(ctx, std::clamp(cap, 0, 100)));
    JS_SetPropertyStr(ctx, obj, "charging", JS_NewBool(ctx, charging));
    JS_SetPropertyStr(ctx, obj, "isCharging", JS_NewBool(ctx, charging));
    JS_SetPropertyStr(ctx, obj, "status", JS_NewString(ctx, status.c_str()));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

// ======================= "volume" & "soundPlayer" modules =======================
JSValue js_volume_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string out = runCmdCapture("amixer get DAC 2>/dev/null || amixer sget Master 2>/dev/null");
    int pct = 60;
    size_t lb = out.find('[');
    size_t pc = (lb != std::string::npos) ? out.find("%]", lb) : std::string::npos;
    if (pc != std::string::npos) {
        pct = std::clamp(std::atoi(out.substr(lb + 1, pc - lb - 1).c_str()), 0, 100);
    }
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "volume", JS_NewInt32(ctx, pct));
    JS_SetPropertyStr(ctx, obj, "value", JS_NewInt32(ctx, pct));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_volume_set(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    int32_t pct = 60;
    if (argc > 0) {
        if (JS_IsNumber(argv[0])) {
            JS_ToInt32(ctx, &pct, argv[0]);
        } else if (JS_IsObject(argv[0])) {
            JSValue v = JS_GetPropertyStr(ctx, argv[0], "volume");
            if (JS_IsNumber(v)) JS_ToInt32(ctx, &pct, v);
            JS_FreeValue(ctx, v);
        }
    }
    pct = std::clamp(pct, 0, 100);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "(amixer -q sset DAC %d%% || amixer -q sset Master %d%%) >/dev/null 2>&1", pct, pct);
    (void)system(cmd);
    return JS_NewInt32(ctx, pct);
}

JSValue js_sound_play(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    const char *src = nullptr;
    JSValue sv = JS_UNDEFINED;
    if (argc > 0 && JS_IsString(argv[0])) {
        src = JS_ToCString(ctx, argv[0]);
    } else if (argc > 0 && JS_IsObject(argv[0])) {
        sv = JS_GetPropertyStr(ctx, argv[0], "src");
        if (JS_IsString(sv)) src = JS_ToCString(ctx, sv);
    }
    if (src) {
        std::string safe;
        for (char c : std::string(src)) {
            if (c != '\'' && c != '\\' && c != '`' && c != '$') safe.push_back(c);
        }
        if (!safe.empty()) {
            std::string cmd = "aplay -q '" + safe + "' >/dev/null 2>&1 &";
            (void)system(cmd.c_str());
        }
        JS_FreeCString(ctx, src);
    }
    JS_FreeValue(ctx, sv);
    return JS_TRUE;
}

// ======================= "wifi" module =======================
struct WifiScanEntry {
    std::string ssid;
    std::string bssid;
    int rssi = -100;
    int freq = 0;
    std::string flags;
    std::string security; // "OPEN", "PSK", "EAP"
    bool secure = false;
};

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string unescapeWpaString(const std::string &in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1 < in.size()) {
            char n = in[i + 1];
            if (n == 'x' && i + 3 < in.size()) {
                int hi = hexNibble(in[i + 2]);
                int lo = hexNibble(in[i + 3]);
                if (hi >= 0 && lo >= 0) {
                    char byte = static_cast<char>((hi << 4) | lo);
                    if (byte != '\0') out.push_back(byte);
                    i += 3;
                    continue;
                }
            } else if (n == '\\' || n == '"' || n == '\'') {
                out.push_back(n);
                ++i;
                continue;
            } else if (n == 't') {
                out.push_back('\t');
                ++i;
                continue;
            } else if (n == 'n') {
                out.push_back('\n');
                ++i;
                continue;
            }
        }
        if (in[i] != '\r' && in[i] != '\n' && in[i] != '\0') {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string toHexAscii(const std::string &in) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char c : in) {
        out.push_back(kHex[(c >> 4) & 0xF]);
        out.push_back(kHex[c & 0xF]);
    }
    return out;
}

std::string shellQuoteWpaDoubleQuoted(const std::string &val) {
    // Produces single-quoted shell arg wrapping a wpa_cli double-quoted string: '"..."'
    std::string inner = "\"";
    for (char c : val) {
        if (c == '\\' || c == '"') inner.push_back('\\');
        inner.push_back(c);
    }
    inner.push_back('"');
    std::string sh = "'";
    for (char c : inner) {
        if (c == '\'') sh += "'\\''";
        else sh.push_back(c);
    }
    sh.push_back('\'');
    return sh;
}

std::vector<WifiScanEntry> collectWifiScanEntries() {
    std::string raw = runCmdCapture("wpa_cli -i wlan0 scan_results 2>/dev/null");
    std::istringstream iss(raw);
    std::string ln;
    bool first = true;
    std::unordered_map<std::string, size_t> bySsid;
    std::vector<WifiScanEntry> list;

    while (std::getline(iss, ln)) {
        if (first) { first = false; continue; } // header row
        // bssid \t freq \t signal \t flags \t ssid
        std::vector<std::string> cols;
        size_t pos = 0;
        for (int c = 0; c < 4; ++c) {
            size_t tab = ln.find('\t', pos);
            if (tab == std::string::npos) break;
            cols.push_back(ln.substr(pos, tab - pos));
            pos = tab + 1;
        }
        if (cols.size() != 4 || pos > ln.size()) continue;
        std::string ssid = unescapeWpaString(ln.substr(pos));
        bool nonSpace = false;
        for (unsigned char ch : ssid) {
            if (ch > 0x20) { nonSpace = true; break; }
        }
        if (!nonSpace) continue;

        WifiScanEntry e;
        e.bssid = cols[0];
        e.freq = std::atoi(cols[1].c_str());
        e.rssi = std::atoi(cols[2].c_str());
        e.flags = cols[3];
        e.ssid = ssid;
        if (e.flags.find("EAP") != std::string::npos) {
            e.security = "EAP";
            e.secure = true;
        } else if (e.flags.find("WPA") != std::string::npos ||
                   e.flags.find("SAE") != std::string::npos ||
                   e.flags.find("WEP") != std::string::npos) {
            e.security = "PSK";
            e.secure = true;
        } else {
            e.security = "OPEN";
            e.secure = false;
        }

        auto it = bySsid.find(e.ssid);
        if (it == bySsid.end()) {
            bySsid[e.ssid] = list.size();
            list.push_back(std::move(e));
        } else if (e.rssi > list[it->second].rssi) {
            list[it->second] = std::move(e);
        }
    }

    std::sort(list.begin(), list.end(), [](const WifiScanEntry &a, const WifiScanEntry &b) {
        return a.rssi > b.rssi;
    });
    return list;
}

JSValue buildWifiScanJsArray(JSContext *ctx, const std::vector<WifiScanEntry> &entries) {
    JSValue arr = JS_NewArray(ctx);
    for (uint32_t i = 0; i < entries.size(); ++i) {
        const auto &e = entries[i];
        JSValue item = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, item, "ssid", JS_NewString(ctx, e.ssid.c_str()));
        JS_SetPropertyStr(ctx, item, "bssid", JS_NewString(ctx, e.bssid.c_str()));
        JS_SetPropertyStr(ctx, item, "rssi", JS_NewInt32(ctx, e.rssi));
        JS_SetPropertyStr(ctx, item, "freq", JS_NewInt32(ctx, e.freq));
        JS_SetPropertyStr(ctx, item, "flags", JS_NewString(ctx, e.flags.c_str()));
        JS_SetPropertyStr(ctx, item, "security", JS_NewString(ctx, e.security.c_str()));
        JS_SetPropertyStr(ctx, item, "secure", JS_NewBool(ctx, e.secure));
        JS_SetPropertyUint32(ctx, arr, i, item);
    }
    return arr;
}

std::string queryWlan0Ipv4() {
    std::string out = runCmdCapture("ip -4 -o addr show dev wlan0 2>/dev/null");
    size_t pos = out.find("inet ");
    if (pos == std::string::npos) return {};
    pos += 5;
    size_t slash = out.find('/', pos);
    size_t sp = out.find(' ', pos);
    size_t end = std::min(slash, sp);
    return (end == std::string::npos) ? out.substr(pos) : out.substr(pos, end - pos);
}

JSValue js_wifi_status(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string st = runCmdCapture("wpa_cli -i wlan0 status 2>/dev/null");
    std::string ssid, state = "DISCONNECTED", ip;
    std::istringstream iss(st);
    std::string ln;
    while (std::getline(iss, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        if (ln.rfind("ssid=", 0) == 0) ssid = unescapeWpaString(ln.substr(5));
        else if (ln.rfind("wpa_state=", 0) == 0) state = ln.substr(10);
        else if (ln.rfind("ip_address=", 0) == 0) ip = ln.substr(11);
    }
    if (ip.empty()) {
        ip = queryWlan0Ipv4();
    }
    bool connected = (state == "COMPLETED");
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "connected", JS_NewBool(ctx, connected));
    JS_SetPropertyStr(ctx, obj, "state", JS_NewString(ctx, state.c_str()));
    JS_SetPropertyStr(ctx, obj, "ssid", JS_NewString(ctx, ssid.c_str()));
    JS_SetPropertyStr(ctx, obj, "ip", JS_NewString(ctx, ip.c_str()));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_wifi_scan(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    bool hasAsyncCb = false;
    if (argc > 0 && JS_IsObject(argv[0])) {
        JSValue suc = JS_GetPropertyStr(ctx, argv[0], "success");
        JSValue comp = JS_GetPropertyStr(ctx, argv[0], "complete");
        hasAsyncCb = JS_IsFunction(ctx, suc) || JS_IsFunction(ctx, comp);
        JS_FreeValue(ctx, suc);
        JS_FreeValue(ctx, comp);
    } else if (argc > 0 && JS_IsFunction(ctx, argv[0])) {
        hasAsyncCb = true;
    }

    JQuick::sp<JQuick::Looper> looper = JQuick::getJSLooper(JS_GetRuntime(ctx));
    if (hasAsyncCb && looper.get()) {
        uint64_t reqId = g_wifiScanSeq++;
        uint64_t epoch = g_wifiSessionEpoch.load();
        std::string key = std::to_string(reqId);

        JSValue global = JS_GetGlobalObject(ctx);
        JSValue map = JS_GetPropertyStr(ctx, global, "__of_wifi_scan_cbs");
        if (!JS_IsObject(map)) {
            JS_FreeValue(ctx, map);
            map = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, global, "__of_wifi_scan_cbs", JS_DupValue(ctx, map));
        }
        JS_SetPropertyStr(ctx, map, key.c_str(), JS_DupValue(ctx, argv[0]));
        JS_FreeValue(ctx, map);
        JS_FreeValue(ctx, global);

        std::thread([looper, ctx, epoch, key]() {
            (void)system("ip link set wlan0 up >/dev/null 2>&1");
            (void)system("wpa_cli -i wlan0 scan >/dev/null 2>&1");
            // RTL8723DS 2.4GHz full-channel scan takes ~1.5s-2.2s
            std::this_thread::sleep_for(std::chrono::milliseconds(1700));
            auto results = collectWifiScanEntries();
            if (results.empty()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(900));
                results = collectWifiScanEntries();
            }

            class WifiScanDoneTask : public JQuick::Task {
            public:
                JSContext *mCtx;
                uint64_t mEpoch;
                std::string mKey;
                std::vector<WifiScanEntry> mEntries;
                WifiScanDoneTask(JSContext *c, uint64_t ep, std::string k, std::vector<WifiScanEntry> &&ents)
                    : mCtx(c), mEpoch(ep), mKey(std::move(k)), mEntries(std::move(ents)) {}
                void run() override {
                    if (mEpoch != g_wifiSessionEpoch.load()) return;
                    if (!g_dom || g_dom->context() != mCtx) return;

                    JSValue global = JS_GetGlobalObject(mCtx);
                    JSValue map = JS_GetPropertyStr(mCtx, global, "__of_wifi_scan_cbs");
                    if (JS_IsObject(map)) {
                        JSValue cbTarget = JS_GetPropertyStr(mCtx, map, mKey.c_str());
                        JSAtom prop = JS_NewAtom(mCtx, mKey.c_str());
                        JS_DeleteProperty(mCtx, map, prop, 0);
                        JS_FreeAtom(mCtx, prop);

                        if (!JS_IsUndefined(cbTarget)) {
                            JSValue arr = buildWifiScanJsArray(mCtx, mEntries);
                            JSValueConst arg = cbTarget;
                            invokeSuccessIfPresent(mCtx, 1, &arg, arr);
                            JS_FreeValue(mCtx, arr);
                        }
                        JS_FreeValue(mCtx, cbTarget);
                    }
                    JS_FreeValue(mCtx, map);
                    JS_FreeValue(mCtx, global);

                    JSContext *c1 = nullptr;
                    while (JS_ExecutePendingJob(JS_GetRuntime(mCtx), &c1) > 0) {}
                    if (g_win) g_win->markDirty();
                }
            };
            looper->enqueueAt(new WifiScanDoneTask(ctx, epoch, key, std::move(results)),
                              jquick_get_current_time(), 0);
        }).detach();

        return JS_TRUE;
    }

    // Synchronous fallback when called as `const list = wifi.scan()`
    (void)system("ip link set wlan0 up >/dev/null 2>&1");
    (void)system("wpa_cli -i wlan0 scan >/dev/null 2>&1");
    auto entries = collectWifiScanEntries();
    if (entries.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1600));
        entries = collectWifiScanEntries();
    }
    JSValue arr = buildWifiScanJsArray(ctx, entries);
    invokeSuccessIfPresent(ctx, argc, argv, arr);
    return arr;
}

int findOrCreateWpaNetworkId(const std::string &targetSsid) {
    std::string raw = runCmdCapture("wpa_cli -i wlan0 list_networks 2>/dev/null");
    std::istringstream iss(raw);
    std::string ln;
    bool first = true;
    while (std::getline(iss, ln)) {
        if (first) { first = false; continue; }
        size_t t1 = ln.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = ln.find('\t', t1 + 1);
        std::string idStr = ln.substr(0, t1);
        std::string ssid = unescapeWpaString(
            t2 == std::string::npos ? ln.substr(t1 + 1) : ln.substr(t1 + 1, t2 - t1 - 1));
        if (ssid == targetSsid && !idStr.empty()) {
            return std::atoi(idStr.c_str());
        }
    }
    std::string netId = runCmdCapture("wpa_cli -i wlan0 add_network 2>/dev/null");
    return netId.empty() ? -1 : std::atoi(netId.c_str());
}

JSValue js_wifi_connect(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string ssid, psk, security, identity;
    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { ssid = s; JS_FreeCString(ctx, s); }
        if (argc >= 2 && JS_IsString(argv[1])) {
            const char *p = JS_ToCString(ctx, argv[1]);
            if (p) { psk = p; JS_FreeCString(ctx, p); }
        }
        if (argc >= 3 && JS_IsString(argv[2])) {
            const char *sec = JS_ToCString(ctx, argv[2]);
            if (sec) { security = sec; JS_FreeCString(ctx, sec); }
        }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        auto getStrProp = [&](const char *k) -> std::string {
            JSValue v = JS_GetPropertyStr(ctx, argv[0], k);
            std::string res;
            if (JS_IsString(v)) {
                const char *cs = JS_ToCString(ctx, v);
                if (cs) { res = cs; JS_FreeCString(ctx, cs); }
            }
            JS_FreeValue(ctx, v);
            return res;
        };
        ssid = getStrProp("ssid");
        psk = getStrProp("password");
        security = getStrProp("security");
        identity = getStrProp("identity");
    }
    if (ssid.empty()) return JS_FALSE;

    int nid = findOrCreateWpaNetworkId(ssid);
    if (nid < 0) return JS_FALSE;

    std::string hexSsid = toHexAscii(ssid);
    std::string cmd = "wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " ssid " + hexSsid + " >/dev/null 2>&1";
    (void)system(cmd.c_str());

    cmd = "wpa_cli -i wlan0 set_network " + std::to_string(nid) + " scan_ssid 1 >/dev/null 2>&1";
    (void)system(cmd.c_str());

    if (security == "EAP") {
        // Support "username:password" shorthand if identity was not passed separately
        if (identity.empty()) {
            size_t col = psk.find(':');
            if (col != std::string::npos) {
                identity = psk.substr(0, col);
                psk = psk.substr(col + 1);
            }
        }
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " key_mgmt WPA-EAP >/dev/null 2>&1").c_str());
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " eap PEAP >/dev/null 2>&1").c_str());
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " phase2 '\"auth=MSCHAPV2\"' >/dev/null 2>&1").c_str());
        if (!identity.empty()) {
            (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                          " identity " + shellQuoteWpaDoubleQuoted(identity) + " >/dev/null 2>&1").c_str());
        }
        if (!psk.empty()) {
            (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                          " password " + shellQuoteWpaDoubleQuoted(psk) + " >/dev/null 2>&1").c_str());
        }
    } else if (security == "OPEN" || psk.empty()) {
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " key_mgmt NONE >/dev/null 2>&1").c_str());
    } else {
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " key_mgmt WPA-PSK >/dev/null 2>&1").c_str());
        (void)system(("wpa_cli -i wlan0 set_network " + std::to_string(nid) +
                      " psk " + shellQuoteWpaDoubleQuoted(psk) + " >/dev/null 2>&1").c_str());
    }

    std::string applyCmd =
        "(wpa_cli -i wlan0 enable_network " + std::to_string(nid) +
        " && wpa_cli -i wlan0 select_network " + std::to_string(nid) +
        " && wpa_cli -i wlan0 save_config" +
        " && networkctl reconfigure wlan0) >/dev/null 2>&1 &";
    (void)system(applyCmd.c_str());
    invokeSuccessIfPresent(ctx, argc, argv, JS_TRUE);
    return JS_TRUE;
}

JSValue js_wifi_disconnect(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    (void)system("wpa_cli -i wlan0 disconnect >/dev/null 2>&1 &");
    invokeSuccessIfPresent(ctx, argc, argv, JS_TRUE);
    return JS_TRUE;
}

// ======================= "pm" & "$am" modules =======================
JSValue js_pm_list(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue arr = JS_NewArray(ctx);
    if (g_pkg) {
        auto apps = g_pkg->listInstalledApps(ctx, false);
        uint32_t idx = 0;
        for (const auto &a : apps) {
            if (a.appid == "openpen-home") continue;
            JSValue item = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, item, "appid", JS_NewString(ctx, a.appid.c_str()));
            JS_SetPropertyStr(ctx, item, "appName", JS_NewString(ctx, a.appName.c_str()));
            JS_SetPropertyStr(ctx, item, "version", JS_NewString(ctx, a.version.c_str()));
            JS_SetPropertyStr(ctx, item, "icon", JS_NewString(ctx, a.iconPath.empty() ? "" : ("file://" + a.iconPath).c_str()));
            JS_SetPropertyStr(ctx, item, "path", JS_NewString(ctx, a.pkgDir.c_str()));
            JS_SetPropertyStr(ctx, item, "supportUninstall", JS_NewBool(ctx, a.supportUninstall));
            JS_SetPropertyUint32(ctx, arr, idx++, item);
        }
    }
    invokeSuccessIfPresent(ctx, argc, argv, arr);
    return arr;
}

JSValue js_am_startApp(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string appId, page = "index";
    if (argc > 0 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { appId = s; JS_FreeCString(ctx, s); }
        if (argc > 1 && JS_IsString(argv[1])) {
            const char *p = JS_ToCString(ctx, argv[1]);
            if (p) { page = p; JS_FreeCString(ctx, p); }
        }
    } else if (argc > 0 && JS_IsObject(argv[0])) {
        JSValue av = JS_GetPropertyStr(ctx, argv[0], "appid");
        if (JS_IsUndefined(av)) { JS_FreeValue(ctx, av); av = JS_GetPropertyStr(ctx, argv[0], "appID"); }
        if (JS_IsString(av)) {
            const char *s = JS_ToCString(ctx, av);
            if (s) { appId = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, av);
        JSValue pv = JS_GetPropertyStr(ctx, argv[0], "page");
        if (JS_IsString(pv)) {
            const char *p = JS_ToCString(ctx, pv);
            if (p) { page = p; JS_FreeCString(ctx, p); }
        }
        JS_FreeValue(ctx, pv);
    }
    if (appId.empty()) return JS_FALSE;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue req = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, req, "appId", JS_NewString(ctx, appId.c_str()));
    JS_SetPropertyStr(ctx, req, "page", JS_NewString(ctx, page.c_str()));
    JS_SetPropertyStr(ctx, global, "__of_pending_launch", req);
    JS_FreeValue(ctx, global);
    return JS_TRUE;
}

JSValue js_pm_uninstall(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (!g_pkg || argc < 1) return JS_FALSE;
    const char *id = JS_ToCString(ctx, argv[0]);
    std::string err;
    bool ok = id ? g_pkg->uninstallApp(ctx, id, err) : false;
    if (id) JS_FreeCString(ctx, id);
    return JS_NewBool(ctx, ok);
}

JSValue js_noop_stub(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue empty = JS_NewObject(ctx);
    invokeSuccessIfPresent(ctx, argc, argv, empty);
    return empty;
}

// Helper to build a QuickJS C module exporting both named functions and `default` (+ optional alias)
struct ExportEntry {
    const char *name;
    JSCFunction *fn;
    int nargs;
};

struct ModSpec {
    const ExportEntry *list = nullptr;
    size_t count = 0;
    const char *alias = nullptr;
};
static std::unordered_map<std::string, ModSpec> g_modSpecs;

JSValue js_jqsignal_on(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv,
                       int /*magic*/, JSValue *funcData) {
    if (argc < 1 || !JS_IsFunction(ctx, argv[0])) return JS_UNDEFINED;
    JSValueConst args[2] = {funcData[0], argv[0]};
    return js_global_on(ctx, thisVal, 2, args);
}

JSValue js_jqsignal_off(JSContext *ctx, JSValueConst thisVal, int argc, JSValueConst *argv,
                        int /*magic*/, JSValue *funcData) {
    if (argc < 1) {
        JSValueConst args[1] = {funcData[0]};
        return js_global_off(ctx, thisVal, 1, args);
    }
    JSValueConst args[2] = {funcData[0], argv[0]};
    return js_global_off(ctx, thisVal, 2, args);
}

JSValue createJqSignalObject(JSContext *ctx, const char *eventName) {
    JSValue sig = JS_NewObject(ctx);
    JSValue evStr = JS_NewString(ctx, eventName);
    JSValue onFn = JS_NewCFunctionData(ctx, js_jqsignal_on, 1, 0, 1, &evStr);
    JSValue offFn = JS_NewCFunctionData(ctx, js_jqsignal_off, 1, 0, 1, &evStr);
    JS_FreeValue(ctx, evStr);
    JS_SetPropertyStr(ctx, sig, "on", JS_DupValue(ctx, onFn));
    JS_SetPropertyStr(ctx, sig, "connect", onFn);
    JS_SetPropertyStr(ctx, sig, "off", JS_DupValue(ctx, offFn));
    JS_SetPropertyStr(ctx, sig, "disconnect", offFn);
    return sig;
}

JSValue js_cmod_alias_ctor(JSContext *ctx, JSValueConst /*thisVal*/, int /*argc*/,
                           JSValueConst * /*argv*/, int /*magic*/, JSValue *funcData) {
    return JS_NewObjectProto(ctx, funcData[0]);
}

int genericCModuleInit(JSContext *c, JSModuleDef *m) {
    JSAtom nameAtom = JS_GetModuleName(c, m);
    const char *mname = JS_AtomToCString(c, nameAtom);
    JS_FreeAtom(c, nameAtom);
    if (!mname) return -1;
    std::string modNameStr(mname);
    JS_FreeCString(c, mname);
    auto it = g_modSpecs.find(modNameStr);
    if (it == g_modSpecs.end()) return -1;

    const ModSpec &spec = it->second;
    JSValue defObj = JS_NewObject(c);
    for (size_t i = 0; i < spec.count; ++i) {
        JSValue fnVal = JS_NewCFunction(c, spec.list[i].fn, spec.list[i].name, spec.list[i].nargs);
        JS_SetPropertyStr(c, defObj, spec.list[i].name, JS_DupValue(c, fnVal));
        JS_SetModuleExport(c, m, spec.list[i].name, fnVal);
    }
    if (modNameStr == "global") {
        JSValue sig = createJqSignalObject(c, "textEditFinished");
        JS_SetPropertyStr(c, defObj, "textEditFinished", JS_DupValue(c, sig));
        JS_SetModuleExport(c, m, "textEditFinished", sig);
    }
    if (spec.alias) {
        JSValue ctor = JS_NewCFunctionData(c, js_cmod_alias_ctor, 0, 0, 1, &defObj);
        JS_SetConstructorBit(c, ctor, 1);
        JS_SetConstructor(c, ctor, defObj);
        for (size_t i = 0; i < spec.count; ++i) {
            JSValue prop = JS_GetPropertyStr(c, defObj, spec.list[i].name);
            JS_SetPropertyStr(c, ctor, spec.list[i].name, prop);
        }
        JS_SetPropertyStr(c, defObj, spec.alias, JS_DupValue(c, ctor));
        JS_SetModuleExport(c, m, spec.alias, ctor);
    }
    JS_SetModuleExport(c, m, "default", defObj);
    return 0;
}

template <size_t N>
JSModuleDef *buildSimpleCModule(JSContext *ctx, const char *modName,
                                const ExportEntry (&entries)[N], const char *extraAlias = nullptr) {
    g_modSpecs[modName] = ModSpec{entries, N, extraAlias};
    JSModuleDef *m = JS_NewCModule(ctx, modName, genericCModuleInit);
    if (!m) return nullptr;
    for (size_t i = 0; i < N; ++i) {
        JS_AddModuleExport(ctx, m, entries[i].name);
    }
    if (strcmp(modName, "global") == 0) {
        JS_AddModuleExport(ctx, m, "textEditFinished");
    }
    if (extraAlias) JS_AddModuleExport(ctx, m, extraAlias);
    JS_AddModuleExport(ctx, m, "default");
    return m;
}

JSModuleDef *loadGlobalModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"startTextEdit", js_global_startTextEdit, 1},
        {"closeTextEdit", js_global_closeTextEdit, 1},
        {"on", js_global_on, 2},
        {"off", js_global_off, 2},
        {"getBrightness", js_global_getBrightness, 0},
        {"setBrightness", js_global_setBrightness, 1},
        {"openPowerMenu", js_global_openPowerMenu, 0},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Global");
}

JSModuleDef *loadSystemInfoModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getSystemInfo", js_sysinfo_get, 1},
        {"getInfo", js_sysinfo_get, 1},
        {"getDeviceInfo", js_sysinfo_get, 1},
        {"getCommonParams", js_sysinfo_get, 1},
        {"storeInfo", js_sysinfo_get, 1},
        {"getSNInfo", js_sysinfo_getSNInfo, 1},
        {"getUUIDInfo", js_sysinfo_getSNInfo, 1},
        {"getSKU", js_sysinfo_getSKU, 1},
        {"getSKUSerial", js_sysinfo_getSKU, 1},
        {"getSKUCfg", js_sysinfo_getSKU, 1},
        {"getMacInfo", js_sysinfo_getMacInfo, 1},
        {"getVersion", js_sysinfo_getVersion, 1},
        {"getDeviceName", js_sysinfo_getDeviceName, 1},
        {"getDeviceType", js_sysinfo_getDeviceName, 1},
        {"getSystemTime", js_sysinfo_getSystemTime, 1},
        {"getAvailableSpace", js_sysinfo_getAvailableSpace, 1},
    };
    return buildSimpleCModule(ctx, name, kEntries, "SystemInfo");
}

JSModuleDef *loadBatteryModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getBatteryInfo", js_battery_get, 1},
        {"getInfo", js_battery_get, 1},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "BatteryInfo");
}

JSModuleDef *loadVolumeModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getVolume", js_volume_get, 1},
        {"setVolume", js_volume_set, 1},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Volume");
}

JSModuleDef *loadSoundModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"play", js_sound_play, 1},
        {"stop", js_noop_stub, 0},
        {"pause", js_noop_stub, 0},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "SoundPlayer");
}

JSModuleDef *loadWifiModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getStatus", js_wifi_status, 1},
        {"getWifiInfo", js_wifi_status, 1},
        {"scan", js_wifi_scan, 1},
        {"getScanResults", js_wifi_scan, 1},
        {"connect", js_wifi_connect, 3},
        {"disconnect", js_wifi_disconnect, 1},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Wifi");
}

JSModuleDef *loadPmModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getInstalledPackages", js_pm_list, 1},
        {"listPackages", js_pm_list, 1},
        {"startApp", js_am_startApp, 2},
        {"launch", js_am_startApp, 2},
        {"uninstall", js_pm_uninstall, 1},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "PM");
}

JSModuleDef *loadStubModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"getInfo", js_noop_stub, 1},
        {"getStatus", js_noop_stub, 1},
        {"start", js_noop_stub, 1},
        {"stop", js_noop_stub, 1},
        {"report", js_noop_stub, 1},
        {"log", js_noop_stub, 2},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries);
}

} // namespace

void registerAllSystemJsapis(WlCairoWindow *window,
                             DomBridge *domBridge,
                             PackageManager *pkgMgr,
                             PowerManager *powerMgr) {
    g_win = window;
    g_dom = domBridge;
    g_pkg = pkgMgr;
    g_pwr = powerMgr;
    ++g_wifiSessionEpoch;
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);

    registerCModuleLoader("global", loadGlobalModule);
    registerCModuleLoader("systemInfo", loadSystemInfoModule);
    registerCModuleLoader("batteryInfo", loadBatteryModule);
    registerCModuleLoader("volume", loadVolumeModule);
    registerCModuleLoader("soundPlayer", loadSoundModule);
    registerCModuleLoader("wifi", loadWifiModule);
    registerCModuleLoader("pm", loadPmModule);
    registerCModuleLoader("$am", loadPmModule);

    for (const char *stub : {"bluetooth", "headSetInfo", "buttonEvent", "gsensor",
                             "logmanager", "ota", "updater", "uploadapplog",
                             "dictpenHome", "$service_proxy"}) {
        registerCModuleLoader(stub, loadStubModule);
    }
}

} // namespace openfalcon
