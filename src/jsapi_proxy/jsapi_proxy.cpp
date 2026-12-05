// SPDX-License-Identifier: MIT
#include "jquick/jquick_abi.h"

#include <algorithm>
#include <cstdio>
#include <dlfcn.h>
#include <map>
#include <mutex>
#include <vector>

namespace {
std::mutex g_cmod_mutex;
std::map<std::string, JQuickCModuleLoaderFn> g_cmod_loaders;
std::mutex g_lifecycle_mutex;
std::vector<JQuick::AppLifecycleCallback> g_lifecycle_cbs;
bool g_screen_flipped = false;
} // namespace

extern "C" void registerCModuleLoader(const char *module_name, JQuickCModuleLoaderFn loader) {
    if (!module_name || !loader) return;
    std::lock_guard<std::mutex> lk(g_cmod_mutex);
    g_cmod_loaders[module_name] = loader;
}

namespace JQuick {

static std::string readGlobalStrProp(JSContext *ctx, const char *prop_name) {
    if (!ctx) return {};
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue val = JS_GetPropertyStr(ctx, global, prop_name);
    std::string out;
    if (JS_IsString(val)) {
        const char *cstr = JS_ToCString(ctx, val);
        if (cstr) {
            out = cstr;
            JS_FreeCString(ctx, cstr);
        }
    }
    JS_FreeValue(ctx, val);
    JS_FreeValue(ctx, global);
    return out;
}

void registerAppLifecycle(AppLifecycleCallback cb) {
    if (!cb) return;
    std::lock_guard<std::mutex> lk(g_lifecycle_mutex);
    if (std::find(g_lifecycle_cbs.begin(), g_lifecycle_cbs.end(), cb) == g_lifecycle_cbs.end()) {
        g_lifecycle_cbs.push_back(cb);
    }
}

void notifyAppLifecycle(LifecycleState state, const std::string &appid) {
    std::vector<AppLifecycleCallback> copy;
    {
        std::lock_guard<std::mutex> lk(g_lifecycle_mutex);
        copy = g_lifecycle_cbs;
    }
    for (auto fn : copy) {
        if (fn) fn(state, appid);
    }
}

void setScreenFlip(bool flip) {
    g_screen_flipped = flip;
    fprintf(stderr, "[OpenFalcon] JQuick::setScreenFlip(%s)\n", flip ? "true" : "false");
}

bool isScreenFlipped() {
    return g_screen_flipped;
}

std::string getAppid(JSContext *ctx) {
    if (!ctx) return {};
    auto *opaque = static_cast<AppContextOpaque *>(JS_GetContextOpaque(ctx));
    if (opaque && !opaque->appid.empty()) {
        return opaque->appid;
    }
    return readGlobalStrProp(ctx, "$appid");
}

std::string getDataDir(JSContext *ctx) {
    std::string s = readGlobalStrProp(ctx, "$dataDir");
    if (!s.empty()) return s;
    auto *opaque = static_cast<AppContextOpaque *>(ctx ? JS_GetContextOpaque(ctx) : nullptr);
    return opaque ? opaque->dataDir : std::string();
}

std::string getWorkspace(JSContext *ctx) {
    std::string s = readGlobalStrProp(ctx, "$workspace");
    if (!s.empty()) return s;
    auto *opaque = static_cast<AppContextOpaque *>(ctx ? JS_GetContextOpaque(ctx) : nullptr);
    return opaque ? opaque->workspace : std::string();
}

sp<Looper> getJSLooper(JSRuntime *rt) {
    if (!rt) return sp<Looper>();
    auto *rop = static_cast<RuntimeOpaque *>(JS_GetRuntimeOpaque(rt));
    if (rop && rop->mainHandler) {
        return rop->mainHandler->getLooper();
    }
    if (rop && rop->mainLooper.get()) {
        return rop->mainLooper;
    }
    return sp<Looper>();
}

JQuickCModuleLoaderFn findCModuleLoader(const char *module_name) {
    if (!module_name) return nullptr;
    std::lock_guard<std::mutex> lk(g_cmod_mutex);
    auto it = g_cmod_loaders.find(module_name);
    return (it != g_cmod_loaders.end()) ? it->second : nullptr;
}

std::map<std::string, JQuickCModuleLoaderFn> snapshotCModuleLoaders() {
    std::lock_guard<std::mutex> lk(g_cmod_mutex);
    return g_cmod_loaders;
}

void clearCModuleLoaders() {
    std::lock_guard<std::mutex> lk(g_cmod_mutex);
    g_cmod_loaders.clear();
}

bool loadNativeJsapiPlugin(const char *so_path) {
    if (!so_path) return false;
    // Use RTLD_LOCAL so distinct apps bundling identically named plugins (e.g. libjsapi_bridge.so)
    // do not clobber each other's symbols when resident concurrently.
    void *handle = dlopen(so_path, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        handle = dlopen(so_path, RTLD_NOW | RTLD_GLOBAL);
    }
    if (!handle) {
        fprintf(stderr, "[OpenFalcon] dlopen(%s) failed: %s\n", so_path, dlerror());
        return false;
    }
    using InitFn = void (*)(void);
    auto init_apis = reinterpret_cast<InitFn>(dlsym(handle, "custom_init_jsapis"));
    auto init_mods = reinterpret_cast<InitFn>(dlsym(handle, "custom_init_jsmodules"));
    if (!init_apis && !init_mods) {
        fprintf(stderr, "[OpenFalcon] %s exports neither custom_init_jsapis nor custom_init_jsmodules\n", so_path);
        return false;
    }
    if (init_apis) init_apis();
    if (init_mods) init_mods();
    return true;
}

} // namespace JQuick
