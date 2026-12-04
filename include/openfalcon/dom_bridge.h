// SPDX-License-Identifier: MIT
#pragma once

#include "jquick/jquick_abi.h"
#include "openfalcon/dom_node.h"
#include "openfalcon/renderer.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace openfalcon {

class DomBridge {
public:
    using LaunchAppCallback = std::function<bool(const std::string &appId, const std::string &page)>;
    using ExitAppCallback = std::function<void()>;

    DomBridge(WlCairoWindow *window);
    ~DomBridge();

    void attachContext(JSContext *ctx, const std::string &vueRuntimeJs,
                       const std::string &appId, const std::string &workspaceDir,
                       const std::string &dataDir);
    void detachContext();

    DomNode *activeRoot() const { return mActiveRoot; }
    void setActiveRoot(int nodeId);

    DomNode *getNode(int id) const;
    int createNode(const std::string &tag);
    void destroyAllNodes();

    // Input dispatch from WlCairoWindow
    void onTouch(TouchPhase phase, float lx, float ly);

    // Ensure flex layout is up to date (O(1) no-op when subtreeLayoutDirty is false)
    void ensureLayout();

    // Flush coalesced scroll/loadmore events once per frame before layout & render
    bool hasPendingPreRenderEvents() const { return mPendingScrollNodeId > 0; }
    void flushPreRenderEvents(bool forceFinalScroll = false);

    // Post-render image load/error & viewport appear/disappear event dispatch
    void flushPostRenderEvents();

    void registerAppearNode(int nodeId, bool enabled);
    bool scrollToNode(int nodeId, float offsetPx);
    bool applyCachedStyle(int nodeId, const std::string &cacheKey);
    void storeCachedStyle(const std::string &cacheKey, const ComputedStyle &st);

    // Hardware key navigation: returns true if consumed by JS or page stack back
    bool dispatchNavigateBack();
    void dispatchHardwareKey(const std::string &keyName, int action);
    void dispatchLifecycleAppShow(bool visible);

    void setLaunchAppCallback(LaunchAppCallback cb) { mLaunchAppCb = std::move(cb); }
    void setExitAppCallback(ExitAppCallback cb) { mExitAppCb = std::move(cb); }

    WlCairoWindow *window() const { return mWindow; }
    JSContext *context() const { return mCtx; }

private:
    DomNode *hitTest(DomNode *node, float px, float py, float offsetX, float offsetY);
    DomNode *findScrollableAncestor(DomNode *node);
    void emitDomEvent(int nodeId, const char *type, float x, float y, bool bubble, JSValue extraObj = JS_UNDEFINED);

    WlCairoWindow *mWindow = nullptr;
    JSContext *mCtx = nullptr;

    int mNextNodeId = 1;
    std::unordered_map<int, std::unique_ptr<DomNode>> mNodes;
    std::unordered_set<int> mAppearNodes;
    std::unordered_map<std::string, ComputedStyle> mStyleCache;
    DomNode *mActiveRoot = nullptr;

    // Touch / scroll gesture state
    bool mPointerDown = false;
    bool mDragging = false;
    bool mDownHasTouchListener = false;
    float mDownX = 0.0f;
    float mDownY = 0.0f;
    float mLastX = 0.0f;
    float mLastY = 0.0f;
    int mDownNodeId = 0;
    int mScrollNodeId = 0;
    int mPendingScrollNodeId = 0;
    float mPendingScrollLx = 0.0f;
    float mPendingScrollLy = 0.0f;

    LaunchAppCallback mLaunchAppCb;
    ExitAppCallback mExitAppCb;
};

} // namespace openfalcon
