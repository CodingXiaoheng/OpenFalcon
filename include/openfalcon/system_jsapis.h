// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"
#include "openfalcon/dom_bridge.h"
#include "openfalcon/pkg_manager.h"
#include "openfalcon/renderer.h"

namespace openfalcon {

class PowerManager;

void registerAllSystemJsapis(WlCairoWindow *window,
                             DomBridge *domBridge,
                             PackageManager *pkgMgr,
                             PowerManager *powerMgr);

// Dispatches an event from openpen-aid (/run/openpen/ai.sock) to active JS listeners
// on ocr / scan / asr / voice / ai / global modules. Returns total JS listener count invoked.
int dispatchAidEventToJs(JSContext *ctx, const std::string &eventType, const std::string &rawJson);

} // namespace openfalcon
