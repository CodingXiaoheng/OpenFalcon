// SPDX-License-Identifier: MIT
#include "jquick/jquick_abi.h"
#include "openfalcon/dom_bridge.h"
#include "openfalcon/pkg_manager.h"
#include "openfalcon/power_manager.h"
#include "openfalcon/renderer.h"
#include "openfalcon/system_jsapis.h"

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fstream>
#include <poll.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

volatile sig_atomic_t g_quitSignal = 0;

void onSignal(int) {
    g_quitSignal = 1;
}

void onCrashSignal(int sig) {
    void *frames[32];
    int n = backtrace(frames, 32);
    fprintf(stderr, "\n[OpenFalcon] CRASH signal %d (%d frames):\n", sig, n);
    for (int i = 0; i < n; ++i) {
        Dl_info info{};
        if (dladdr(frames[i], &info) && info.dli_fname) {
            uintptr_t off = reinterpret_cast<uintptr_t>(frames[i]) - reinterpret_cast<uintptr_t>(info.dli_fbase);
            fprintf(stderr, "  #%02d %p (%s + 0x%lx) [%s]\n",
                    i, frames[i], info.dli_fname, static_cast<unsigned long>(off),
                    info.dli_sname ? info.dli_sname : "?");
        } else {
            fprintf(stderr, "  #%02d %p\n", i, frames[i]);
        }
    }
    fflush(stderr);
    _exit(128 + sig);
}

int64_t monotonicNowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL + ts.tv_nsec / 1000000LL;
}

std::string readTextFile(const std::string &path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return {};
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool readBinaryFile(const std::string &path, std::vector<uint8_t> &out) {
    FILE *fp = fopen(path.c_str(), "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0 || sz > 64L * 1024L * 1024L) {
        fclose(fp);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    if (sz > 0 && fread(out.data(), 1, out.size(), fp) != out.size()) {
        fclose(fp);
        return false;
    }
    fclose(fp);
    return true;
}

std::string executableDir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    buf[n] = '\0';
    std::string s(buf);
    size_t sl = s.rfind('/');
    return (sl != std::string::npos) ? s.substr(0, sl) : ".";
}

std::string findFirstExisting(const std::vector<std::string> &candidates) {
    struct stat st{};
    for (const auto &c : candidates) {
        if (!c.empty() && stat(c.c_str(), &st) == 0) return c;
    }
    return {};
}

std::string jsonEscapeStr(const std::string &s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

class RuntimeHost {
public:
    bool init(bool stripMode, const std::string &sockPath) {
        std::string exe = executableDir();
        std::string vuePath = findFirstExisting({
            "/usr/share/openfalcon/vue.runtime.common.prod.js",
            exe + "/../third_party/vue2/vue.runtime.common.prod.js",
            exe + "/../../third_party/vue2/vue.runtime.common.prod.js",
            "./third_party/vue2/vue.runtime.common.prod.js"
        });
        if (vuePath.empty()) {
            fprintf(stderr, "[OpenFalcon] Cannot find vue.runtime.common.prod.js\n");
            return false;
        }
        mVueRuntimeJs = readTextFile(vuePath);

        mHomeAppDir = findFirstExisting({
            "/usr/share/openfalcon/apps/openpen-home",
            exe + "/../apps/openpen-home",
            exe + "/../../apps/openpen-home",
            "./apps/openpen-home"
        });
        if (mHomeAppDir.empty()) {
            fprintf(stderr, "[OpenFalcon] Cannot find built-in apps/openpen-home\n");
            return false;
        }

        if (!mWindow.init(stripMode, 800, 254, 113)) {
            return false;
        }

        mDomBridge = std::make_unique<openfalcon::DomBridge>(&mWindow);
        mPowerMgr = std::make_unique<openfalcon::PowerManager>(&mWindow, mDomBridge.get());
        mPowerMgr->init();

        mPowerMgr->setGoHomeCallback([this]() {
            mPendingLaunchApp = "openpen-home";
            mPendingLaunchPage = "index";
        });

        mWindow.setTouchCallback([this](openfalcon::TouchPhase phase, float lx, float ly) {
            if (mPowerMgr->isScreenOff()) {
                if (phase == openfalcon::TouchPhase::Up) {
                    mPowerMgr->setScreenOff(false);
                }
                return;
            }
            mPowerMgr->notifyUserActivity();
            mDomBridge->onTouch(phase, lx, ly);
        });

        mWindow.setAsyncWakeCallback([this]() {
            mWindow.markDirty();
            if (mRuntimeOpaque.mainLooper.get()) {
                class MarkDirtyTask : public JQuick::Task {
                public:
                    openfalcon::WlCairoWindow *w;
                    explicit MarkDirtyTask(openfalcon::WlCairoWindow *win) : w(win) {}
                    void run() override { if (w) w->markDirty(); }
                };
                mRuntimeOpaque.mainLooper->enqueueAt(new MarkDirtyTask(&mWindow), jquick_get_current_time(), 0);
            }
        });

        if (!mControlServer.start(sockPath)) {
            fprintf(stderr, "[OpenFalcon] Warning: could not bind debug socket %s\n", sockPath.c_str());
        }

        // Bootstrap temporary parser runtime to initialize package registry
        JSRuntime *tmpRt = JS_NewRuntime();
        JSContext *tmpCtx = JS_NewContext(tmpRt);
        mPkgMgr.ensureDirectoriesAndRegistry(tmpCtx);
        JS_FreeContext(tmpCtx);
        JS_FreeRuntime(tmpRt);

        return launchApp("openpen-home", "index");
    }

    void shutdown() {
        closeCurrentSession();
        mControlServer.stop();
        if (mPowerMgr) mPowerMgr->shutdown();
        mWindow.shutdown();
    }

    bool launchApp(const std::string &appId, const std::string &entryPage) {
        if (mCtx && appId == mCurrentAppId && !entryPage.empty()) {
            std::string ep = jsonEscapeStr(entryPage);
            std::string navCall =
                "(function(){ var ps = $falcon.getCurrentPages();"
                " var top = ps.length ? ps[ps.length-1].pageName : '';"
                " if (top === '" + ep + "') return;"
                " if ('" + ep + "' === 'index') {"
                "   while ($falcon.getCurrentPages().length > 1) $falcon.finish();"
                "   var rem = $falcon.getCurrentPages();"
                "   if (!rem.length || rem[rem.length-1].pageName !== 'index') $falcon.redirectTo('index');"
                " } else {"
                "   $falcon.navTo('" + ep + "');"
                " }"
                "})();";
            JSValue nr = JS_Eval(mCtx, navCall.c_str(), navCall.size(), "<nav>", JS_EVAL_TYPE_GLOBAL);
            JS_FreeValue(mCtx, nr);
            drainJobs();
            mWindow.markDirty();
            return true;
        }

        std::string workspaceDir;
        if (appId == "openpen-home") {
            workspaceDir = mHomeAppDir;
        } else {
            JSRuntime *tmpRt = JS_NewRuntime();
            JSContext *tmpCtx = JS_NewContext(tmpRt);
            openfalcon::MiniAppInfo info;
            bool found = mPkgMgr.findApp(tmpCtx, appId, info);
            JS_FreeContext(tmpCtx);
            JS_FreeRuntime(tmpRt);
            if (!found || info.pkgDir.empty()) {
                fprintf(stderr, "[OpenFalcon] App not found: %s\n", appId.c_str());
                mWindow.showToast("未找到应用: " + appId);
                return false;
            }
            workspaceDir = info.pkgDir;
        }

        closeCurrentSession();

        mCurrentAppId = appId;
        mCurrentWorkspace = workspaceDir;
        std::string dataDir = "/userdisk/miniapp/data/mini_app/data/" + appId;

        mRt = JS_NewRuntime();
        JS_SetMaxStackSize(mRt, 2 * 1024 * 1024);
        JS_SetMemoryLimit(mRt, 96 * 1024 * 1024);

        mRuntimeOpaque = JQuick::RuntimeOpaque{};
        mRuntimeOpaque.mainLooper = JQuick::sp<JQuick::Looper>(new JQuick::Looper());
        mRuntimeOpaque.mainHandlerSp = JQuick::sp<JQuick::Handler>(new JQuick::Handler(mRuntimeOpaque.mainLooper));
        mRuntimeOpaque.mainHandler = mRuntimeOpaque.mainHandlerSp.get();
        JS_SetRuntimeOpaque(mRt, &mRuntimeOpaque);
        JS_SetModuleLoaderFunc(mRt, moduleNormalize, moduleLoader, this);

        mCtx = JS_NewContext(mRt);
        mContextOpaque = JQuick::AppContextOpaque{};
        mContextOpaque.appid = appId;
        mContextOpaque.workspace = workspaceDir;
        mContextOpaque.dataDir = dataDir;
        JS_SetContextOpaque(mCtx, &mContextOpaque);

        // Register built-in OpenPenOS system JSAPIs + app's native libs/libjsapi_*.so plugins
        JQuick::clearCModuleLoaders();
        openfalcon::registerAllSystemJsapis(&mWindow, mDomBridge.get(), &mPkgMgr, mPowerMgr.get());
        loadAppNativeLibraries(workspaceDir + "/libs");

        mDomBridge->attachContext(mCtx, mVueRuntimeJs, appId, workspaceDir, dataDir);

        // Boot app entry
        std::string bootCall = "__of_boot_app('" + jsonEscapeStr(entryPage.empty() ? "index" : entryPage) + "');";
        JSValue r = JS_Eval(mCtx, bootCall.c_str(), bootCall.size(), "<boot>", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(r)) {
            JSValue exc = JS_GetException(mCtx);
            const char *es = JS_ToCString(mCtx, exc);
            fprintf(stderr, "[OpenFalcon] Boot exception: %s\n", es ? es : "?");
            if (es) JS_FreeCString(mCtx, es);
            JS_FreeValue(mCtx, exc);
        }
        JS_FreeValue(mCtx, r);
        drainJobs();
        mWindow.markDirty();
        fprintf(stderr, "[OpenFalcon] Launched '%s' (page='%s') from %s\n",
                appId.c_str(), entryPage.c_str(), workspaceDir.c_str());
        return true;
    }

    void runLoop() {
        while (!g_quitSignal) {
            drainJobs();
            checkPendingNavigation();

            int64_t now = monotonicNowMs();
            int64_t nextLooperMs = mRuntimeOpaque.mainLooper.get()
                                       ? mRuntimeOpaque.mainLooper->drainDueTasks()
                                       : -1;
            drainJobs();
            checkPendingNavigation();

            int64_t nextToastMs = mWindow.checkTimers(now);
            int64_t nextPowerMs = mPowerMgr->checkIdleAndHoldTimers(now);

            if (!mPowerMgr->isScreenOff() && mWindow.isDirty()) {
                mWindow.renderAndPresent(mDomBridge->activeRoot());
            }
            mWindow.flush();

            int timeoutMs = -1;
            auto mergeTimeout = [&](int64_t t) {
                if (t < 0) return;
                int ti = static_cast<int>(std::min<int64_t>(t, 60000));
                if (timeoutMs < 0 || ti < timeoutMs) timeoutMs = ti;
            };
            mergeTimeout(nextLooperMs);
            mergeTimeout(nextToastMs);
            mergeTimeout(nextPowerMs);

            std::vector<struct pollfd> pfds;
            int wlFd = mWindow.getDisplayFd();
            int looperFd = mRuntimeOpaque.mainLooper.get() ? mRuntimeOpaque.mainLooper->getWakeFd() : -1;
            int sockFd = mControlServer.fd();

            if (wlFd >= 0) pfds.push_back(pollfd{wlFd, POLLIN, 0});
            if (looperFd >= 0) pfds.push_back(pollfd{looperFd, POLLIN, 0});
            if (sockFd >= 0) pfds.push_back(pollfd{sockFd, POLLIN, 0});
            size_t evStartIdx = pfds.size();
            mPowerMgr->appendPollFds(pfds);

            int prc = poll(pfds.data(), pfds.size(), timeoutMs);
            if (prc < 0) continue;

            size_t idx = 0;
            if (wlFd >= 0) {
                if (pfds[idx].revents & (POLLERR | POLLHUP)) {
                    fprintf(stderr, "[OpenFalcon] Wayland connection closed\n");
                    break;
                }
                if (pfds[idx].revents & POLLIN) {
                    mWindow.dispatchPending();
                }
                ++idx;
            }
            if (looperFd >= 0) {
                ++idx; // drained at top of loop
            }
            if (sockFd >= 0) {
                if (pfds[idx].revents & POLLIN) {
                    mControlServer.acceptAndHandle([this](const std::string &m, const std::string &p, const std::string &b) {
                        return handleControlCommand(m, p, b);
                    });
                }
                ++idx;
            }
            mPowerMgr->processPollEvents(pfds, evStartIdx);
        }
    }

private:
    void drainJobs() {
        if (!mRt) return;
        JSContext *ctx1 = nullptr;
        while (JS_ExecutePendingJob(mRt, &ctx1) > 0) {}
    }

    void checkPendingNavigation() {
        if (!mCtx) return;
        if (!mPendingLaunchApp.empty()) {
            std::string aid = std::move(mPendingLaunchApp);
            std::string pg = std::move(mPendingLaunchPage);
            mPendingLaunchApp.clear();
            mPendingLaunchPage.clear();
            launchApp(aid, pg);
            return;
        }

        JSValue global = JS_GetGlobalObject(mCtx);
        JSValue req = JS_GetPropertyStr(mCtx, global, "__of_pending_launch");
        if (JS_IsObject(req)) {
            JS_SetPropertyStr(mCtx, global, "__of_pending_launch", JS_UNDEFINED);
            JSValue av = JS_GetPropertyStr(mCtx, req, "appId");
            JSValue pv = JS_GetPropertyStr(mCtx, req, "page");
            const char *as = JS_IsString(av) ? JS_ToCString(mCtx, av) : nullptr;
            const char *ps = JS_IsString(pv) ? JS_ToCString(mCtx, pv) : nullptr;
            std::string aid = as ? as : "";
            std::string pg = ps ? ps : "index";
            if (as) JS_FreeCString(mCtx, as);
            if (ps) JS_FreeCString(mCtx, ps);
            JS_FreeValue(mCtx, av);
            JS_FreeValue(mCtx, pv);
            JS_FreeValue(mCtx, req);
            JS_FreeValue(mCtx, global);
            if (!aid.empty()) {
                launchApp(aid, pg);
            }
            return;
        }
        JS_FreeValue(mCtx, req);

        JSValue ex = JS_GetPropertyStr(mCtx, global, "__of_pending_exit");
        bool wantExit = JS_ToBool(mCtx, ex) > 0;
        if (wantExit) {
            JS_SetPropertyStr(mCtx, global, "__of_pending_exit", JS_FALSE);
        }
        JS_FreeValue(mCtx, ex);
        JS_FreeValue(mCtx, global);

        if (wantExit) {
            launchApp("openpen-home", "index");
        }
    }

    void closeCurrentSession() {
        if (mWindow.isImeActive()) mWindow.closeIme("", false);
        if (mDomBridge) mDomBridge->detachContext();
        if (mCtx) {
            JS_FreeContext(mCtx);
            mCtx = nullptr;
        }
        if (mRt) {
            JS_FreeRuntime(mRt);
            mRt = nullptr;
        }
        mRuntimeOpaque = JQuick::RuntimeOpaque{};
        mWindow.trimImageCache();
    }

    void loadAppNativeLibraries(const std::string &libsDir) {
        DIR *d = opendir(libsDir.c_str());
        if (!d) return;
        std::vector<std::string> helperLibs;
        std::vector<std::string> jsapiPlugins;
        struct dirent *ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string fn = ent->d_name;
            if (fn.size() <= 3 || fn.find(".so") == std::string::npos) continue;
            if (fn.rfind("libjsapi_", 0) == 0) {
                jsapiPlugins.push_back(libsDir + "/" + fn);
            } else {
                helperLibs.push_back(libsDir + "/" + fn);
            }
        }
        closedir(d);
        std::sort(helperLibs.begin(), helperLibs.end());
        std::sort(jsapiPlugins.begin(), jsapiPlugins.end());

        // Preload bundled dependency .so files (e.g. libs/libcurl.so, libs/libsqlite3.so) with RTLD_GLOBAL
        for (const auto &hl : helperLibs) {
            if (!dlopen(hl.c_str(), RTLD_NOW | RTLD_GLOBAL)) {
                fprintf(stderr, "[OpenFalcon] Helper lib note (%s): %s\n", hl.c_str(), dlerror());
            }
        }
        for (const auto &pl : jsapiPlugins) {
            JQuick::loadNativeJsapiPlugin(pl.c_str());
        }
    }

    std::string handleControlCommand(const std::string & /*method*/, const std::string &uri, const std::string &body) {
        if (!mCtx) return "{\"ret\":-1,\"code\":-1,\"message\":\"no context\"}";

        auto parseField = [&](const char *k1, const char *k2 = nullptr) -> std::string {
            if (body.empty()) return {};
            JSValue b = JS_ParseJSON(mCtx, body.c_str(), body.size(), "<ipc>");
            std::string out;
            if (JS_IsObject(b)) {
                JSValue v = JS_GetPropertyStr(mCtx, b, k1);
                if (JS_IsUndefined(v) && k2) {
                    JS_FreeValue(mCtx, v);
                    v = JS_GetPropertyStr(mCtx, b, k2);
                }
                if (JS_IsString(v)) {
                    const char *s = JS_ToCString(mCtx, v);
                    if (s) { out = s; JS_FreeCString(mCtx, s); }
                }
                JS_FreeValue(mCtx, v);
            }
            JS_FreeValue(mCtx, b);
            return out;
        };

        if (uri == "/install") {
            std::string amrPath = parseField("path", "file");
            std::string appId, err;
            if (amrPath.empty() || !mPkgMgr.installAmr(mCtx, amrPath, appId, err)) {
                return "{\"ret\":-1,\"code\":-1,\"success\":false,\"message\":\"" + jsonEscapeStr(err) + "\"}";
            }
            return "{\"ret\":0,\"code\":0,\"success\":true,\"status\":\"ok\",\"appID\":\"" +
                   jsonEscapeStr(appId) + "\",\"appid\":\"" + jsonEscapeStr(appId) + "\"}";
        }

        if (uri == "/uninstall") {
            std::string appId = parseField("appID", "appid");
            std::string err;
            if (appId.empty() || !mPkgMgr.uninstallApp(mCtx, appId, err)) {
                return "{\"ret\":-1,\"code\":-1,\"success\":false,\"message\":\"" + jsonEscapeStr(err) + "\"}";
            }
            if (mCurrentAppId == appId) {
                mPendingLaunchApp = "openpen-home";
                mPendingLaunchPage = "index";
            }
            return "{\"ret\":0,\"code\":0,\"success\":true,\"status\":\"ok\"}";
        }

        if (uri == "/start") {
            std::string appId = parseField("appID", "appid");
            std::string page = parseField("page");
            if (appId.empty()) {
                return "{\"ret\":-1,\"code\":-1,\"message\":\"missing appID\"}";
            }
            mPowerMgr->setScreenOff(false);
            mPendingLaunchApp = appId;
            mPendingLaunchPage = page.empty() ? "index" : page;
            return "{\"ret\":0,\"code\":0,\"success\":true,\"status\":\"ok\",\"appID\":\"" + jsonEscapeStr(appId) + "\"}";
        }

        if (uri == "/stop") {
            mPendingLaunchApp = "openpen-home";
            mPendingLaunchPage = "index";
            return "{\"ret\":0,\"code\":0,\"success\":true,\"status\":\"ok\"}";
        }

        if (uri == "/list") {
            auto apps = mPkgMgr.listInstalledApps(mCtx, true);
            std::string out = "{\"ret\":0,\"code\":0,\"packages\":[";
            for (size_t i = 0; i < apps.size(); ++i) {
                if (i > 0) out += ",";
                out += "{\"appid\":\"" + jsonEscapeStr(apps[i].appid) +
                       "\",\"appName\":\"" + jsonEscapeStr(apps[i].appName) +
                       "\",\"version\":\"" + jsonEscapeStr(apps[i].version) +
                       "\",\"showOnDesktop\":" + (apps[i].showOnDesktop ? "true" : "false") + "}";
            }
            out += "]}";
            return out;
        }

        if (uri == "/capture") {
            std::string outPath = parseField("path");
            if (outPath.empty()) outPath = "/tmp/miniapp_capture.png";
            bool ok = mWindow.captureViewportPng(outPath, mDomBridge->activeRoot());
            if (!ok) return "{\"ret\":-1,\"code\":-1,\"message\":\"capture failed\"}";
            return "{\"ret\":0,\"code\":0,\"success\":true,\"path\":\"" + jsonEscapeStr(outPath) + "\"}";
        }

        if (uri == "/memoryUsage") {
            JSMemoryUsage mu{};
            JS_ComputeMemoryUsage(mRt, &mu);
            long rssPages = 0;
            FILE *fp = fopen("/proc/self/statm", "r");
            if (fp) {
                long totalPages = 0;
                (void)fscanf(fp, "%ld %ld", &totalPages, &rssPages);
                fclose(fp);
            }
            long rssKb = rssPages * (sysconf(_SC_PAGESIZE) / 1024);
            char buf[512];
            snprintf(buf, sizeof(buf),
                     "{\"ret\":0,\"code\":0,\"activeApp\":\"%s\",\"rssKB\":%ld,\"jsMallocSize\":%lld,\"jsMemoryUsedSize\":%lld,\"imageCacheCount\":%zu}",
                     jsonEscapeStr(mCurrentAppId).c_str(),
                     rssKb,
                     static_cast<long long>(mu.malloc_size),
                     static_cast<long long>(mu.memory_used_size),
                     mWindow.imageCacheCount());
            return buf;
        }

        if (uri == "/trimImageCache") {
            mWindow.trimImageCache();
            if (mRt) JS_RunGC(mRt);
            mWindow.markDirty();
            return "{\"ret\":0,\"code\":0,\"success\":true}";
        }

        return "{\"ret\":-1,\"code\":-1,\"message\":\"unknown endpoint\"}";
    }

    static char *moduleNormalize(JSContext *ctx, const char *base_name, const char *name, void * /*opaque*/) {
        if (!name || !name[0]) return js_strdup(ctx, "");
        // Bare module specifiers ('bridge', 'global', 'pstore_license', 'wifi', etc.) stay untouched!
        if (name[0] != '.' && name[0] != '/') {
            return js_strdup(ctx, name);
        }

        std::string baseDir;
        if (base_name && base_name[0] != '<') {
            std::string bn(base_name);
            size_t sl = bn.rfind('/');
            if (sl != std::string::npos) baseDir = bn.substr(0, sl);
        }

        std::string combined = (name[0] == '/') ? std::string(name + 1)
                             : (baseDir.empty() ? std::string(name) : (baseDir + "/" + name));

        // Canonicalize '.' and '..' segments so normalized name matches .js.bin internal module_name!
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= combined.size()) {
            size_t sl = combined.find('/', pos);
            std::string seg = (sl == std::string::npos) ? combined.substr(pos) : combined.substr(pos, sl - pos);
            if (seg == ".." && !parts.empty()) {
                parts.pop_back();
            } else if (!seg.empty() && seg != ".") {
                parts.push_back(seg);
            }
            if (sl == std::string::npos) break;
            pos = sl + 1;
        }

        std::string norm;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i > 0) norm.push_back('/');
            norm += parts[i];
        }
        return js_strdup(ctx, norm.c_str());
    }

    static JSModuleDef *moduleLoader(JSContext *ctx, const char *module_name, void *opaque) {
        auto *self = static_cast<RuntimeHost *>(opaque);
        if (auto cmod = JQuick::findCModuleLoader(module_name)) {
            return cmod(ctx, module_name);
        }

        std::string rel = module_name ? module_name : "";
        while (!rel.empty() && rel[0] == '/') rel.erase(0, 1);
        if (rel.rfind("./", 0) == 0) rel.erase(0, 2);

        const std::string &ws = self->mCurrentWorkspace;
        std::string foundPath = findFirstExisting({
            ws + "/" + rel + ".bin",
            ws + "/" + rel,
            ws + "/" + rel + ".js.bin",
            ws + "/" + rel + ".js"
        });

        if (foundPath.empty()) {
            JS_ThrowReferenceError(ctx, "OpenFalcon could not find module '%s' in %s",
                                   module_name, ws.c_str());
            return nullptr;
        }

        std::vector<uint8_t> buf;
        if (!readBinaryFile(foundPath, buf) || buf.empty()) {
            JS_ThrowReferenceError(ctx, "OpenFalcon failed reading module '%s'", foundPath.c_str());
            return nullptr;
        }

        bool isBytecode = (foundPath.size() > 4 && foundPath.substr(foundPath.size() - 4) == ".bin") ||
                          buf[0] == 0x01 || buf[0] == 0x81 || buf[0] == 0x0c;

        if (isBytecode) {
            JSValue obj = JS_ReadObject(ctx, buf.data(), buf.size(), JS_READ_OBJ_BYTECODE);
            if (JS_IsException(obj)) {
                return nullptr;
            }
            if (JS_VALUE_GET_TAG(obj) != JS_TAG_MODULE) {
                JS_FreeValue(ctx, obj);
                JS_ThrowTypeError(ctx, "'%s' is not an ES module bytecode file", foundPath.c_str());
                return nullptr;
            }
            auto *m = static_cast<JSModuleDef *>(JS_VALUE_GET_PTR(obj));
            JS_FreeValue(ctx, obj);
            return m;
        }

        size_t srcLen = buf.size();
        buf.push_back(0); // QuickJS JS_Eval requires NUL-terminated buffer at input[input_len]
        JSValue funcVal = JS_Eval(ctx, reinterpret_cast<const char *>(buf.data()), srcLen,
                                  module_name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(funcVal)) {
            return nullptr;
        }
        auto *m = static_cast<JSModuleDef *>(JS_VALUE_GET_PTR(funcVal));
        JS_FreeValue(ctx, funcVal);
        return m;
    }

    openfalcon::WlCairoWindow mWindow;
    std::unique_ptr<openfalcon::DomBridge> mDomBridge;
    openfalcon::PackageManager mPkgMgr;
    openfalcon::ControlSocketServer mControlServer;
    std::unique_ptr<openfalcon::PowerManager> mPowerMgr;

    std::string mVueRuntimeJs;
    std::string mHomeAppDir;

    JSRuntime *mRt = nullptr;
    JSContext *mCtx = nullptr;
    JQuick::RuntimeOpaque mRuntimeOpaque;
    JQuick::AppContextOpaque mContextOpaque;

    std::string mCurrentAppId;
    std::string mCurrentWorkspace;
    std::string mPendingLaunchApp;
    std::string mPendingLaunchPage;
};

} // namespace

int main(int argc, char **argv) {
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGSEGV, onCrashSignal);
    signal(SIGABRT, onCrashSignal);
    signal(SIGBUS, onCrashSignal);

#if defined(__aarch64__)
    bool stripMode = true;
#else
    bool stripMode = false;
#endif
    std::string sockPath = "/var/run/miniapp-dbg.socket";
    std::string initialApp;
    std::string initialPage = "index";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--windowed") stripMode = false;
        else if (a == "--x3s-strip") stripMode = true;
        else if (a == "--socket" && i + 1 < argc) sockPath = argv[++i];
        else if (a == "--app" && i + 1 < argc) initialApp = argv[++i];
        else if (a == "--page" && i + 1 < argc) initialPage = argv[++i];
    }
    if (const char *envWin = getenv("OPENFALCON_WINDOWED")) {
        if (strcmp(envWin, "1") == 0) stripMode = false;
    }
    if (const char *envSock = getenv("OPENFALCON_SOCKET")) {
        if (envSock[0]) sockPath = envSock;
    }

    RuntimeHost host;
    if (!host.init(stripMode, sockPath)) {
        return 1;
    }
    if (!initialApp.empty()) {
        host.launchApp(initialApp, initialPage);
    }
    host.runLoop();
    host.shutdown();
    return 0;
}
