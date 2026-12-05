// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"
#include "openfalcon/dom_bridge.h"
#include "openfalcon/pkg_manager.h"
#include "openfalcon/renderer.h"

#include <functional>
#include <string>
#include <vector>

namespace openfalcon {

class PowerManager;

struct RunningAppStatus {
    std::string appId;
    bool foreground = false;
    bool playingAudio = false;
};

struct SystemSessionHooks {
    std::function<std::vector<RunningAppStatus>()> listRunningApps;
    std::function<bool(const std::string &appId)> stopApp;
};

void registerCoreSystemJsapis(WlCairoWindow *window,
                              PackageManager *pkgMgr,
                              const SystemSessionHooks &hooks = {});

void registerAllSystemJsapis(WlCairoWindow *window,
                             PackageManager *pkgMgr,
                             PowerManager *powerMgr,
                             const SystemSessionHooks &hooks = {});

// Dispatches an event from openpen-aid (/run/openpen/ai.sock) to active JS listeners
// on ocr / scan / asr / voice / ai / global modules. Returns total JS listener count invoked.
int dispatchAidEventToJs(JSContext *ctx, const std::string &eventType, const std::string &rawJson);

} // namespace openfalcon
