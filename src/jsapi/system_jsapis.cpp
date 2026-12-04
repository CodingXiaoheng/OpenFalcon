// SPDX-License-Identifier: MIT
#include "openfalcon/system_jsapis.h"
#include "openfalcon/power_manager.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unistd.h>

namespace openfalcon {

namespace {

static WlCairoWindow *g_win = nullptr;
static DomBridge *g_dom = nullptr;
static PackageManager *g_pkg = nullptr;
static PowerManager *g_pwr = nullptr;
static uint64_t g_imeSeq = 1;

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
    std::string cmdline = readSysLine("/proc/cmdline");
    for (const char *tag : {"androidboot.serialno=", "serialno="}) {
        size_t pos = cmdline.find(tag);
        if (pos != std::string::npos) {
            pos += strlen(tag);
            size_t end = cmdline.find(' ', pos);
            return cmdline.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        }
    }
    return readSysLine("/sys/firmware/devicetree/base/serial-number", "OPENPENOS-X3S");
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
    std::string sn = readDeviceSerial();
    std::string mac = readSysLine("/sys/class/net/wlan0/address", "00:00:00:00:00:00");
    JS_SetPropertyStr(ctx, obj, "sn", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "SN", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "deviceId", JS_NewString(ctx, sn.c_str()));
    JS_SetPropertyStr(ctx, obj, "mac", JS_NewString(ctx, mac.c_str()));
    JS_SetPropertyStr(ctx, obj, "model", JS_NewString(ctx, "Youdao X3S"));
    JS_SetPropertyStr(ctx, obj, "sku", JS_NewString(ctx, "x3s_platform"));
    JS_SetPropertyStr(ctx, obj, "platform", JS_NewString(ctx, "x3s_platform"));
    JS_SetPropertyStr(ctx, obj, "version", JS_NewString(ctx, "OpenPenOS 1.0"));
    JS_SetPropertyStr(ctx, obj, "screenWidth", JS_NewInt32(ctx, 800));
    JS_SetPropertyStr(ctx, obj, "screenHeight", JS_NewInt32(ctx, 254));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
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
JSValue js_wifi_status(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string st = runCmdCapture("wpa_cli -i wlan0 status 2>/dev/null");
    std::string ssid, state = "DISCONNECTED", ip;
    std::istringstream iss(st);
    std::string ln;
    while (std::getline(iss, ln)) {
        if (ln.rfind("ssid=", 0) == 0) ssid = ln.substr(5);
        else if (ln.rfind("wpa_state=", 0) == 0) state = ln.substr(10);
        else if (ln.rfind("ip_address=", 0) == 0) ip = ln.substr(11);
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
    (void)system("wpa_cli -i wlan0 scan >/dev/null 2>&1");
    std::string raw = runCmdCapture("wpa_cli -i wlan0 scan_results 2>/dev/null");
    JSValue arr = JS_NewArray(ctx);
    std::istringstream iss(raw);
    std::string ln;
    uint32_t idx = 0;
    bool first = true;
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
        if (cols.size() == 4 && pos < ln.size()) {
            std::string ssid = ln.substr(pos);
            if (!ssid.empty()) {
                JSValue item = JS_NewObject(ctx);
                JS_SetPropertyStr(ctx, item, "bssid", JS_NewString(ctx, cols[0].c_str()));
                JS_SetPropertyStr(ctx, item, "rssi", JS_NewInt32(ctx, std::atoi(cols[2].c_str())));
                JS_SetPropertyStr(ctx, item, "ssid", JS_NewString(ctx, ssid.c_str()));
                JS_SetPropertyUint32(ctx, arr, idx++, item);
            }
        }
    }
    invokeSuccessIfPresent(ctx, argc, argv, arr);
    return arr;
}

JSValue js_wifi_connect(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string ssid, psk;
    if (argc >= 2 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        const char *p = JS_ToCString(ctx, argv[1]);
        if (s) { ssid = s; JS_FreeCString(ctx, s); }
        if (p) { psk = p; JS_FreeCString(ctx, p); }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        JSValue sv = JS_GetPropertyStr(ctx, argv[0], "ssid");
        JSValue pv = JS_GetPropertyStr(ctx, argv[0], "password");
        const char *s = JS_IsString(sv) ? JS_ToCString(ctx, sv) : nullptr;
        const char *p = JS_IsString(pv) ? JS_ToCString(ctx, pv) : nullptr;
        if (s) { ssid = s; JS_FreeCString(ctx, s); }
        if (p) { psk = p; JS_FreeCString(ctx, p); }
        JS_FreeValue(ctx, sv);
        JS_FreeValue(ctx, pv);
    }
    auto cleanQuote = [](const std::string &in) {
        std::string o;
        for (char c : in) {
            if (c != '\'' && c != '"' && c != '\\' && c != '$' && c != '`') o.push_back(c);
        }
        return o;
    };
    ssid = cleanQuote(ssid);
    psk = cleanQuote(psk);
    if (ssid.empty()) return JS_FALSE;

    std::string netId = runCmdCapture("wpa_cli -i wlan0 add_network 2>/dev/null");
    int nid = std::atoi(netId.c_str());
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "wpa_cli -i wlan0 set_network %d ssid '\"%s\"' >/dev/null 2>&1", nid, ssid.c_str());
    (void)system(cmd);
    if (psk.empty()) {
        snprintf(cmd, sizeof(cmd), "wpa_cli -i wlan0 set_network %d key_mgmt NONE >/dev/null 2>&1", nid);
    } else {
        snprintf(cmd, sizeof(cmd), "wpa_cli -i wlan0 set_network %d psk '\"%s\"' >/dev/null 2>&1", nid, psk.c_str());
    }
    (void)system(cmd);
    snprintf(cmd, sizeof(cmd),
             "(wpa_cli -i wlan0 select_network %d && wpa_cli -i wlan0 save_config) >/dev/null 2>&1 &", nid);
    (void)system(cmd);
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

int genericCModuleInit(JSContext *c, JSModuleDef *m) {
    JSAtom nameAtom = JS_GetModuleName(c, m);
    const char *mname = JS_AtomToCString(c, nameAtom);
    JS_FreeAtom(c, nameAtom);
    if (!mname) return -1;
    auto it = g_modSpecs.find(mname);
    JS_FreeCString(c, mname);
    if (it == g_modSpecs.end()) return -1;

    const ModSpec &spec = it->second;
    JSValue defObj = JS_NewObject(c);
    for (size_t i = 0; i < spec.count; ++i) {
        JSValue fnVal = JS_NewCFunction(c, spec.list[i].fn, spec.list[i].name, spec.list[i].nargs);
        JS_SetPropertyStr(c, defObj, spec.list[i].name, JS_DupValue(c, fnVal));
        JS_SetModuleExport(c, m, spec.list[i].name, fnVal);
    }
    if (spec.alias) {
        JS_SetModuleExport(c, m, spec.alias, JS_DupValue(c, defObj));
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
        {"connect", js_wifi_connect, 2},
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
