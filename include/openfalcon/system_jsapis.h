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

} // namespace openfalcon
