// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"

#include <functional>
#include <map>
#include <string>

namespace openfalcon {

class WlCairoWindow;

struct RuntimePlatformProfile {
    std::string platformId = "x3s_platform";
    std::string deviceModel = "Youdao Dictionary Pen X3S";
    std::string osName = "OpenPenOS";
    std::string defaultHomeAppId = "openpen-home";
    int screenWidth = 800;
    int screenHeight = 254;
    int xOffset = 0;
    int yOffset = 113;
    int surfaceHeight = 480;
    bool stripMode = true;
    bool readOnlyStockFs = false;
    bool useStockJsapiExport = false;
};

RuntimePlatformProfile detectPlatformProfile(bool stripModeFlag);

#if defined(OF_PLATFORM_YOUDAO_STOCK)
class StockPlatformAdapter {
public:
    using NavigateBackFn = std::function<void()>;

    bool init(WlCairoWindow *window, NavigateBackFn onBackKey);
    void shutdown();

    const std::map<std::string, JQuickCModuleLoaderFn> &systemModuleLoaders() const {
        return mSystemLoaders;
    }

private:
    std::map<std::string, JQuickCModuleLoaderFn> mSystemLoaders;
};
#endif

} // namespace openfalcon
