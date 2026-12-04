// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace openfalcon {

struct MiniAppInfo {
    std::string appid;
    std::string appName;
    std::string version;
    std::string iconPath;
    std::string pkgDir;
    bool showOnDesktop = true;
    bool isSystem = false;
    bool supportUninstall = true;
};

class PackageManager {
public:
    PackageManager();
    ~PackageManager();

    void ensureDirectoriesAndRegistry(JSContext *parseCtx);
    std::vector<MiniAppInfo> listInstalledApps(JSContext *parseCtx, bool includeHidden = false);
    bool findApp(JSContext *parseCtx, const std::string &appId, MiniAppInfo &outInfo);

    bool installAmr(JSContext *parseCtx, const std::string &amrPath, std::string &outAppId, std::string &outErr);
    bool uninstallApp(JSContext *parseCtx, const std::string &appId, std::string &outErr);

    static bool extractZipArchive(const std::string &zipPath, const std::string &destDir, std::string &outErr);

private:
    bool readManifestFile(JSContext *ctx, const std::string &pkgDir, MiniAppInfo &outInfo);
    mutable std::recursive_mutex mMutex;
};

class ControlSocketServer {
public:
    using CommandHandler = std::function<std::string(const std::string &method,
                                                     const std::string &path,
                                                     const std::string &body)>;

    ControlSocketServer();
    ~ControlSocketServer();

    bool start(const std::string &socketPath = "/var/run/miniapp-dbg.socket",
               CommandHandler asyncHandler = nullptr);
    void stop();
    int fd() const { return mListenFd; }
    void acceptAndHandle(const CommandHandler &handler);

private:
    int mListenFd = -1;
    int mWakePipe[2] = {-1, -1};
    std::atomic<bool> mRunning{false};
    std::thread mWorkerThread;
    CommandHandler mHandler;
    std::string mSocketPath;
};

} // namespace openfalcon
