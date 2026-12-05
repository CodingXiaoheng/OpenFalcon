// SPDX-License-Identifier: MIT
#include "jquick/jquick_pkg_bridge.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <sys/stat.h>

namespace JQuick {

namespace {

bool pathExists(const std::string &p) {
    if (p.empty()) return false;
    struct stat st{};
    return stat(p.c_str(), &st) == 0;
}

std::string readTextFile(const std::string &path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

class OpenFalconJQuickPackageManager final : public PackageManager {
public:
    OpenFalconJQuickPackageManager() {
        reloadFromDiskLocked();
    }

    ~OpenFalconJQuickPackageManager() override = default;

    void installPackage(
        const std::string & /*pkgPath*/,
        std::function<void(int, const PackageInfo &)> cb,
        int /*flags*/) override {
        // Read-only protection on stock OS: report unsupported (-1) without mutating stock packages.json
        if (cb) {
            PackageInfo empty{};
            cb(-1, empty);
        }
    }

    int installPackageSync(
        const std::string & /*pkgPath*/,
        PackageInfo * /*outInfo*/,
        int /*flags*/) override {
        return -1;
    }

    void removePackage(
        const std::string & /*appId*/,
        std::function<void(int, const PackageInfo &)> cb) override {
        if (cb) {
            PackageInfo empty{};
            cb(-1, empty);
        }
    }

    std::vector<PackageInfo> getInstalledPackages() override {
        std::lock_guard<std::mutex> lk(mMtx);
        std::vector<PackageInfo> out;
        out.reserve(mPackages.size());
        for (const auto &kv : mPackages) {
            if ((kv.second.flag & 0x1000) == 0) {
                out.push_back(kv.second);
            }
        }
        return out;
    }

    std::vector<PackageInfo> getPackagesByCategory(const std::string &category) override {
        std::lock_guard<std::mutex> lk(mMtx);
        std::vector<PackageInfo> out;
        if (category.empty()) return out;
        for (const auto &kv : mPackages) {
            if (kv.second.category == category && (kv.second.flag & 0x1000) == 0) {
                out.push_back(kv.second);
            }
        }
        return out;
    }

    bool getPackageInfo(const std::string &appId, PackageInfo &outInfo) override {
        std::lock_guard<std::mutex> lk(mMtx);
        auto it = mPackages.find(appId);
        if (it == mPackages.end()) return false;
        outInfo = it->second;
        return true;
    }

    bool getPackageByCategory(const std::string &category, PackageInfo &outInfo) override {
        std::lock_guard<std::mutex> lk(mMtx);
        if (category.empty()) return false;
        for (const auto &kv : mPackages) {
            if (kv.second.category == category && (kv.second.flag & 0x1000) == 0) {
                outInfo = kv.second;
                return true;
            }
        }
        return false;
    }

    void addObserver(PackageObserver *obs) override {
        if (!obs) return;
        std::lock_guard<std::mutex> lk(mMtx);
        if (std::find(mObservers.begin(), mObservers.end(), obs) == mObservers.end()) {
            mObservers.push_back(obs);
        }
    }

    void removeObserver(PackageObserver *obs) override {
        std::lock_guard<std::mutex> lk(mMtx);
        mObservers.erase(std::remove(mObservers.begin(), mObservers.end(), obs), mObservers.end());
    }

    int addObserver(std::function<void(ObserverType, const PackageInfo &)> cb) override {
        std::lock_guard<std::mutex> lk(mMtx);
        int id = mNextObsId++;
        if (cb) {
            mFuncObservers[id] = std::move(cb);
        }
        return id;
    }

    void removeObserver(int observerId) override {
        std::lock_guard<std::mutex> lk(mMtx);
        mFuncObservers.erase(observerId);
    }

private:
    void reloadFromDiskLocked() {
        mPackages.clear();

        const char *pkgFiles[] = {
            "/userdisk/miniapp/data/mini_app/pkg/packages.json",
            "/etc/miniapp/resources/local_packages.json",
        };

        for (const char *path : pkgFiles) {
            std::string raw = readTextFile(path);
            if (raw.empty()) continue;
            std::string err;
            Json root = Json::parse(raw, err, JsonParse::STANDARD);
            if (!err.empty() || !root.is_object()) continue;

            const Json &arr = root["packages"].is_array() ? root["packages"] : root["PackageList"];
            if (!arr.is_array()) continue;

            for (const auto &item : arr.array_items()) {
                if (!item.is_object()) continue;
                std::string id = item["appid"].string_value();
                if (id.empty()) id = item["id"].string_value();
                if (id.empty()) continue;
                if (mPackages.find(id) != mPackages.end()) continue;

                PackageInfo info;
                info.appid = id;
                info.name = item["name"].is_string() ? item["name"].string_value()
                          : (item["appName"].is_string() ? item["appName"].string_value()
                          : item["Name"].string_value());
                info.version = item["version"].is_string() ? item["version"].string_value()
                             : item["Version"].string_value();
                if (info.version.empty()) info.version = "1.0.0";
                info.props = item["props"];
                info.category = item["category"].is_string() ? item["category"].string_value()
                              : item["Category"].string_value();
                info.icon = item["icon"].string_value();
                info.installPath = item["installPath"].is_string() ? item["installPath"].string_value()
                                 : item["pkgDir"].string_value();
                if (info.installPath.empty()) {
                    std::string base = "/userdisk/miniapp/data/mini_app/pkg/" + id;
                    bool useB = item["b"].bool_value();
                    if (useB && pathExists(base + "/b")) info.installPath = base + "/b";
                    else if (pathExists(base + "/a")) info.installPath = base + "/a";
                    else if (pathExists(base + "/b")) info.installPath = base + "/b";
                    else if (pathExists(base)) info.installPath = base;
                }
                info.dataDir = "/userdisk/miniapp/data/mini_app/data/" + id;
                info.flag = item["flag"].int_value();
                mPackages.emplace(id, std::move(info));
            }
        }
    }

    std::mutex mMtx;
    std::map<std::string, PackageInfo> mPackages;
    std::vector<PackageObserver *> mObservers;
    std::map<int, std::function<void(ObserverType, const PackageInfo &)>> mFuncObservers;
    int mNextObsId = 1;
};

} // namespace

PackageManager::~PackageManager() = default;

PackageManager *PackageManager::instance() {
    static OpenFalconJQuickPackageManager sInstance;
    return &sInstance;
}

namespace Updater {

AppUpdateManager::AppUpdateManager() = default;
AppUpdateManager::~AppUpdateManager() = default;

AppUpdateManager *AppUpdateManager::getInstance() {
    static AppUpdateManager sInstance;
    return &sInstance;
}

std::string AppUpdateManager::getExtInfo() {
    return "";
}

void AppUpdateManager::updateAppInfo(const std::string & /*infoJson*/) {
    // No-op in stock compatibility runtime to preserve stock package state
}

void AppUpdateManager::registerAppUpdateInfoCallback(const UpdateInfoCb &cb) {
    mInfoCb = cb;
}

void AppUpdateManager::registerAppUpdateInfoReportCallback(const UpdateReportCb &cb) {
    mReportCb = cb;
}

void AppUpdateManager::startDownload(
    const std::string & /*appId*/,
    const std::function<void(DownloadResult, int)> &cb) {
    if (cb) cb(DOWNLOAD_FAILED, 0);
}

void AppUpdateManager::installUpdate(
    const std::string & /*appId*/,
    const std::function<void(InstallResult)> &cb) {
    if (cb) cb(INSTALL_FAILED);
}

} // namespace Updater

} // namespace JQuick
