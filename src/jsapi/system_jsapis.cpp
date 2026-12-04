// SPDX-License-Identifier: MIT
#include "openfalcon/system_jsapis.h"
#include "openfalcon/aid_client.h"
#include "openfalcon/audio_player.h"
#include "openfalcon/device_identity.h"
#include "openfalcon/power_manager.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <fstream>
#include <mutex>
#include <sstream>
#include <sys/statvfs.h>
#include <thread>
#include <unordered_map>
#include <vector>
#include <unistd.h>

namespace openfalcon {

namespace {

static WlCairoWindow *g_win = nullptr;
static PackageManager *g_pkg = nullptr;
static PowerManager *g_pwr = nullptr;
static SystemSessionHooks g_hooks;
static uint64_t g_imeSeq = 1;
static uint64_t g_wifiScanSeq = 1;
static uint64_t g_httpReqSeq = 1;

std::string resolveAppLocalPath(JSContext *ctx, const std::string &p);
std::string extractOptStrProp(JSContext *ctx, JSValueConst v, const char *prop, const std::string &def = "");
void registerAidEventListener(JSContext *ctx, const char *mapProp, int argc, JSValueConst *argv);
void unregisterAidEventListener(JSContext *ctx, const char *mapProp, int argc, JSValueConst *argv);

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

    char uuidBuf[40];
    snprintf(uuidBuf, sizeof(uuidBuf), "a56a98a0-0000-4000-8000-%012llx",
             static_cast<unsigned long long>(g_imeSeq++));
    std::string uuid(uuidBuf);
    g_win->openIme(uuid, initText, placeholder, maxLen,
        [ctx](const std::string &id, const std::string &finalText, bool confirmed) {
            DomBridge *dom = DomBridge::fromContext(ctx);
            if (!dom) return;
            std::string jsonPayload =
                std::string("{\"text\":\"") + escapeJson(finalText) +
                "\",\"editConfirmed\":" + (confirmed ? "true" : "false") +
                ",\"editCanceled\":" + (confirmed ? "false" : "true") + "}";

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
                }
                JS_FreeValue(ctx, arr);
            }
            JS_FreeValue(ctx, map);

            JSValue falcon = JS_GetPropertyStr(ctx, global, "$falcon");
            if (JS_IsObject(falcon)) {
                JSValue trig = JS_GetPropertyStr(ctx, falcon, "trigger");
                if (JS_IsFunction(ctx, trig)) {
                    JSValue evObj = JS_ParseJSON(ctx, jsonPayload.c_str(), jsonPayload.size(), "<ime_ev>");
                    JSValue tArgs[2] = {JS_NewString(ctx, "textEditFinished"), evObj};
                    JSValue r = JS_Call(ctx, trig, falcon, 2, tArgs);
                    JS_FreeValue(ctx, r);
                    JS_FreeValue(ctx, tArgs[0]);
                    JS_FreeValue(ctx, tArgs[1]);
                }
                JS_FreeValue(ctx, trig);
            }
            JS_FreeValue(ctx, falcon);
            JS_FreeValue(ctx, global);

            JSContext *c1 = nullptr;
            while (JS_ExecutePendingJob(JS_GetRuntime(ctx), &c1) > 0) {}
            dom->markWindowDirty();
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

PenGripHand currentGripHand() {
    return g_win ? g_win->gripHand() : queryGripHand();
}

JSValue buildGripConfigJsObject(JSContext *ctx, PenGripHand hand) {
    JSValue obj = JS_NewObject(ctx);
    const char *handStr = gripHandToString(hand);
    const char *ocrDir = ocrStitchDirectionToString(hand);
    int rotDeg = gripHandScreenRotationDeg(hand);
    int axisSign = static_cast<int>(gripHandToOcrStitchDirection(hand));
    JS_SetPropertyStr(ctx, obj, "gripHand", JS_NewString(ctx, handStr));
    JS_SetPropertyStr(ctx, obj, "handMode", JS_NewString(ctx, handStr));
    JS_SetPropertyStr(ctx, obj, "screenRotation", JS_NewInt32(ctx, rotDeg));
    JS_SetPropertyStr(ctx, obj, "ocrStitchDirection", JS_NewString(ctx, ocrDir));
    JS_SetPropertyStr(ctx, obj, "ocrScanAxisSign", JS_NewInt32(ctx, axisSign));
    JS_SetPropertyStr(ctx, obj, "ocrSensorFlip180", JS_NewBool(ctx, isOcrSensorRotated180(hand)));
    return obj;
}

JSValue js_global_getGripHand(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, gripHandToString(currentGripHand()));
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_global_getGripConfig(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue obj = buildGripConfigJsObject(ctx, currentGripHand());
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_global_getOcrStitchDirection(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue v = JS_NewString(ctx, ocrStitchDirectionToString(currentGripHand()));
    invokeSuccessIfPresent(ctx, argc, argv, v);
    return v;
}

JSValue js_global_setGripHand(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    PenGripHand hand = currentGripHand();
    if (argc > 0) {
        if (JS_IsString(argv[0])) {
            const char *s = JS_ToCString(ctx, argv[0]);
            if (s) {
                hand = parseGripHand(s, hand);
                JS_FreeCString(ctx, s);
            }
        } else if (JS_IsNumber(argv[0])) {
            int32_t num = 1;
            JS_ToInt32(ctx, &num, argv[0]);
            hand = (num == 0) ? PenGripHand::Left : PenGripHand::Right;
        } else if (JS_IsObject(argv[0])) {
            for (const char *k : {"gripHand", "handMode", "hand", "mode", "value"}) {
                JSValue pv = JS_GetPropertyStr(ctx, argv[0], k);
                if (JS_IsString(pv)) {
                    const char *s = JS_ToCString(ctx, pv);
                    if (s) {
                        hand = parseGripHand(s, hand);
                        JS_FreeCString(ctx, s);
                    }
                    JS_FreeValue(ctx, pv);
                    break;
                } else if (JS_IsNumber(pv)) {
                    int32_t num = 1;
                    JS_ToInt32(ctx, &num, pv);
                    hand = (num == 0) ? PenGripHand::Left : PenGripHand::Right;
                    JS_FreeValue(ctx, pv);
                    break;
                }
                JS_FreeValue(ctx, pv);
            }
        }
    }

    saveGripHand(hand);
    if (g_win) {
        g_win->setGripHand(hand);
    }

    JSValue payload = buildGripConfigJsObject(ctx, hand);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, "__of_global_evmap");
    if (JS_IsObject(map)) {
        JSValue arr = JS_GetPropertyStr(ctx, map, "gripHandChanged");
        if (JS_IsArray(ctx, arr)) {
            uint32_t len = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &len, lv);
            JS_FreeValue(ctx, lv);
            for (uint32_t i = 0; i < len; ++i) {
                JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
                if (JS_IsFunction(ctx, fn)) {
                    JSValue r = JS_Call(ctx, fn, global, 1, &payload);
                    JS_FreeValue(ctx, r);
                }
                JS_FreeValue(ctx, fn);
            }
        }
        JS_FreeValue(ctx, arr);
    }
    JS_FreeValue(ctx, map);

    JSValue falcon = JS_GetPropertyStr(ctx, global, "$falcon");
    if (JS_IsObject(falcon)) {
        JSValue trig = JS_GetPropertyStr(ctx, falcon, "trigger");
        if (JS_IsFunction(ctx, trig)) {
            JSValue tArgs[2] = {JS_NewString(ctx, "gripHandChanged"), JS_DupValue(ctx, payload)};
            JSValue r = JS_Call(ctx, trig, falcon, 2, tArgs);
            JS_FreeValue(ctx, r);
            JS_FreeValue(ctx, tArgs[0]);
            JS_FreeValue(ctx, tArgs[1]);
        }
        JS_FreeValue(ctx, trig);
    }
    JS_FreeValue(ctx, falcon);
    JS_FreeValue(ctx, global);

    invokeSuccessIfPresent(ctx, argc, argv, payload);
    JS_FreeValue(ctx, payload);
    return JS_NewString(ctx, gripHandToString(hand));
}

// ======================= "systemInfo" module =======================
JSValue js_sysinfo_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue obj = JS_NewObject(ctx);
    std::string sn = queryDeviceSerial();
    std::string sku = queryDeviceSku();
    std::string mac = queryDeviceWifiMac();
    PenGripHand grip = currentGripHand();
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
    JS_SetPropertyStr(ctx, obj, "gripHand", JS_NewString(ctx, gripHandToString(grip)));
    JS_SetPropertyStr(ctx, obj, "handMode", JS_NewString(ctx, gripHandToString(grip)));
    JS_SetPropertyStr(ctx, obj, "screenRotation", JS_NewInt32(ctx, gripHandScreenRotationDeg(grip)));
    JS_SetPropertyStr(ctx, obj, "ocrStitchDirection", JS_NewString(ctx, ocrStitchDirectionToString(grip)));
    JS_SetPropertyStr(ctx, obj, "gpuAccelerated", JS_NewBool(ctx, g_win && g_win->isGpuAccelerated()));
    JS_SetPropertyStr(ctx, obj, "renderer", JS_NewString(ctx, g_win ? g_win->rendererName().c_str() : "Cairo-SHM"));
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
// RK817 DAC Playback Volume register spans 0..255 (-95.00 dB .. -1.12 dB, 0.375 dB/step).
// Linear percentage (e.g. 40% -> raw 102 = -57.4 dB) is virtually inaudible, so we map
// 1..100% linearly in dB across 148..252 (-40.5 dB .. -2.25 dB), and 0% -> 0 (mute).
int rk817RawToPercent(int raw) {
    if (raw <= 0) return 0;
    if (raw < 148) return std::clamp((raw * 10 + 74) / 148, 1, 10);
    int clamped = std::min(raw, 252);
    return std::clamp(1 + ((clamped - 148) * 99 + 52) / 104, 1, 100);
}

int percentToRk817Raw(int pct) {
    pct = std::clamp(pct, 0, 100);
    if (pct == 0) return 0;
    return 148 + ((pct - 1) * 104 + 49) / 99;
}

JSValue js_volume_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    int pct = 65;
    std::string dacOut = runCmdCapture("amixer -c 0 cget name='DAC Playback Volume' 2>/dev/null");
    size_t valPos = dacOut.find("values=");
    if (valPos != std::string::npos) {
        int raw = std::atoi(dacOut.c_str() + valPos + 7);
        pct = rk817RawToPercent(raw);
    } else {
        std::string out = runCmdCapture("amixer sget Master 2>/dev/null");
        size_t lb = out.find('[');
        size_t pc = (lb != std::string::npos) ? out.find("%]", lb) : std::string::npos;
        if (pc != std::string::npos) {
            pct = std::clamp(std::atoi(out.substr(lb + 1, pc - lb - 1).c_str()), 0, 100);
        }
    }
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "volume", JS_NewInt32(ctx, pct));
    JS_SetPropertyStr(ctx, obj, "value", JS_NewInt32(ctx, pct));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_volume_set(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    int32_t pct = 65;
    if (argc > 0) {
        if (JS_IsNumber(argv[0])) {
            double d = 65.0;
            JS_ToFloat64(ctx, &d, argv[0]);
            pct = static_cast<int32_t>(std::lround(d));
        } else if (JS_IsObject(argv[0])) {
            for (const char *k : {"volume", "value", "level"}) {
                JSValue v = JS_GetPropertyStr(ctx, argv[0], k);
                if (JS_IsNumber(v)) {
                    double d = 65.0;
                    JS_ToFloat64(ctx, &d, v);
                    pct = static_cast<int32_t>(std::lround(d));
                    JS_FreeValue(ctx, v);
                    break;
                }
                JS_FreeValue(ctx, v);
            }
        }
    }
    pct = std::clamp<int32_t>(pct, 0, 100);
    int raw = percentToRk817Raw(pct);
    char cmd[220];
    snprintf(cmd, sizeof(cmd),
             "(amixer -c 0 cset name='DAC Playback Volume' %d,%d || amixer -q sset DAC %d || amixer -q sset Master %d%%) >/dev/null 2>&1",
             raw, raw, raw, static_cast<int>(pct));
    (void)system(cmd);

    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "volume", JS_NewInt32(ctx, pct));
    JS_SetPropertyStr(ctx, obj, "value", JS_NewInt32(ctx, pct));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    JS_FreeValue(ctx, obj);
    return JS_NewInt32(ctx, pct);
}

void emitSoundEventToMap(JSContext *ctx, const char *mapProp, const char *evName,
                         const std::string &uuid, JSValueConst evObj) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, mapProp);
    if (JS_IsObject(map)) {
        JSValue arr = JS_GetPropertyStr(ctx, map, evName);
        if (JS_IsArray(ctx, arr)) {
            uint32_t len = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &len, lv);
            JS_FreeValue(ctx, lv);
            for (uint32_t i = 0; i < len; ++i) {
                JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
                if (JS_IsFunction(ctx, fn)) {
                    JSValue cbArgs[2] = {
                        JS_NewString(ctx, uuid.c_str()),
                        JS_DupValue(ctx, evObj)
                    };
                    JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 2, cbArgs);
                    JS_FreeValue(ctx, r);
                    JS_FreeValue(ctx, cbArgs[0]);
                    JS_FreeValue(ctx, cbArgs[1]);
                }
                JS_FreeValue(ctx, fn);
            }
        }
        JS_FreeValue(ctx, arr);
    }
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);
}

JSValue js_sound_playFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string rawSrc;
    int64_t startMs = 0;
    double rate = 1.0;
    double vol = AudioPlayerEngine::instance().volume();
    bool loop = false;
    bool hasOptsObject = false;

    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) {
            rawSrc = s;
            JS_FreeCString(ctx, s);
        }
        if (argc >= 2 && JS_IsNumber(argv[1])) {
            double d = 0.0;
            if (JS_ToFloat64(ctx, &d, argv[1]) == 0 && d > 0.0) {
                startMs = static_cast<int64_t>(std::llround(d));
            }
        }
        if (argc >= 3 && JS_IsNumber(argv[2])) {
            double r = 1.0;
            if (JS_ToFloat64(ctx, &r, argv[2]) == 0 && r > 0.05) {
                rate = r;
            }
        }
        // Note: argv[3] / argv[4] in SoundPlayer.playFile(path, posMs, rate, interrupt, autoPlay)
        // are NOT loop flags; loop defaults to false unless explicitly specified via options object.
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        hasOptsObject = true;
        for (const char *k : {"src", "url", "path", "filePath", "file"}) {
            JSValue sv = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsString(sv)) {
                const char *s = JS_ToCString(ctx, sv);
                if (s) {
                    rawSrc = s;
                    JS_FreeCString(ctx, s);
                }
                JS_FreeValue(ctx, sv);
                if (!rawSrc.empty()) break;
            } else {
                JS_FreeValue(ctx, sv);
            }
        }
        for (const char *k : {"startPosition", "position", "startMs", "offset"}) {
            JSValue pv = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsNumber(pv)) {
                double d = 0.0;
                if (JS_ToFloat64(ctx, &d, pv) == 0 && d > 0.0) {
                    startMs = static_cast<int64_t>(std::llround(d));
                }
                JS_FreeValue(ctx, pv);
                break;
            }
            JS_FreeValue(ctx, pv);
        }
        for (const char *k : {"rate", "playbackRate", "speed"}) {
            JSValue rv = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsNumber(rv)) {
                double r = 1.0;
                if (JS_ToFloat64(ctx, &r, rv) == 0 && r > 0.05) {
                    rate = r;
                }
                JS_FreeValue(ctx, rv);
                break;
            }
            JS_FreeValue(ctx, rv);
        }
        JSValue vv = JS_GetPropertyStr(ctx, argv[0], "volume");
        if (JS_IsNumber(vv)) {
            double v = 1.0;
            if (JS_ToFloat64(ctx, &v, vv) == 0 && v >= 0.0) {
                vol = (v > 1.0) ? (v / 100.0) : v;
            }
        }
        JS_FreeValue(ctx, vv);

        JSValue lv = JS_GetPropertyStr(ctx, argv[0], "loop");
        if (JS_IsBool(lv)) loop = JS_ToBool(ctx, lv) > 0;
        JS_FreeValue(ctx, lv);
    }

    std::string resolvedSrc = resolveAppLocalPath(ctx, rawSrc);
    std::string appId = JQuick::getAppid(ctx);
    auto looper = JQuick::getJSLooper(JS_GetRuntime(ctx));

    std::string uuid, err;
    bool ok = AudioPlayerEngine::instance().play(
        appId, resolvedSrc, startMs, rate, vol, loop, uuid, err,
        [looper, ctx](const std::string &ev, const std::string &streamUuid,
                      const std::string &, int64_t posMs, const std::string &errMsg) {
            if (!looper.get()) return;
            class SoundEventTask : public JQuick::Task {
            public:
                JSContext *mCtx;
                std::string mEvent;
                std::string mUuid;
                int64_t mPosMs;
                std::string mErr;
                SoundEventTask(JSContext *c, std::string e, std::string u, int64_t p, std::string er)
                    : mCtx(c), mEvent(std::move(e)), mUuid(std::move(u)), mPosMs(p), mErr(std::move(er)) {}
                void run() override {
                    DomBridge *dom = DomBridge::fromContext(mCtx);
                    if (!dom) return;

                    JSValue evObj = JS_NewObject(mCtx);
                    JS_SetPropertyStr(mCtx, evObj, "uuid", JS_NewString(mCtx, mUuid.c_str()));
                    JS_SetPropertyStr(mCtx, evObj, "id", JS_NewString(mCtx, mUuid.c_str()));
                    JS_SetPropertyStr(mCtx, evObj, "position", JS_NewInt64(mCtx, mPosMs));
                    if (mEvent == "finish") {
                        JS_SetPropertyStr(mCtx, evObj, "state", JS_NewString(mCtx, "stopped"));
                        for (const char *n : {"playFinished", "finish", "ended", "complete", "stateChanged"}) {
                            emitSoundEventToMap(mCtx, "__of_sound_evmap", n, mUuid, evObj);
                        }
                        emitSoundEventToMap(mCtx, "__of_global_evmap", "playFinished", mUuid, evObj);
                    } else if (mEvent == "error") {
                        JS_SetPropertyStr(mCtx, evObj, "state", JS_NewString(mCtx, "error"));
                        JS_SetPropertyStr(mCtx, evObj, "error", JS_NewString(mCtx, mErr.c_str()));
                        JS_SetPropertyStr(mCtx, evObj, "message", JS_NewString(mCtx, mErr.c_str()));
                        for (const char *n : {"playError", "error", "stateChanged"}) {
                            emitSoundEventToMap(mCtx, "__of_sound_evmap", n, mUuid, evObj);
                        }
                        emitSoundEventToMap(mCtx, "__of_global_evmap", "playError", mUuid, evObj);
                    }
                    JS_FreeValue(mCtx, evObj);

                    JSContext *c1 = nullptr;
                    while (JS_ExecutePendingJob(JS_GetRuntime(mCtx), &c1) > 0) {}
                    dom->markWindowDirty();
                }
            };
            looper->enqueueAt(new SoundEventTask(ctx, ev, streamUuid, posMs, errMsg),
                              jquick_get_current_time(), 0);
        });

    if (!ok) {
        std::string msg = err.empty() ? "audio playback failed" : err;
        if (hasOptsObject) {
            JSValue errObj = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, errObj, "error", JS_NewString(ctx, msg.c_str()));
            JS_SetPropertyStr(ctx, errObj, "message", JS_NewString(ctx, msg.c_str()));
            bool handled = false;
            JSValue failFn = JS_GetPropertyStr(ctx, argv[0], "fail");
            if (JS_IsFunction(ctx, failFn)) {
                handled = true;
                JSValue r = JS_Call(ctx, failFn, argv[0], 1, &errObj);
                JS_FreeValue(ctx, r);
            }
            JS_FreeValue(ctx, failFn);
            JSValue compFn = JS_GetPropertyStr(ctx, argv[0], "complete");
            if (JS_IsFunction(ctx, compFn)) {
                JSValue r = JS_Call(ctx, compFn, argv[0], 1, &errObj);
                JS_FreeValue(ctx, r);
            }
            JS_FreeValue(ctx, compFn);
            JS_FreeValue(ctx, errObj);
            if (handled) return JS_NewString(ctx, "");
        }
        return JS_ThrowInternalError(ctx, "%s", msg.c_str());
    }

    JSValue uuidVal = JS_NewString(ctx, uuid.c_str());
    if (hasOptsObject) {
        invokeSuccessIfPresent(ctx, argc, argv, uuidVal);
    }
    return uuidVal;
}

std::string extractOptionalUuidArg(JSContext *ctx, int argc, JSValueConst *argv) {
    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        std::string u = s ? s : "";
        if (s) JS_FreeCString(ctx, s);
        return u;
    }
    if (argc >= 1 && JS_IsObject(argv[0])) {
        JSValue uv = JS_GetPropertyStr(ctx, argv[0], "uuid");
        std::string u;
        if (JS_IsString(uv)) {
            const char *s = JS_ToCString(ctx, uv);
            if (s) { u = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, uv);
        return u;
    }
    return {};
}

JSValue js_sound_pause(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid = extractOptionalUuidArg(ctx, argc, argv);
    if (uuid.empty()) {
        std::string callerApp = JQuick::getAppid(ctx);
        auto st = AudioPlayerEngine::instance().status();
        if (!callerApp.empty() && callerApp != "openpen-home" && st.active && st.appId != callerApp) {
            return JS_FALSE;
        }
    }
    bool ok = AudioPlayerEngine::instance().pause(uuid);
    return JS_NewBool(ctx, ok);
}

JSValue js_sound_resume(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid = extractOptionalUuidArg(ctx, argc, argv);
    if (uuid.empty()) {
        std::string callerApp = JQuick::getAppid(ctx);
        auto st = AudioPlayerEngine::instance().status();
        if (!callerApp.empty() && callerApp != "openpen-home" && st.active && st.appId != callerApp) {
            return JS_FALSE;
        }
    }
    bool ok = AudioPlayerEngine::instance().resume(uuid);
    return JS_NewBool(ctx, ok);
}

JSValue js_sound_stop(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid = extractOptionalUuidArg(ctx, argc, argv);
    if (!uuid.empty()) {
        return JS_NewBool(ctx, AudioPlayerEngine::instance().stop(uuid));
    }
    std::string callerApp = JQuick::getAppid(ctx);
    if (callerApp.empty() || callerApp == "openpen-home") {
        return JS_NewBool(ctx, AudioPlayerEngine::instance().stop(""));
    }
    AudioPlayerEngine::instance().stopForApp(callerApp);
    return JS_TRUE;
}

JSValue js_sound_seek(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid;
    int64_t posMs = 0;
    if (argc >= 2 && JS_IsString(argv[0]) && JS_IsNumber(argv[1])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { uuid = s; JS_FreeCString(ctx, s); }
        double d = 0.0;
        JS_ToFloat64(ctx, &d, argv[1]);
        posMs = std::max<int64_t>(0, static_cast<int64_t>(std::llround(d)));
    } else if (argc >= 1 && JS_IsNumber(argv[0])) {
        double d = 0.0;
        JS_ToFloat64(ctx, &d, argv[0]);
        posMs = std::max<int64_t>(0, static_cast<int64_t>(std::llround(d)));
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        uuid = extractOptionalUuidArg(ctx, argc, argv);
        for (const char *k : {"position", "time", "offset", "positionMs"}) {
            JSValue pv = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsNumber(pv)) {
                double d = 0.0;
                JS_ToFloat64(ctx, &d, pv);
                posMs = std::max<int64_t>(0, static_cast<int64_t>(std::llround(d)));
                JS_FreeValue(ctx, pv);
                break;
            }
            JS_FreeValue(ctx, pv);
        }
    }
    return JS_NewBool(ctx, AudioPlayerEngine::instance().seek(posMs, uuid));
}

JSValue js_sound_setRate(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string uuid;
    double rate = 1.0;
    if (argc >= 2 && JS_IsString(argv[0]) && JS_IsNumber(argv[1])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { uuid = s; JS_FreeCString(ctx, s); }
        JS_ToFloat64(ctx, &rate, argv[1]);
    } else if (argc >= 1 && JS_IsNumber(argv[0])) {
        JS_ToFloat64(ctx, &rate, argv[0]);
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        uuid = extractOptionalUuidArg(ctx, argc, argv);
        for (const char *k : {"rate", "playbackRate", "speed"}) {
            JSValue rv = JS_GetPropertyStr(ctx, argv[0], k);
            if (JS_IsNumber(rv)) {
                JS_ToFloat64(ctx, &rate, rv);
                JS_FreeValue(ctx, rv);
                break;
            }
            JS_FreeValue(ctx, rv);
        }
    }
    return JS_NewBool(ctx, AudioPlayerEngine::instance().setRate(rate, uuid));
}

JSValue js_sound_setVolume(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    double vol = 1.0;
    if (argc >= 1 && JS_IsNumber(argv[0])) {
        JS_ToFloat64(ctx, &vol, argv[0]);
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        JSValue vv = JS_GetPropertyStr(ctx, argv[0], "volume");
        if (JS_IsNumber(vv)) JS_ToFloat64(ctx, &vol, vv);
        JS_FreeValue(ctx, vv);
    }
    if (vol > 1.0) vol /= 100.0;
    AudioPlayerEngine::instance().setVolume(vol);
    return JS_TRUE;
}

JSValue js_sound_getVolume(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    return JS_NewFloat64(ctx, AudioPlayerEngine::instance().volume());
}

JSValue js_sound_isPlaying(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    auto st = AudioPlayerEngine::instance().status();
    return JS_NewBool(ctx, st.playing);
}

JSValue js_sound_getPosition(JSContext *ctx, JSValueConst, int, JSValueConst *) {
    auto st = AudioPlayerEngine::instance().status();
    return JS_NewInt64(ctx, st.positionMs);
}

JSValue js_sound_getStatus(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto st = AudioPlayerEngine::instance().status();
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "active", JS_NewBool(ctx, st.active));
    JS_SetPropertyStr(ctx, obj, "playing", JS_NewBool(ctx, st.playing));
    JS_SetPropertyStr(ctx, obj, "paused", JS_NewBool(ctx, st.paused));
    JS_SetPropertyStr(ctx, obj, "uuid", JS_NewString(ctx, st.uuid.c_str()));
    JS_SetPropertyStr(ctx, obj, "appid", JS_NewString(ctx, st.appId.c_str()));
    JS_SetPropertyStr(ctx, obj, "positionMs", JS_NewInt64(ctx, st.positionMs));
    JS_SetPropertyStr(ctx, obj, "position", JS_NewInt64(ctx, st.positionMs));
    JS_SetPropertyStr(ctx, obj, "rate", JS_NewFloat64(ctx, st.rate));
    JS_SetPropertyStr(ctx, obj, "volume", JS_NewFloat64(ctx, st.volume));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_sound_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    registerAidEventListener(ctx, "__of_sound_evmap", argc, argv);
    return JS_UNDEFINED;
}

JSValue js_sound_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    unregisterAidEventListener(ctx, "__of_sound_evmap", argc, argv);
    return JS_UNDEFINED;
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

        std::thread([looper, ctx, key]() {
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
                std::string mKey;
                std::vector<WifiScanEntry> mEntries;
                WifiScanDoneTask(JSContext *c, std::string k, std::vector<WifiScanEntry> &&ents)
                    : mCtx(c), mKey(std::move(k)), mEntries(std::move(ents)) {}
                void run() override {
                    DomBridge *dom = DomBridge::fromContext(mCtx);
                    if (!dom) return;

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
                    dom->markWindowDirty();
                }
            };
            looper->enqueueAt(new WifiScanDoneTask(ctx, key, std::move(results)),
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

// ======================= "http" / "$http" / "fetch" module =======================
struct HttpRequestSpec {
    std::string url;
    std::string method = "GET";
    std::string body;
    std::vector<std::pair<std::string, std::string>> headers;
    long timeoutMs = 12000;
    bool parseJsonData = false;
};

struct HttpResponseData {
    bool netOk = false;
    int statusCode = 0;
    std::string body;
    std::string errorMsg;
    std::vector<std::pair<std::string, std::string>> headers;
};

class HttpCurlApi {
public:
    static HttpCurlApi &instance() {
        static HttpCurlApi inst;
        return inst;
    }

    bool ready() const { return mReady; }

    HttpResponseData perform(const HttpRequestSpec &req) {
        if (!mReady) return performCliFallback(req);

        HttpResponseData out;
        void *curl = mEasyInit();
        if (!curl) {
            out.errorMsg = "curl_easy_init failed";
            return out;
        }

        void *slist = nullptr;
        for (const auto &kv : req.headers) {
            if (kv.first.empty()) continue;
            std::string line = kv.first + ": " + kv.second;
            slist = mSlistAppend(slist, line.c_str());
        }

        mEasySetopt(curl, 10002 /*CURLOPT_URL*/, req.url.c_str());
        mEasySetopt(curl, 52 /*CURLOPT_FOLLOWLOCATION*/, 1L);
        mEasySetopt(curl, 68 /*CURLOPT_MAXREDIRS*/, 5L);
        mEasySetopt(curl, 99 /*CURLOPT_NOSIGNAL*/, 1L);
        mEasySetopt(curl, 156 /*CURLOPT_CONNECTTIMEOUT_MS*/, std::min<long>(req.timeoutMs, 6000L));
        mEasySetopt(curl, 155 /*CURLOPT_TIMEOUT_MS*/, req.timeoutMs);
        mEasySetopt(curl, 10018 /*CURLOPT_USERAGENT*/, "OpenFalcon/1.0 (Linux; aarch64; X3S)");
        mEasySetopt(curl, 10102 /*CURLOPT_ACCEPT_ENCODING*/, "");
        if (slist) {
            mEasySetopt(curl, 10023 /*CURLOPT_HTTPHEADER*/, slist);
        }
        if (req.method != "GET") {
            mEasySetopt(curl, 10036 /*CURLOPT_CUSTOMREQUEST*/, req.method.c_str());
        }
        if (!req.body.empty() || req.method == "POST" || req.method == "PUT" || req.method == "PATCH") {
            mEasySetopt(curl, 10015 /*CURLOPT_POSTFIELDS*/, req.body.data());
            mEasySetopt(curl, 60 /*CURLOPT_POSTFIELDSIZE*/, static_cast<long>(req.body.size()));
        }

        mEasySetopt(curl, 20011 /*CURLOPT_WRITEFUNCTION*/, &HttpCurlApi::writeBodyCb);
        mEasySetopt(curl, 10001 /*CURLOPT_WRITEDATA*/, &out.body);
        mEasySetopt(curl, 20079 /*CURLOPT_HEADERFUNCTION*/, &HttpCurlApi::writeHeaderCb);
        mEasySetopt(curl, 10029 /*CURLOPT_HEADERDATA*/, &out.headers);

        int rc = mEasyPerform(curl);
        long httpCode = 0;
        mEasyGetinfo(curl, 0x200002 /*CURLINFO_RESPONSE_CODE*/, &httpCode);
        if (slist) mSlistFreeAll(slist);
        mEasyCleanup(curl);

        out.statusCode = static_cast<int>(httpCode);
        if (rc == 0) {
            out.netOk = true;
        } else {
            out.netOk = false;
            const char *es = mEasyStrerror ? mEasyStrerror(rc) : nullptr;
            out.errorMsg = es ? es : ("curl error " + std::to_string(rc));
        }
        return out;
    }

private:
    using EasyInitFn = void *(*)();
    using EasySetoptFn = int (*)(void *, int, ...);
    using EasyPerformFn = int (*)(void *);
    using EasyGetinfoFn = int (*)(void *, int, ...);
    using EasyCleanupFn = void (*)(void *);
    using EasyStrerrorFn = const char *(*)(int);
    using SlistAppendFn = void *(*)(void *, const char *);
    using SlistFreeAllFn = void (*)(void *);

    EasyInitFn mEasyInit = nullptr;
    EasySetoptFn mEasySetopt = nullptr;
    EasyPerformFn mEasyPerform = nullptr;
    EasyGetinfoFn mEasyGetinfo = nullptr;
    EasyCleanupFn mEasyCleanup = nullptr;
    EasyStrerrorFn mEasyStrerror = nullptr;
    SlistAppendFn mSlistAppend = nullptr;
    SlistFreeAllFn mSlistFreeAll = nullptr;
    bool mReady = false;

    HttpCurlApi() {
        void *h = RTLD_DEFAULT;
        if (!dlsym(h, "curl_easy_init")) {
            h = dlopen("libcurl.so.4", RTLD_LAZY | RTLD_LOCAL);
        }
        if (!h) return;
        mEasyInit = reinterpret_cast<EasyInitFn>(dlsym(h, "curl_easy_init"));
        mEasySetopt = reinterpret_cast<EasySetoptFn>(dlsym(h, "curl_easy_setopt"));
        mEasyPerform = reinterpret_cast<EasyPerformFn>(dlsym(h, "curl_easy_perform"));
        mEasyGetinfo = reinterpret_cast<EasyGetinfoFn>(dlsym(h, "curl_easy_getinfo"));
        mEasyCleanup = reinterpret_cast<EasyCleanupFn>(dlsym(h, "curl_easy_cleanup"));
        mEasyStrerror = reinterpret_cast<EasyStrerrorFn>(dlsym(h, "curl_easy_strerror"));
        mSlistAppend = reinterpret_cast<SlistAppendFn>(dlsym(h, "curl_slist_append"));
        mSlistFreeAll = reinterpret_cast<SlistFreeAllFn>(dlsym(h, "curl_slist_free_all"));
        mReady = mEasyInit && mEasySetopt && mEasyPerform && mEasyGetinfo &&
                 mEasyCleanup && mSlistAppend && mSlistFreeAll;
    }

    static size_t writeBodyCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
        size_t total = size * nmemb;
        auto *buf = static_cast<std::string *>(userdata);
        if (buf->size() + total > 8 * 1024 * 1024) {
            return 0;
        }
        buf->append(ptr, total);
        return total;
    }

    static size_t writeHeaderCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
        size_t total = size * nmemb;
        auto *hdrs = static_cast<std::vector<std::pair<std::string, std::string>> *>(userdata);
        std::string line(ptr, total);
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.rfind("HTTP/", 0) == 0) {
            hdrs->clear();
            return total;
        }
        size_t colon = line.find(':');
        if (colon != std::string::npos && colon > 0) {
            std::string k = line.substr(0, colon);
            std::string v = line.substr(colon + 1);
            size_t b = 0;
            while (b < v.size() && (v[b] == ' ' || v[b] == '\t')) ++b;
            v.erase(0, b);
            hdrs->emplace_back(std::move(k), std::move(v));
        }
        return total;
    }

    static std::string shellQuoteSingle(const std::string &s) {
        std::string out = "'";
        for (char c : s) {
            if (c == '\'') out += "'\\''";
            else out.push_back(c);
        }
        out.push_back('\'');
        return out;
    }

    static HttpResponseData performCliFallback(const HttpRequestSpec &req) {
        HttpResponseData out;
        long sec = std::max<long>(2, (req.timeoutMs + 999) / 1000);
        std::string cmd = "curl -sS -L -m " + std::to_string(sec) + " -X " + shellQuoteSingle(req.method);
        for (const auto &kv : req.headers) {
            if (!kv.first.empty()) {
                cmd += " -H " + shellQuoteSingle(kv.first + ": " + kv.second);
            }
        }
        if (!req.body.empty()) {
            cmd += " --data-raw " + shellQuoteSingle(req.body);
        }
        cmd += " -w '\\n__OF_HTTP_STATUS__:%{http_code}' " + shellQuoteSingle(req.url) + " 2>&1";
        std::string raw = runCmdCapture(cmd);
        const std::string marker = "\n__OF_HTTP_STATUS__:";
        size_t pos = raw.rfind(marker);
        if (pos == std::string::npos) {
            out.errorMsg = raw.empty() ? "curl execution failed" : raw;
            return out;
        }
        std::string codeStr = raw.substr(pos + marker.size());
        out.statusCode = std::atoi(codeStr.c_str());
        out.body = raw.substr(0, pos);
        if (out.statusCode > 0) {
            out.netOk = true;
        } else {
            out.netOk = false;
            out.errorMsg = out.body.empty() ? "network request failed" : out.body;
            out.body.clear();
        }
        return out;
    }
};

std::string urlEncodeComponent(const std::string &s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        }
    }
    return out;
}

JSValue js_http_request_impl(JSContext *ctx, int argc, JSValueConst *argv, const char *forcedMethod) {
    JSValue resolvingFuncs[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(ctx, resolvingFuncs);

    HttpRequestSpec spec;
    if (forcedMethod) spec.method = forcedMethod;

    JSValue optsVal = JS_UNDEFINED;
    JSValue cbVal = JS_UNDEFINED;

    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *u = JS_ToCString(ctx, argv[0]);
        if (u) { spec.url = u; JS_FreeCString(ctx, u); }
        if (argc >= 2 && JS_IsFunction(ctx, argv[1])) {
            cbVal = argv[1];
        } else if (argc >= 2 && JS_IsObject(argv[1])) {
            optsVal = argv[1];
            if (argc >= 3 && JS_IsFunction(ctx, argv[2])) cbVal = argv[2];
        } else if (argc >= 2 && forcedMethod && strcmp(forcedMethod, "POST") == 0 && JS_IsString(argv[1])) {
            const char *b = JS_ToCString(ctx, argv[1]);
            if (b) { spec.body = b; JS_FreeCString(ctx, b); }
            if (argc >= 3 && JS_IsFunction(ctx, argv[2])) cbVal = argv[2];
        }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        optsVal = argv[0];
        if (argc >= 2 && JS_IsFunction(ctx, argv[1])) {
            cbVal = argv[1];
        }
    }

    bool hasContentType = false;
    if (JS_IsObject(optsVal)) {
        JSValue uv = JS_GetPropertyStr(ctx, optsVal, "url");
        if (JS_IsString(uv)) {
            const char *s = JS_ToCString(ctx, uv);
            if (s) { spec.url = s; JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, uv);

        if (!forcedMethod) {
            JSValue mv = JS_GetPropertyStr(ctx, optsVal, "method");
            if (JS_IsString(mv)) {
                const char *s = JS_ToCString(ctx, mv);
                if (s && s[0]) {
                    spec.method = s;
                    for (char &ch : spec.method) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                }
                if (s) JS_FreeCString(ctx, s);
            }
            JS_FreeValue(ctx, mv);
        }

        JSValue tv = JS_GetPropertyStr(ctx, optsVal, "timeout");
        double tnum = 0;
        if (JS_IsNumber(tv) && JS_ToFloat64(ctx, &tnum, tv) == 0 && tnum > 0) {
            // Falcon SDK convention passes timeout in seconds (e.g. 8), while Web/uni-app passes ms (e.g. 8000)
            long ms = (tnum <= 120.0) ? static_cast<long>(tnum * 1000.0) : static_cast<long>(tnum);
            spec.timeoutMs = std::clamp<long>(ms, 1000L, 60000L);
        }
        JS_FreeValue(ctx, tv);

        for (const char *hk : {"headers", "header"}) {
            JSValue hv = JS_GetPropertyStr(ctx, optsVal, hk);
            if (JS_IsObject(hv)) {
                JSPropertyEnum *tab = nullptr;
                uint32_t len = 0;
                if (JS_GetOwnPropertyNames(ctx, &tab, &len, hv, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
                    for (uint32_t i = 0; i < len; ++i) {
                        const char *k = JS_AtomToCString(ctx, tab[i].atom);
                        JSValue vv = JS_GetProperty(ctx, hv, tab[i].atom);
                        const char *vs = JS_ToCString(ctx, vv);
                        if (k && vs) {
                            std::string ks(k);
                            std::string low = ks;
                            for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                            if (low == "content-type") hasContentType = true;
                            spec.headers.emplace_back(std::move(ks), std::string(vs));
                        }
                        if (vs) JS_FreeCString(ctx, vs);
                        if (k) JS_FreeCString(ctx, k);
                        JS_FreeValue(ctx, vv);
                        JS_FreeAtom(ctx, tab[i].atom);
                    }
                    js_free(ctx, tab);
                }
            }
            JS_FreeValue(ctx, hv);
        }

        JSValue dv = JS_GetPropertyStr(ctx, optsVal, "body");
        if (JS_IsUndefined(dv)) {
            JS_FreeValue(ctx, dv);
            dv = JS_GetPropertyStr(ctx, optsVal, "data");
        }
        if (!JS_IsUndefined(dv) && !JS_IsNull(dv)) {
            if (JS_IsString(dv)) {
                const char *s = JS_ToCString(ctx, dv);
                if (s) { spec.body = s; JS_FreeCString(ctx, s); }
            } else if (JS_IsObject(dv)) {
                if (spec.method == "GET" || spec.method == "HEAD") {
                    JSPropertyEnum *tab = nullptr;
                    uint32_t len = 0;
                    if (JS_GetOwnPropertyNames(ctx, &tab, &len, dv, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
                        std::string qs;
                        for (uint32_t i = 0; i < len; ++i) {
                            const char *k = JS_AtomToCString(ctx, tab[i].atom);
                            JSValue vv = JS_GetProperty(ctx, dv, tab[i].atom);
                            if (!JS_IsUndefined(vv) && !JS_IsNull(vv)) {
                                const char *vs = JS_ToCString(ctx, vv);
                                if (k && vs) {
                                    if (!qs.empty()) qs.push_back('&');
                                    qs += urlEncodeComponent(k) + "=" + urlEncodeComponent(vs);
                                }
                                if (vs) JS_FreeCString(ctx, vs);
                            }
                            if (k) JS_FreeCString(ctx, k);
                            JS_FreeValue(ctx, vv);
                            JS_FreeAtom(ctx, tab[i].atom);
                        }
                        js_free(ctx, tab);
                        if (!qs.empty()) {
                            spec.url += (spec.url.find('?') == std::string::npos ? "?" : "&") + qs;
                        }
                    }
                } else {
                    JSValue jsonStr = JS_JSONStringify(ctx, dv, JS_UNDEFINED, JS_UNDEFINED);
                    if (JS_IsString(jsonStr)) {
                        const char *s = JS_ToCString(ctx, jsonStr);
                        if (s) { spec.body = s; JS_FreeCString(ctx, s); }
                    }
                    JS_FreeValue(ctx, jsonStr);
                    if (!hasContentType) {
                        spec.headers.emplace_back("Content-Type", "application/json");
                    }
                }
            }
        }
        JS_FreeValue(ctx, dv);

        for (const char *rk : {"dataType", "responseType"}) {
            JSValue rv = JS_GetPropertyStr(ctx, optsVal, rk);
            if (JS_IsString(rv)) {
                const char *s = JS_ToCString(ctx, rv);
                if (s && strcmp(s, "json") == 0) spec.parseJsonData = true;
                if (s) JS_FreeCString(ctx, s);
            }
            JS_FreeValue(ctx, rv);
        }
    }

    auto looper = JQuick::getJSLooper(JS_GetRuntime(ctx));
    if (spec.url.empty() || !looper.get()) {
        JSValue errObj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, errObj, "statusCode", JS_NewInt32(ctx, 0));
        JS_SetPropertyStr(ctx, errObj, "status", JS_NewInt32(ctx, 0));
        JS_SetPropertyStr(ctx, errObj, "ok", JS_FALSE);
        JS_SetPropertyStr(ctx, errObj, "error", JS_NewString(ctx, "invalid url"));
        JS_SetPropertyStr(ctx, errObj, "message", JS_NewString(ctx, "invalid url"));
        if (JS_IsObject(optsVal)) {
            JSValue failFn = JS_GetPropertyStr(ctx, optsVal, "fail");
            if (JS_IsFunction(ctx, failFn)) {
                JSValue r = JS_Call(ctx, failFn, optsVal, 1, &errObj);
                JS_FreeValue(ctx, r);
            }
            JS_FreeValue(ctx, failFn);
            JSValue compFn = JS_GetPropertyStr(ctx, optsVal, "complete");
            if (JS_IsFunction(ctx, compFn)) {
                JSValue r = JS_Call(ctx, compFn, optsVal, 1, &errObj);
                JS_FreeValue(ctx, r);
            }
            JS_FreeValue(ctx, compFn);
        }
        if (JS_IsFunction(ctx, cbVal)) {
            JSValue r = JS_Call(ctx, cbVal, JS_UNDEFINED, 1, &errObj);
            JS_FreeValue(ctx, r);
        }
        if (JS_IsFunction(ctx, resolvingFuncs[1])) {
            JSValue r = JS_Call(ctx, resolvingFuncs[1], JS_UNDEFINED, 1, &errObj);
            JS_FreeValue(ctx, r);
        }
        JS_FreeValue(ctx, errObj);
        JS_FreeValue(ctx, resolvingFuncs[0]);
        JS_FreeValue(ctx, resolvingFuncs[1]);
        return promise;
    }

    std::string reqKey = "h" + std::to_string(g_httpReqSeq++);

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, "__of_http_cbs");
    if (!JS_IsObject(map)) {
        JS_FreeValue(ctx, map);
        map = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, "__of_http_cbs", JS_DupValue(ctx, map));
    }
    JSValue slot = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, slot, "opts", JS_DupValue(ctx, optsVal));
    JS_SetPropertyStr(ctx, slot, "cb", JS_DupValue(ctx, cbVal));
    JS_SetPropertyStr(ctx, slot, "resolve", resolvingFuncs[0]);
    JS_SetPropertyStr(ctx, slot, "reject", resolvingFuncs[1]);
    JS_SetPropertyStr(ctx, slot, "parseJson", JS_NewBool(ctx, spec.parseJsonData));
    JS_SetPropertyStr(ctx, map, reqKey.c_str(), slot);
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);

    std::thread([looper, ctx, reqKey, spec = std::move(spec)]() mutable {
        HttpResponseData resp = HttpCurlApi::instance().perform(spec);

        class HttpDoneTask : public JQuick::Task {
        public:
            JSContext *mCtx;
            std::string mKey;
            HttpResponseData mResp;
            HttpDoneTask(JSContext *c, std::string k, HttpResponseData &&r)
                : mCtx(c), mKey(std::move(k)), mResp(std::move(r)) {}

            void run() override {
                DomBridge *dom = DomBridge::fromContext(mCtx);
                if (!dom) return;

                JSValue global = JS_GetGlobalObject(mCtx);
                JSValue map = JS_GetPropertyStr(mCtx, global, "__of_http_cbs");
                if (JS_IsObject(map)) {
                    JSValue slot = JS_GetPropertyStr(mCtx, map, mKey.c_str());
                    JSAtom prop = JS_NewAtom(mCtx, mKey.c_str());
                    JS_DeleteProperty(mCtx, map, prop, 0);
                    JS_FreeAtom(mCtx, prop);

                    if (JS_IsObject(slot)) {
                        JSValue opts = JS_GetPropertyStr(mCtx, slot, "opts");
                        JSValue cb = JS_GetPropertyStr(mCtx, slot, "cb");
                        JSValue resolveFn = JS_GetPropertyStr(mCtx, slot, "resolve");
                        JSValue rejectFn = JS_GetPropertyStr(mCtx, slot, "reject");
                        JSValue pjVal = JS_GetPropertyStr(mCtx, slot, "parseJson");
                        bool parseJson = JS_ToBool(mCtx, pjVal) > 0;
                        JS_FreeValue(mCtx, pjVal);

                        JSValue resObj = JS_NewObject(mCtx);
                        JS_SetPropertyStr(mCtx, resObj, "statusCode", JS_NewInt32(mCtx, mResp.statusCode));
                        JS_SetPropertyStr(mCtx, resObj, "status", JS_NewInt32(mCtx, mResp.statusCode));
                        JS_SetPropertyStr(mCtx, resObj, "ok",
                                          JS_NewBool(mCtx, mResp.netOk && mResp.statusCode >= 200 && mResp.statusCode < 300));

                        JSValue hdrObj = JS_NewObject(mCtx);
                        for (const auto &kv : mResp.headers) {
                            JS_SetPropertyStr(mCtx, hdrObj, kv.first.c_str(), JS_NewString(mCtx, kv.second.c_str()));
                        }
                        JS_SetPropertyStr(mCtx, resObj, "headers", JS_DupValue(mCtx, hdrObj));
                        JS_SetPropertyStr(mCtx, resObj, "header", hdrObj);

                        if (mResp.netOk) {
                            JSValue bodyVal = JS_NewStringLen(mCtx, mResp.body.data(), mResp.body.size());
                            JS_SetPropertyStr(mCtx, resObj, "body", JS_DupValue(mCtx, bodyVal));
                            if (parseJson && !mResp.body.empty()) {
                                JSValue parsed = JS_ParseJSON(mCtx, mResp.body.c_str(), mResp.body.size(), "<http_json>");
                                if (JS_IsException(parsed)) {
                                    JS_FreeValue(mCtx, JS_GetException(mCtx));
                                    JS_SetPropertyStr(mCtx, resObj, "data", bodyVal);
                                } else {
                                    JS_SetPropertyStr(mCtx, resObj, "data", parsed);
                                    JS_FreeValue(mCtx, bodyVal);
                                }
                            } else {
                                JS_SetPropertyStr(mCtx, resObj, "data", bodyVal);
                            }

                            if (JS_IsObject(opts)) {
                                JSValue sucFn = JS_GetPropertyStr(mCtx, opts, "success");
                                if (JS_IsFunction(mCtx, sucFn)) {
                                    JSValue r = JS_Call(mCtx, sucFn, opts, 1, &resObj);
                                    JS_FreeValue(mCtx, r);
                                }
                                JS_FreeValue(mCtx, sucFn);
                            }
                        } else {
                            JS_SetPropertyStr(mCtx, resObj, "error", JS_NewString(mCtx, mResp.errorMsg.c_str()));
                            JS_SetPropertyStr(mCtx, resObj, "errMsg", JS_NewString(mCtx, mResp.errorMsg.c_str()));
                            JS_SetPropertyStr(mCtx, resObj, "message", JS_NewString(mCtx, mResp.errorMsg.c_str()));

                            if (JS_IsObject(opts)) {
                                JSValue failFn = JS_GetPropertyStr(mCtx, opts, "fail");
                                if (!JS_IsFunction(mCtx, failFn)) {
                                    JS_FreeValue(mCtx, failFn);
                                    failFn = JS_GetPropertyStr(mCtx, opts, "error");
                                }
                                if (JS_IsFunction(mCtx, failFn)) {
                                    JSValue r = JS_Call(mCtx, failFn, opts, 1, &resObj);
                                    JS_FreeValue(mCtx, r);
                                }
                                JS_FreeValue(mCtx, failFn);
                            }
                        }

                        if (JS_IsObject(opts)) {
                            JSValue compFn = JS_GetPropertyStr(mCtx, opts, "complete");
                            if (JS_IsFunction(mCtx, compFn)) {
                                JSValue r = JS_Call(mCtx, compFn, opts, 1, &resObj);
                                JS_FreeValue(mCtx, r);
                            }
                            JS_FreeValue(mCtx, compFn);
                        }

                        if (JS_IsFunction(mCtx, cb)) {
                            JSValue r = JS_Call(mCtx, cb, JS_UNDEFINED, 1, &resObj);
                            JS_FreeValue(mCtx, r);
                        }

                        JSValue settleFn = mResp.netOk ? resolveFn : rejectFn;
                        if (JS_IsFunction(mCtx, settleFn)) {
                            JSValue r = JS_Call(mCtx, settleFn, JS_UNDEFINED, 1, &resObj);
                            JS_FreeValue(mCtx, r);
                        }

                        JS_FreeValue(mCtx, resObj);
                        JS_FreeValue(mCtx, opts);
                        JS_FreeValue(mCtx, cb);
                        JS_FreeValue(mCtx, resolveFn);
                        JS_FreeValue(mCtx, rejectFn);
                    }
                    JS_FreeValue(mCtx, slot);
                }
                JS_FreeValue(mCtx, map);
                JS_FreeValue(mCtx, global);

                JSContext *c1 = nullptr;
                while (JS_ExecutePendingJob(JS_GetRuntime(mCtx), &c1) > 0) {}
                dom->markWindowDirty();
            }
        };

        looper->enqueueAt(new HttpDoneTask(ctx, reqKey, std::move(resp)),
                          jquick_get_current_time(), 0);
    }).detach();

    return promise;
}

JSValue js_http_request(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return js_http_request_impl(ctx, argc, argv, nullptr);
}

JSValue js_http_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return js_http_request_impl(ctx, argc, argv, "GET");
}

JSValue js_http_post(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return js_http_request_impl(ctx, argc, argv, "POST");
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
    bool ok = false;
    if (id) {
        AudioPlayerEngine::instance().stopForApp(id);
        if (g_hooks.stopApp) g_hooks.stopApp(id);
        ok = g_pkg->uninstallApp(ctx, id, err);
        JS_FreeCString(ctx, id);
    }
    return JS_NewBool(ctx, ok);
}

JSValue js_pm_getRunningApps(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    JSValue arr = JS_NewArray(ctx);
    if (g_hooks.listRunningApps) {
        auto running = g_hooks.listRunningApps();
        uint32_t idx = 0;
        for (const auto &r : running) {
            if (r.appId == "openpen-home") continue;
            JSValue item = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, item, "appid", JS_NewString(ctx, r.appId.c_str()));
            JS_SetPropertyStr(ctx, item, "foreground", JS_NewBool(ctx, r.foreground));
            JS_SetPropertyStr(ctx, item, "playingAudio", JS_NewBool(ctx, r.playingAudio));
            JS_SetPropertyUint32(ctx, arr, idx++, item);
        }
    }
    invokeSuccessIfPresent(ctx, argc, argv, arr);
    return arr;
}

JSValue js_pm_getAudioStatus(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    auto st = AudioPlayerEngine::instance().status();
    JSValue obj = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, obj, "active", JS_NewBool(ctx, st.active));
    JS_SetPropertyStr(ctx, obj, "playing", JS_NewBool(ctx, st.playing));
    JS_SetPropertyStr(ctx, obj, "paused", JS_NewBool(ctx, st.paused));
    JS_SetPropertyStr(ctx, obj, "appid", JS_NewString(ctx, st.appId.c_str()));
    JS_SetPropertyStr(ctx, obj, "uuid", JS_NewString(ctx, st.uuid.c_str()));
    JS_SetPropertyStr(ctx, obj, "positionMs", JS_NewInt64(ctx, st.positionMs));
    JS_SetPropertyStr(ctx, obj, "rate", JS_NewFloat64(ctx, st.rate));
    std::string appName;
    if (g_pkg && !st.appId.empty() && st.appId != "openpen-home") {
        MiniAppInfo info;
        if (g_pkg->findApp(ctx, st.appId, info)) {
            appName = info.appName;
        }
    }
    JS_SetPropertyStr(ctx, obj, "appName", JS_NewString(ctx, appName.c_str()));
    invokeSuccessIfPresent(ctx, argc, argv, obj);
    return obj;
}

JSValue js_pm_stopApp(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    if (argc < 1) return JS_FALSE;
    std::string appId;
    if (JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { appId = s; JS_FreeCString(ctx, s); }
    } else if (JS_IsObject(argv[0])) {
        appId = extractOptStrProp(ctx, argv[0], "appid", extractOptStrProp(ctx, argv[0], "appID", ""));
    }
    if (appId.empty()) return JS_FALSE;
    AudioPlayerEngine::instance().stopForApp(appId);
    bool ok = g_hooks.stopApp ? g_hooks.stopApp(appId) : false;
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
        JSValue gripSig = createJqSignalObject(c, "gripHandChanged");
        JS_SetPropertyStr(c, defObj, "gripHandChanged", JS_DupValue(c, gripSig));
        JS_SetModuleExport(c, m, "gripHandChanged", gripSig);
    } else if (modNameStr == "soundPlayer" || modNameStr == "audioPlayer" || modNameStr == "mediaPlayer") {
        for (const char *sigName : {"playFinished", "playError", "playStarted", "playStopped"}) {
            JSValue sig = createJqSignalObject(c, sigName);
            JS_SetPropertyStr(c, defObj, sigName, JS_DupValue(c, sig));
            JS_SetModuleExport(c, m, sigName, sig);
        }
    }
    if (spec.alias) {
        JSValue ctor = JS_NewCFunctionData(c, js_cmod_alias_ctor, 0, 0, 1, &defObj);
        JS_SetConstructorBit(c, ctor, 1);
        JS_SetConstructor(c, ctor, defObj);
        for (size_t i = 0; i < spec.count; ++i) {
            JSValue prop = JS_GetPropertyStr(c, defObj, spec.list[i].name);
            JS_SetPropertyStr(c, ctor, spec.list[i].name, prop);
        }
        if (modNameStr == "soundPlayer" || modNameStr == "audioPlayer" || modNameStr == "mediaPlayer") {
            for (const char *sigName : {"playFinished", "playError", "playStarted", "playStopped"}) {
                JSValue prop = JS_GetPropertyStr(c, defObj, sigName);
                JS_SetPropertyStr(c, ctor, sigName, prop);
            }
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
        JS_AddModuleExport(ctx, m, "gripHandChanged");
    } else if (strcmp(modName, "soundPlayer") == 0 ||
               strcmp(modName, "audioPlayer") == 0 ||
               strcmp(modName, "mediaPlayer") == 0) {
        for (const char *sigName : {"playFinished", "playError", "playStarted", "playStopped"}) {
            JS_AddModuleExport(ctx, m, sigName);
        }
    }
    if (extraAlias) JS_AddModuleExport(ctx, m, extraAlias);
    JS_AddModuleExport(ctx, m, "default");
    return m;
}

JSValue js_ai_getStatus(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv);
JSValue js_ai_getModels(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv);
JSValue js_ai_selectModel(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv);

JSModuleDef *loadGlobalModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"startTextEdit", js_global_startTextEdit, 1},
        {"closeTextEdit", js_global_closeTextEdit, 1},
        {"on", js_global_on, 2},
        {"off", js_global_off, 2},
        {"getBrightness", js_global_getBrightness, 0},
        {"setBrightness", js_global_setBrightness, 1},
        {"openPowerMenu", js_global_openPowerMenu, 0},
        {"getGripHand", js_global_getGripHand, 1},
        {"setGripHand", js_global_setGripHand, 1},
        {"getGripConfig", js_global_getGripConfig, 1},
        {"getHandMode", js_global_getGripHand, 1},
        {"setHandMode", js_global_setGripHand, 1},
        {"getOcrStitchDirection", js_global_getOcrStitchDirection, 1},
        {"getAiStatus", js_ai_getStatus, 1},
        {"getAiModels", js_ai_getModels, 1},
        {"selectAiModel", js_ai_selectModel, 2},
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
        {"getGripHand", js_global_getGripHand, 1},
        {"getHandMode", js_global_getGripHand, 1},
        {"getGripConfig", js_global_getGripConfig, 1},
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
        {"playFile", js_sound_playFile, 5},
        {"play", js_sound_playFile, 3},
        {"playUrl", js_sound_playFile, 3},
        {"start", js_sound_playFile, 3},
        {"pause", js_sound_pause, 1},
        {"resume", js_sound_resume, 1},
        {"stop", js_sound_stop, 1},
        {"seek", js_sound_seek, 2},
        {"seekTo", js_sound_seek, 2},
        {"setRate", js_sound_setRate, 2},
        {"setPlaybackRate", js_sound_setRate, 2},
        {"setSpeed", js_sound_setRate, 2},
        {"setVolume", js_sound_setVolume, 1},
        {"getVolume", js_sound_getVolume, 0},
        {"isPlaying", js_sound_isPlaying, 0},
        {"getPosition", js_sound_getPosition, 0},
        {"getCurrentTime", js_sound_getPosition, 0},
        {"getStatus", js_sound_getStatus, 1},
        {"getState", js_sound_getStatus, 1},
        {"on", js_sound_on, 2},
        {"off", js_sound_off, 2},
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
        {"getRunningApps", js_pm_getRunningApps, 1},
        {"listRunningApps", js_pm_getRunningApps, 1},
        {"getAudioStatus", js_pm_getAudioStatus, 1},
        {"startApp", js_am_startApp, 2},
        {"launch", js_am_startApp, 2},
        {"stopApp", js_pm_stopApp, 1},
        {"killApp", js_pm_stopApp, 1},
        {"uninstall", js_pm_uninstall, 1},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "PM");
}

JSModuleDef *loadHttpModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"request", js_http_request, 2},
        {"fetch", js_http_request, 2},
        {"get", js_http_get, 2},
        {"post", js_http_post, 3},
        {"on", js_noop_stub, 2},
        {"off", js_noop_stub, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Http");
}

// ======================= "ocr" / "scan" / "asr" / "voice" / "ai" modules (openpen-aid) =======================
static uint64_t g_aidReqSeq = 1;

void registerAidEventListener(JSContext *ctx, const char *mapProp, int argc, JSValueConst *argv) {
    if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (!ev) return;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, mapProp);
    if (!JS_IsObject(map)) {
        JS_FreeValue(ctx, map);
        map = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, mapProp, JS_DupValue(ctx, map));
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
}

void unregisterAidEventListener(JSContext *ctx, const char *mapProp, int argc, JSValueConst *argv) {
    if (argc < 1) return;
    const char *ev = JS_ToCString(ctx, argv[0]);
    if (!ev) return;

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, mapProp);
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
}

int emitAidEventMap(JSContext *ctx, const char *mapProp, const char *evName, JSValueConst payload) {
    int count = 0;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, mapProp);
    if (JS_IsObject(map)) {
        JSValue arr = JS_GetPropertyStr(ctx, map, evName);
        if (JS_IsArray(ctx, arr)) {
            uint32_t len = 0;
            JSValue lv = JS_GetPropertyStr(ctx, arr, "length");
            JS_ToUint32(ctx, &len, lv);
            JS_FreeValue(ctx, lv);
            for (uint32_t i = 0; i < len; ++i) {
                JSValue fn = JS_GetPropertyUint32(ctx, arr, i);
                if (JS_IsFunction(ctx, fn)) {
                    JSValue arg = JS_DupValue(ctx, payload);
                    JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 1, &arg);
                    JS_FreeValue(ctx, arg);
                    JS_FreeValue(ctx, r);
                    ++count;
                }
                JS_FreeValue(ctx, fn);
            }
        }
        JS_FreeValue(ctx, arr);
    }
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);
    return count;
}

JSValue callAidAsync(JSContext *ctx, const std::string &method, const std::string &path,
                     const std::string &jsonBody, int timeoutMs, int argc, JSValueConst *argv) {
    JSValue resolvingFuncs[2] = {JS_UNDEFINED, JS_UNDEFINED};
    JSValue promise = JS_NewPromiseCapability(ctx, resolvingFuncs);

    JSValue optsVal = (argc >= 1 && JS_IsObject(argv[0]) && !JS_IsFunction(ctx, argv[0])) ? argv[0] : JS_UNDEFINED;
    JSValue cbVal = JS_UNDEFINED;
    if (argc >= 1 && JS_IsFunction(ctx, argv[0])) cbVal = argv[0];
    else if (argc >= 2 && JS_IsFunction(ctx, argv[1])) cbVal = argv[1];

    auto looper = JQuick::getJSLooper(JS_GetRuntime(ctx));
    std::string reqKey = "a" + std::to_string(g_aidReqSeq++);

    JSValue global = JS_GetGlobalObject(ctx);
    JSValue map = JS_GetPropertyStr(ctx, global, "__of_aid_cbs");
    if (!JS_IsObject(map)) {
        JS_FreeValue(ctx, map);
        map = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, global, "__of_aid_cbs", JS_DupValue(ctx, map));
    }
    JSValue slot = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, slot, "opts", JS_DupValue(ctx, optsVal));
    JS_SetPropertyStr(ctx, slot, "cb", JS_DupValue(ctx, cbVal));
    JS_SetPropertyStr(ctx, slot, "resolve", resolvingFuncs[0]);
    JS_SetPropertyStr(ctx, slot, "reject", resolvingFuncs[1]);
    JS_SetPropertyStr(ctx, map, reqKey.c_str(), slot);
    JS_FreeValue(ctx, map);
    JS_FreeValue(ctx, global);

    AidClient::requestAsync(method, path, jsonBody, timeoutMs,
        [looper, ctx, reqKey](bool ok, const std::string &respJson) {
            if (!looper.get()) return;
            class AidDoneTask : public JQuick::Task {
            public:
                JSContext *mCtx;
                std::string mKey;
                bool mOk;
                std::string mResp;
                AidDoneTask(JSContext *c, std::string k, bool o, std::string r)
                    : mCtx(c), mKey(std::move(k)), mOk(o), mResp(std::move(r)) {}
                void run() override {
                    DomBridge *dom = DomBridge::fromContext(mCtx);
                    if (!dom) return;

                    JSValue global = JS_GetGlobalObject(mCtx);
                    JSValue map = JS_GetPropertyStr(mCtx, global, "__of_aid_cbs");
                    if (JS_IsObject(map)) {
                        JSValue slot = JS_GetPropertyStr(mCtx, map, mKey.c_str());
                        JSAtom prop = JS_NewAtom(mCtx, mKey.c_str());
                        JS_DeleteProperty(mCtx, map, prop, 0);
                        JS_FreeAtom(mCtx, prop);

                        if (JS_IsObject(slot)) {
                            JSValue opts = JS_GetPropertyStr(mCtx, slot, "opts");
                            JSValue cb = JS_GetPropertyStr(mCtx, slot, "cb");
                            JSValue resolveFn = JS_GetPropertyStr(mCtx, slot, "resolve");
                            JSValue rejectFn = JS_GetPropertyStr(mCtx, slot, "reject");

                            JSValue resObj = JS_ParseJSON(mCtx, mResp.c_str(), mResp.size(), "<aid>");
                            if (JS_IsException(resObj)) {
                                JS_FreeValue(mCtx, JS_GetException(mCtx));
                                resObj = JS_NewObject(mCtx);
                                JS_SetPropertyStr(mCtx, resObj, "ok", JS_NewBool(mCtx, mOk));
                                JS_SetPropertyStr(mCtx, resObj, "raw", JS_NewString(mCtx, mResp.c_str()));
                            }

                            if (mOk) {
                                if (JS_IsObject(opts)) {
                                    JSValue fn = JS_GetPropertyStr(mCtx, opts, "success");
                                    if (JS_IsFunction(mCtx, fn)) {
                                        JSValue r = JS_Call(mCtx, fn, opts, 1, &resObj);
                                        JS_FreeValue(mCtx, r);
                                    }
                                    JS_FreeValue(mCtx, fn);
                                }
                                if (JS_IsFunction(mCtx, resolveFn)) {
                                    JSValue r = JS_Call(mCtx, resolveFn, JS_UNDEFINED, 1, &resObj);
                                    JS_FreeValue(mCtx, r);
                                }
                            } else {
                                if (JS_IsObject(opts)) {
                                    JSValue fn = JS_GetPropertyStr(mCtx, opts, "fail");
                                    if (!JS_IsFunction(mCtx, fn)) {
                                        JS_FreeValue(mCtx, fn);
                                        fn = JS_GetPropertyStr(mCtx, opts, "error");
                                    }
                                    if (JS_IsFunction(mCtx, fn)) {
                                        JSValue r = JS_Call(mCtx, fn, opts, 1, &resObj);
                                        JS_FreeValue(mCtx, r);
                                    }
                                    JS_FreeValue(mCtx, fn);
                                }
                                if (JS_IsFunction(mCtx, rejectFn)) {
                                    JSValue r = JS_Call(mCtx, rejectFn, JS_UNDEFINED, 1, &resObj);
                                    JS_FreeValue(mCtx, r);
                                }
                            }
                            if (JS_IsObject(opts)) {
                                JSValue fn = JS_GetPropertyStr(mCtx, opts, "complete");
                                if (JS_IsFunction(mCtx, fn)) {
                                    JSValue r = JS_Call(mCtx, fn, opts, 1, &resObj);
                                    JS_FreeValue(mCtx, r);
                                }
                                JS_FreeValue(mCtx, fn);
                            }
                            if (JS_IsFunction(mCtx, cb)) {
                                JSValue r = JS_Call(mCtx, cb, JS_UNDEFINED, 1, &resObj);
                                JS_FreeValue(mCtx, r);
                            }

                            JS_FreeValue(mCtx, resObj);
                            JS_FreeValue(mCtx, opts);
                            JS_FreeValue(mCtx, cb);
                            JS_FreeValue(mCtx, resolveFn);
                            JS_FreeValue(mCtx, rejectFn);
                        }
                        JS_FreeValue(mCtx, slot);
                    }
                    JS_FreeValue(mCtx, map);
                    JS_FreeValue(mCtx, global);
                    JSContext *c1 = nullptr;
                    while (JS_ExecutePendingJob(JS_GetRuntime(mCtx), &c1) > 0) {}
                    dom->markWindowDirty();
                }
            };
            looper->enqueueAt(new AidDoneTask(ctx, reqKey, ok, respJson),
                              jquick_get_current_time(), 0);
        });
    return promise;
}

std::string resolveAppLocalPath(JSContext *ctx, const std::string &p) {
    if (p.empty()) return {};
    if (p.rfind("http://", 0) == 0 || p.rfind("https://", 0) == 0) return p;
    if (p[0] == '/') return p;
    if (p.rfind("file://", 0) == 0) return p.substr(7);
    auto *op = static_cast<JQuick::AppContextOpaque *>(JS_GetContextOpaque(ctx));
    std::string base = op ? op->workspace : ".";
    std::string dataBase = (op && !op->dataDir.empty()) ? op->dataDir : base;
    if (p.rfind("internal://files/", 0) == 0) {
        return dataBase + "/files/" + p.substr(17);
    }
    if (p.rfind("internal://cache/", 0) == 0) {
        return dataBase + "/cache/" + p.substr(17);
    }
    if (p.rfind("internal://", 0) == 0) {
        return dataBase + "/" + p.substr(11);
    }
    if (p.rfind("falcon://", 0) == 0) {
        std::string rel = p.substr(9);
        while (!rel.empty() && rel[0] == '/') rel.erase(0, 1);
        return base + "/" + rel;
    }
    return base + "/" + p;
}

std::string extractOptStrProp(JSContext *ctx, JSValueConst v, const char *prop, const std::string &def) {
    if (!JS_IsObject(v)) return def;
    JSValue pv = JS_GetPropertyStr(ctx, v, prop);
    std::string out = def;
    if (JS_IsString(pv)) {
        const char *s = JS_ToCString(ctx, pv);
        if (s) { out = s; JS_FreeCString(ctx, s); }
    }
    JS_FreeValue(ctx, pv);
    return out;
}

JSValue js_ocr_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    registerAidEventListener(ctx, "__of_ocr_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_ocr_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    unregisterAidEventListener(ctx, "__of_ocr_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_ocr_recognizeFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string path;
    bool singleLine = false;
    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { path = s; JS_FreeCString(ctx, s); }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        path = extractOptStrProp(ctx, argv[0], "path", extractOptStrProp(ctx, argv[0], "filePath", ""));
        JSValue sl = JS_GetPropertyStr(ctx, argv[0], "singleLine");
        if (JS_IsBool(sl)) singleLine = JS_ToBool(ctx, sl) > 0;
        JS_FreeValue(ctx, sl);
    }
    path = resolveAppLocalPath(ctx, path);
    std::string body = "{\"path\":\"" + escapeJson(path) + "\",\"single_line\":" + (singleLine ? "true" : "false") + "}";
    return callAidAsync(ctx, "POST", "/ocr/file", body, 15000, argc, argv);
}
JSValue js_ocr_startScan(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "POST", "/scan/start", "{}", 4000, argc, argv);
}
JSValue js_ocr_stopScan(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "POST", "/scan/stop", "{}", 4000, argc, argv);
}

JSValue js_asr_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    registerAidEventListener(ctx, "__of_asr_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_asr_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    unregisterAidEventListener(ctx, "__of_asr_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_asr_start(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string src = (argc >= 1 && JS_IsObject(argv[0])) ? extractOptStrProp(ctx, argv[0], "source", "jsapi") : "jsapi";
    return callAidAsync(ctx, "POST", "/asr/start", "{\"source\":\"" + escapeJson(src) + "\"}", 4000, argc, argv);
}
JSValue js_asr_stop(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "POST", "/asr/stop", "{\"wait\":true}", 25000, argc, argv);
}
JSValue js_asr_toggle(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string src = (argc >= 1 && JS_IsObject(argv[0])) ? extractOptStrProp(ctx, argv[0], "source", "jsapi") : "jsapi";
    return callAidAsync(ctx, "POST", "/asr/toggle",
                        "{\"source\":\"" + escapeJson(src) + "\",\"wait\":true}", 25000, argc, argv);
}
JSValue js_asr_cancel(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "POST", "/asr/cancel", "{}", 4000, argc, argv);
}
JSValue js_asr_recognizeFile(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string path, lang;
    if (argc >= 1 && JS_IsString(argv[0])) {
        const char *s = JS_ToCString(ctx, argv[0]);
        if (s) { path = s; JS_FreeCString(ctx, s); }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        path = extractOptStrProp(ctx, argv[0], "path", extractOptStrProp(ctx, argv[0], "filePath", ""));
        lang = extractOptStrProp(ctx, argv[0], "lang", extractOptStrProp(ctx, argv[0], "language", ""));
    }
    path = resolveAppLocalPath(ctx, path);
    std::string body = "{\"path\":\"" + escapeJson(path) + "\",\"lang\":\"" + escapeJson(lang) + "\"}";
    return callAidAsync(ctx, "POST", "/asr/file", body, 25000, argc, argv);
}

JSValue js_ai_on(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    registerAidEventListener(ctx, "__of_ai_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_ai_off(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    unregisterAidEventListener(ctx, "__of_ai_evmap", argc, argv);
    return JS_UNDEFINED;
}
JSValue js_ai_getStatus(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "GET", "/status", "", 4000, argc, argv);
}
JSValue js_ai_getModels(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    return callAidAsync(ctx, "GET", "/models", "", 4000, argc, argv);
}
JSValue js_ai_selectModel(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
    std::string task, id;
    if (argc >= 2 && JS_IsString(argv[0]) && JS_IsString(argv[1])) {
        const char *t = JS_ToCString(ctx, argv[0]);
        const char *m = JS_ToCString(ctx, argv[1]);
        if (t) { task = t; JS_FreeCString(ctx, t); }
        if (m) { id = m; JS_FreeCString(ctx, m); }
    } else if (argc >= 1 && JS_IsObject(argv[0])) {
        task = extractOptStrProp(ctx, argv[0], "task", "");
        id = extractOptStrProp(ctx, argv[0], "id", extractOptStrProp(ctx, argv[0], "model", ""));
    }
    std::string body = "{\"task\":\"" + escapeJson(task) + "\",\"id\":\"" + escapeJson(id) + "\"}";
    return callAidAsync(ctx, "POST", "/models/select", body, 20000, argc, argv);
}

JSModuleDef *loadOcrModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"on", js_ocr_on, 2},
        {"off", js_ocr_off, 2},
        {"recognizeFile", js_ocr_recognizeFile, 1},
        {"recognize", js_ocr_recognizeFile, 1},
        {"startScan", js_ocr_startScan, 1},
        {"start", js_ocr_startScan, 1},
        {"stopScan", js_ocr_stopScan, 1},
        {"stop", js_ocr_stopScan, 1},
        {"getStatus", js_ai_getStatus, 1},
        {"getModels", js_ai_getModels, 1},
        {"selectModel", js_ai_selectModel, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Ocr");
}

JSModuleDef *loadAsrModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"on", js_asr_on, 2},
        {"off", js_asr_off, 2},
        {"start", js_asr_start, 1},
        {"stop", js_asr_stop, 1},
        {"toggle", js_asr_toggle, 1},
        {"cancel", js_asr_cancel, 1},
        {"recognizeFile", js_asr_recognizeFile, 1},
        {"transcribeFile", js_asr_recognizeFile, 1},
        {"getStatus", js_ai_getStatus, 1},
        {"getModels", js_ai_getModels, 1},
        {"selectModel", js_ai_selectModel, 2},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Asr");
}

JSModuleDef *loadAiModule(JSContext *ctx, const char *name) {
    static const ExportEntry kEntries[] = {
        {"on", js_ai_on, 2},
        {"off", js_ai_off, 2},
        {"getStatus", js_ai_getStatus, 1},
        {"getModels", js_ai_getModels, 1},
        {"selectModel", js_ai_selectModel, 2},
        {"recognizeImage", js_ocr_recognizeFile, 1},
        {"recognizeAudio", js_asr_recognizeFile, 1},
        {"startVoice", js_asr_start, 1},
        {"stopVoice", js_asr_stop, 1},
        {"toggleVoice", js_asr_toggle, 1},
    };
    return buildSimpleCModule(ctx, name, kEntries, "Ai");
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
                             PackageManager *pkgMgr,
                             PowerManager *powerMgr,
                             const SystemSessionHooks &hooks) {
    g_win = window;
    g_pkg = pkgMgr;
    g_pwr = powerMgr;
    g_hooks = hooks;
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);

    registerCModuleLoader("global", loadGlobalModule);
    registerCModuleLoader("systemInfo", loadSystemInfoModule);
    registerCModuleLoader("batteryInfo", loadBatteryModule);
    registerCModuleLoader("volume", loadVolumeModule);
    registerCModuleLoader("soundPlayer", loadSoundModule);
    registerCModuleLoader("audioPlayer", loadSoundModule);
    registerCModuleLoader("mediaPlayer", loadSoundModule);
    registerCModuleLoader("wifi", loadWifiModule);
    registerCModuleLoader("pm", loadPmModule);
    registerCModuleLoader("$am", loadPmModule);
    registerCModuleLoader("http", loadHttpModule);
    registerCModuleLoader("$http", loadHttpModule);
    registerCModuleLoader("fetch", loadHttpModule);
    registerCModuleLoader("ocr", loadOcrModule);
    registerCModuleLoader("scan", loadOcrModule);
    registerCModuleLoader("asr", loadAsrModule);
    registerCModuleLoader("voice", loadAsrModule);
    registerCModuleLoader("speech", loadAsrModule);
    registerCModuleLoader("recorder", loadAsrModule);
    registerCModuleLoader("ai", loadAiModule);
    registerCModuleLoader("aiModel", loadAiModule);

    for (const char *stub : {"bluetooth", "headSetInfo", "buttonEvent", "gsensor",
                             "logmanager", "ota", "updater", "uploadapplog",
                             "dictpenHome", "$service_proxy"}) {
        registerCModuleLoader(stub, loadStubModule);
    }
}

int dispatchAidEventToJs(JSContext *ctx, const std::string &eventType, const std::string &rawJson) {
    if (!ctx || rawJson.empty()) return 0;

    JSValue obj = JS_ParseJSON(ctx, rawJson.c_str(), rawJson.size(), "<aid_event>");
    if (JS_IsException(obj)) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return 0;
    }

    // Populate compatibility aliases expected by Falcon / PenMo dictionary pen apps
    JSValue tv = JS_GetPropertyStr(ctx, obj, "text");
    if (JS_IsString(tv)) {
        JS_SetPropertyStr(ctx, obj, "result", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "ocrResult", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "asrResult", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "query", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "mainQuery", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "word", JS_DupValue(ctx, tv));
        JS_SetPropertyStr(ctx, obj, "sentence", JS_DupValue(ctx, tv));
    }
    JS_FreeValue(ctx, tv);

    int invoked = 0;
    if (eventType == "scan_start") {
        for (const char *ev : {"scanStart", "ocrStartChanged", "start"}) {
            invoked += emitAidEventMap(ctx, "__of_ocr_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "ocrStartChanged", obj);
    } else if (eventType == "scan_result" || eventType == "ocr_result") {
        for (const char *ev : {"scanResult", "ocrResultChanged", "ocrCompleteChanged",
                               "scanWordResultChanged", "result"}) {
            invoked += emitAidEventMap(ctx, "__of_ocr_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "ocrResultChanged", obj);
    } else if (eventType == "asr_start") {
        for (const char *ev : {"asrStart", "asrStartChanged", "voiceStart", "start"}) {
            invoked += emitAidEventMap(ctx, "__of_asr_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "asrStartChanged", obj);
    } else if (eventType == "asr_level") {
        for (const char *ev : {"asrLevel", "level"}) {
            invoked += emitAidEventMap(ctx, "__of_asr_evmap", ev, obj);
        }
    } else if (eventType == "asr_stop" || eventType == "asr_cancel") {
        for (const char *ev : {"asrStop", "asrStopChanged", "voiceStop", "stop"}) {
            invoked += emitAidEventMap(ctx, "__of_asr_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "asrStopChanged", obj);
    } else if (eventType == "asr_result") {
        for (const char *ev : {"asrResult", "asrResultChanged", "voiceResultChanged", "result"}) {
            invoked += emitAidEventMap(ctx, "__of_asr_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "asrResultChanged", obj);
    } else if (eventType == "model_changed") {
        for (const char *ev : {"modelChanged", "change"}) {
            invoked += emitAidEventMap(ctx, "__of_ai_evmap", ev, obj);
        }
        invoked += emitAidEventMap(ctx, "__of_global_evmap", "aiModelChanged", obj);
    }

    JS_FreeValue(ctx, obj);
    if (invoked > 0) {
        JSContext *c1 = nullptr;
        while (JS_ExecutePendingJob(JS_GetRuntime(ctx), &c1) > 0) {}
    }
    return invoked;
}

} // namespace openfalcon
