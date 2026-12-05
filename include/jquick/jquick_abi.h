// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

extern "C" {
#include "quickjs.h"

int32_t jquick_atomic_inc(volatile int32_t *ptr);
int32_t jquick_atomic_dec(volatile int32_t *ptr);
int32_t jquick_atomic_add(int32_t delta, volatile int32_t *ptr);
bool jquick_atomic_cas(int32_t oldval, int32_t newval, volatile int32_t *ptr);

void *jquick_mutex_create(void);
void jquick_mutex_destroy(void *mutex);
int jquick_mutex_lock(void *mutex);
int jquick_mutex_unlock(void *mutex);

void *jquick_condition_create(void);
void jquick_condition_destroy(void *cond);
int jquick_condition_signal(void *cond);
int jquick_condition_broadcast(void *cond);
int jquick_condition_wait(void *cond, void *mutex);
int jquick_condition_wait_with_timeout(void *cond, void *mutex, int32_t timeout_ms);

void *jquick_thread_create(const char *name, void *(*fn)(void *), void *arg);
void *jquick_thread_create_with_stack_size(const char *name, void *(*fn)(void *), void *arg, int stack_size);
void jquick_thread_destroy(void *thread);
uint64_t jquick_thread_get_current(void);
void jquick_thread_set_current_name(const char *name);
void jquick_thread_set_name(void *thread, const char *name);
void jquick_thread_set_priority(void *thread, int priority);

int64_t jquick_get_current_time(void);
int64_t jquick_get_current_time_ns(void);
int64_t jquick_get_real_time(void);
void jquick_sleep(int32_t ms);
void jquick_compiler_barrier(void);
void jquick_memory_barrier(void);

typedef JSModuleDef *(*JQuickCModuleLoaderFn)(JSContext *ctx, const char *module_name);
void registerCModuleLoader(const char *module_name, JQuickCModuleLoaderFn loader);
}

namespace JQuick {

class REF_BASE;

class weakref_impl {
public:
    virtual ~weakref_impl();
    volatile int32_t mStrong; // +8
    volatile int32_t mWeak;   // +12
    REF_BASE *mBase;          // +16

    explicit weakref_impl(REF_BASE *base)
        : mStrong(0), mWeak(0), mBase(base) {}
};

class REF_BASE {
public:
    virtual ~REF_BASE();
    weakref_impl *mRefs; // +8

    REF_BASE();
    REF_BASE(const REF_BASE &) = delete;
    REF_BASE &operator=(const REF_BASE &) = delete;

    void incStrong() const {
        if (mRefs) {
            jquick_atomic_inc(&mRefs->mStrong);
            jquick_atomic_inc(&mRefs->mWeak);
        }
    }

    void decStrong() const {
        if (!mRefs) return;
        weakref_impl *refs = mRefs;
        int32_t prevStrong = jquick_atomic_dec(&refs->mStrong);
        if (prevStrong == 1) {
            REF_BASE *base = refs->mBase;
            refs->mBase = nullptr;
            if (jquick_atomic_dec(&refs->mWeak) == 1) {
                delete refs;
            }
            delete base;
        } else {
            if (jquick_atomic_dec(&refs->mWeak) == 1) {
                delete refs;
            }
        }
    }
};

template <typename T>
class sp {
public:
    T *m_ptr;

    sp() : m_ptr(nullptr) {}
    sp(T *p) : m_ptr(p) {
        if (m_ptr) m_ptr->incStrong();
    }
    sp(const sp<T> &o) : m_ptr(o.m_ptr) {
        if (m_ptr) m_ptr->incStrong();
    }
    ~sp() {
        if (m_ptr) m_ptr->decStrong();
    }
    sp<T> &operator=(const sp<T> &o) {
        T *old = m_ptr;
        m_ptr = o.m_ptr;
        if (m_ptr) m_ptr->incStrong();
        if (old) old->decStrong();
        return *this;
    }
    T *get() const { return m_ptr; }
    T *operator->() const { return m_ptr; }
    T &operator*() const { return *m_ptr; }
    explicit operator bool() const { return m_ptr != nullptr; }
};

// Exact vtable slot order required by binary plugins:
// slot 0 (+0): run()
// slot 1 (+8): ~Task() D1
// slot 2 (+16): ~Task() D0
// slot 3 (+24): tryCleanup()
class Task {
public:
    bool mAutoCleanup = true; // +8
    virtual void run() = 0;
    virtual ~Task();
    virtual void tryCleanup();
};

class FunctionImplBase : public REF_BASE {
public:
    ~FunctionImplBase() override;
    virtual void operator()() = 0; // slot 2 (+16)
};

template <typename Sig>
class Function;

template <>
class Function<void ()> {
public:
    sp<FunctionImplBase> mImpl;
    Function() = default;
    explicit Function(FunctionImplBase *impl) : mImpl(impl) {}
    Function(const Function &o) : mImpl(o.mImpl) {}
    ~Function() = default;
    void operator()() const {
        if (mImpl.get()) (*mImpl.get())();
    }
};

struct ScheduledTask {
    int64_t due_ms;
    int what;
    Task *task;
};

// Offset +64 (qword[8]) MUST hold uint64_t mThreadId for ABI compatibility!
class Looper : public REF_BASE {
public:
    void *mQueueMutex;            // +16
    void *mQueueCond;             // +24
    int mWakeEventFd;             // +32
    int mRunning;                 // +36
    void *mInternalQueue;         // +40
    uint64_t mReserved1;          // +48
    uint64_t mReserved2;          // +56
    uint64_t mThreadId;           // +64 (exact offset 8 * sizeof(uint64_t))

    Looper();
    ~Looper() override;

    static sp<Looper> myLooper();
    uint64_t getThreadId() const;
    int getWakeFd() const { return mWakeEventFd; }
    void enqueueAt(Task *task, int64_t due_ms, int what);
    bool enqueueIfRunning(Task *task, int64_t due_ms, int what);
    int64_t drainDueTasks(); // executes due tasks and returns ms until next timer (-1 if empty)
    void clearPendingTasks();
    void stop();
};

class Handler : public REF_BASE {
public:
    Looper *mLooper; // +16
    void *mMutex;    // +24
    void *mCond;     // +32

    Handler();
    explicit Handler(sp<Looper> looper);
    ~Handler() override;

    sp<Looper> getLooper() const;
    bool postAtTime(Task *task, long long uptimeMillis, int what);
    bool postDelayed(Task *task, long long delayMillis, int what);
    bool postAndWait(Task *task);
    bool run(Task *task);
};

class ThreadPool {
public:
    void *mImpl;
    ThreadPool();
    ~ThreadPool();
    static ThreadPool *instance();
    void execute(Function<void ()> fn);
    void execute(const std::string &group, const std::string &name, Function<void ()> fn);
};

struct AppContextOpaque {
    void *vptr_placeholder = nullptr; // +0
    std::string appid;                // +8 (matches JQuick::getAppid offset +8!)
    std::string workspace;
    std::string dataDir;
};

struct RuntimeOpaque {
    void *vptr_placeholder = nullptr; // +0
    Handler *mainHandler = nullptr;   // +8 (matches getJSLooper deref [opaque + 8]!)
    sp<Looper> mainLooper;
    sp<Handler> mainHandlerSp;
};

enum LifecycleState : int {
    LifecycleOnCreate = 0,
    LifecycleOnLaunch = 1,
    LifecycleOnShow = 2,
    LifecycleOnHide = 3,
    LifecycleOnDestroy = 4,
};

using AppLifecycleCallback = void (*)(LifecycleState, const std::string &);
void registerAppLifecycle(AppLifecycleCallback cb);
void notifyAppLifecycle(LifecycleState state, const std::string &appid);
void setScreenFlip(bool flip);
bool isScreenFlipped();

std::string getAppid(JSContext *ctx);
std::string getDataDir(JSContext *ctx);
std::string getWorkspace(JSContext *ctx);
sp<Looper> getJSLooper(JSRuntime *rt);

JQuickCModuleLoaderFn findCModuleLoader(const char *module_name);
std::map<std::string, JQuickCModuleLoaderFn> snapshotCModuleLoaders();
bool loadNativeJsapiPlugin(const char *so_path);
void clearCModuleLoaders();

} // namespace JQuick
