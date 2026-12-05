// SPDX-License-Identifier: MIT
#include "jquick/jquick_abi.h"

#include <algorithm>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <unistd.h>

extern "C" {

int32_t jquick_atomic_inc(volatile int32_t *ptr) {
    return __atomic_fetch_add(ptr, 1, __ATOMIC_SEQ_CST);
}

int32_t jquick_atomic_dec(volatile int32_t *ptr) {
    return __atomic_fetch_sub(ptr, 1, __ATOMIC_SEQ_CST);
}

int32_t jquick_atomic_add(int32_t delta, volatile int32_t *ptr) {
    return __atomic_fetch_add(ptr, delta, __ATOMIC_SEQ_CST);
}

bool jquick_atomic_cas(int32_t oldval, int32_t newval, volatile int32_t *ptr) {
    int32_t expected = oldval;
    bool ok = __atomic_compare_exchange_n(ptr, &expected, newval, false,
                                          __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return !ok;
}

void *jquick_mutex_create(void) {
    auto *m = static_cast<pthread_mutex_t *>(malloc(sizeof(pthread_mutex_t)));
    if (!m) return nullptr;
    if (pthread_mutex_init(m, nullptr) != 0) {
        free(m);
        return nullptr;
    }
    return m;
}

void jquick_mutex_destroy(void *mutex) {
    if (!mutex) return;
    pthread_mutex_destroy(static_cast<pthread_mutex_t *>(mutex));
    free(mutex);
}

int jquick_mutex_lock(void *mutex) {
    if (!mutex) return -1;
    return pthread_mutex_lock(static_cast<pthread_mutex_t *>(mutex));
}

int jquick_mutex_unlock(void *mutex) {
    if (!mutex) return -1;
    return pthread_mutex_unlock(static_cast<pthread_mutex_t *>(mutex));
}

void *jquick_condition_create(void) {
    auto *c = static_cast<pthread_cond_t *>(malloc(sizeof(pthread_cond_t)));
    if (!c) return nullptr;
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    int rc = pthread_cond_init(c, &attr);
    pthread_condattr_destroy(&attr);
    if (rc != 0) {
        free(c);
        return nullptr;
    }
    return c;
}

void jquick_condition_destroy(void *cond) {
    if (!cond) return;
    pthread_cond_destroy(static_cast<pthread_cond_t *>(cond));
    free(cond);
}

int jquick_condition_signal(void *cond) {
    if (!cond) return -1;
    return pthread_cond_signal(static_cast<pthread_cond_t *>(cond));
}

int jquick_condition_broadcast(void *cond) {
    if (!cond) return -1;
    return pthread_cond_broadcast(static_cast<pthread_cond_t *>(cond));
}

int jquick_condition_wait(void *cond, void *mutex) {
    if (!cond || !mutex) return -1;
    return pthread_cond_wait(static_cast<pthread_cond_t *>(cond),
                             static_cast<pthread_mutex_t *>(mutex));
}

int jquick_condition_wait_with_timeout(void *cond, void *mutex, int32_t timeout_ms) {
    if (!cond || !mutex) return -1;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (timeout_ms > 0) {
        ts.tv_sec += timeout_ms / 1000;
        ts.tv_nsec += static_cast<long>(timeout_ms % 1000) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec += 1;
            ts.tv_nsec -= 1000000000L;
        }
    }
    return pthread_cond_timedwait(static_cast<pthread_cond_t *>(cond),
                                  static_cast<pthread_mutex_t *>(mutex), &ts);
}

void *jquick_thread_create_with_stack_size(const char *name, void *(*fn)(void *), void *arg, int stack_size) {
    auto *th = static_cast<pthread_t *>(malloc(sizeof(pthread_t)));
    if (!th) return nullptr;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (stack_size >= 65536) {
        pthread_attr_setstacksize(&attr, static_cast<size_t>(stack_size));
    }
    int rc = pthread_create(th, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        free(th);
        return nullptr;
    }
    if (name && name[0]) {
        char short_name[16];
        snprintf(short_name, sizeof(short_name), "%s", name);
        pthread_setname_np(*th, short_name);
    }
    return th;
}

void *jquick_thread_create(const char *name, void *(*fn)(void *), void *arg) {
    return jquick_thread_create_with_stack_size(name, fn, arg, 0);
}

void jquick_thread_destroy(void *thread) {
    if (thread) free(thread);
}

uint64_t jquick_thread_get_current(void) {
    return static_cast<uint64_t>(pthread_self());
}

void jquick_thread_set_current_name(const char *name) {
    if (!name) return;
    char short_name[16];
    snprintf(short_name, sizeof(short_name), "%s", name);
    pthread_setname_np(pthread_self(), short_name);
}

void jquick_thread_set_name(void *thread, const char *name) {
    if (!thread || !name) return;
    char short_name[16];
    snprintf(short_name, sizeof(short_name), "%s", name);
    pthread_setname_np(*static_cast<pthread_t *>(thread), short_name);
}

void jquick_thread_set_priority(void * /*thread*/, int /*priority*/) {
    // Non-RT Linux default scheduling policy; intentionally no-op.
}

int64_t jquick_get_current_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL +
           static_cast<int64_t>(ts.tv_nsec) / 1000000LL;
}

int64_t jquick_get_current_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL +
           static_cast<int64_t>(ts.tv_nsec);
}

int64_t jquick_get_real_time(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL +
           static_cast<int64_t>(ts.tv_nsec) / 1000000LL;
}

void jquick_sleep(int32_t ms) {
    if (ms <= 0) return;
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = static_cast<long>(ms % 1000) * 1000000L;
    nanosleep(&req, nullptr);
}

void jquick_compiler_barrier(void) {
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}

void jquick_memory_barrier(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

} // extern "C"

namespace JQuick {

weakref_impl::~weakref_impl() = default;

REF_BASE::REF_BASE() : mRefs(new weakref_impl(this)) {}

REF_BASE::~REF_BASE() = default;

Task::~Task() = default;

void Task::tryCleanup() {
    if (mAutoCleanup) {
        delete this;
    }
}

FunctionImplBase::~FunctionImplBase() = default;

struct InternalTaskEntry {
    int64_t due_ms;
    int what;
    Task *task;
    uint64_t seq;
};

struct LooperQueueImpl {
    std::deque<InternalTaskEntry> tasks;
    uint64_t next_seq = 1;
};

static void insertTaskLocked(LooperQueueImpl *q, Task *task, int64_t due_ms, int what) {
    uint64_t seq = q->next_seq++;
    auto it = std::upper_bound(q->tasks.begin(), q->tasks.end(), due_ms,
                               [](int64_t ms, const InternalTaskEntry &item) {
                                   return ms < item.due_ms;
                               });
    q->tasks.insert(it, InternalTaskEntry{due_ms, what, task, seq});
}

static thread_local Looper *tls_looper = nullptr;

Looper::Looper()
    : mQueueMutex(jquick_mutex_create()),
      mQueueCond(jquick_condition_create()),
      mWakeEventFd(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)),
      mRunning(1),
      mInternalQueue(new LooperQueueImpl()),
      mReserved1(0),
      mReserved2(0),
      mThreadId(jquick_thread_get_current()) {
    static_assert(offsetof(Looper, mThreadId) == 64, "Looper::mThreadId ABI offset must be 64");
    tls_looper = this;
}

Looper::~Looper() {
    if (tls_looper == this) tls_looper = nullptr;
    auto *q = static_cast<LooperQueueImpl *>(mInternalQueue);
    if (q) {
        for (auto &st : q->tasks) {
            if (st.task) st.task->tryCleanup();
        }
        delete q;
    }
    if (mWakeEventFd >= 0) close(mWakeEventFd);
    jquick_condition_destroy(mQueueCond);
    jquick_mutex_destroy(mQueueMutex);
}

sp<Looper> Looper::myLooper() {
    return sp<Looper>(tls_looper);
}

uint64_t Looper::getThreadId() const {
    return mThreadId;
}

void Looper::enqueueAt(Task *task, int64_t due_ms, int what) {
    if (!task) return;
    jquick_mutex_lock(mQueueMutex);
    auto *q = static_cast<LooperQueueImpl *>(mInternalQueue);
    insertTaskLocked(q, task, due_ms, what);
    jquick_condition_signal(mQueueCond);
    jquick_mutex_unlock(mQueueMutex);
    if (mWakeEventFd >= 0) {
        uint64_t one = 1;
        (void)write(mWakeEventFd, &one, sizeof(one));
    }
}

bool Looper::enqueueIfRunning(Task *task, int64_t due_ms, int what) {
    if (!task) return false;
    jquick_mutex_lock(mQueueMutex);
    if (__atomic_load_n(&mRunning, __ATOMIC_RELAXED) == 0) {
        jquick_mutex_unlock(mQueueMutex);
        return false;
    }
    auto *q = static_cast<LooperQueueImpl *>(mInternalQueue);
    insertTaskLocked(q, task, due_ms, what);
    jquick_condition_signal(mQueueCond);
    jquick_mutex_unlock(mQueueMutex);
    if (mWakeEventFd >= 0) {
        uint64_t one = 1;
        (void)write(mWakeEventFd, &one, sizeof(one));
    }
    return true;
}

int64_t Looper::drainDueTasks() {
    if (mWakeEventFd >= 0) {
        uint64_t val = 0;
        while (read(mWakeEventFd, &val, sizeof(val)) > 0) {}
    }
    const int64_t batch_now = jquick_get_current_time();
    jquick_mutex_lock(mQueueMutex);
    auto *q = static_cast<LooperQueueImpl *>(mInternalQueue);
    const uint64_t max_seq = q ? q->next_seq : 0;
    jquick_mutex_unlock(mQueueMutex);

    for (;;) {
        Task *next_task = nullptr;
        int64_t wait_ms = -1;

        jquick_mutex_lock(mQueueMutex);
        q = static_cast<LooperQueueImpl *>(mInternalQueue);
        if (q && !q->tasks.empty()) {
            for (auto it = q->tasks.begin(); it != q->tasks.end() && it->due_ms <= batch_now; ++it) {
                if (it->seq < max_seq) {
                    next_task = it->task;
                    q->tasks.erase(it);
                    break;
                }
            }
            if (!next_task && !q->tasks.empty()) {
                int64_t rem = q->tasks.front().due_ms - jquick_get_current_time();
                wait_ms = rem > 0 ? rem : 0;
            }
        }
        jquick_mutex_unlock(mQueueMutex);

        if (!next_task) {
            return wait_ms;
        }
        next_task->run();
        next_task->tryCleanup();
    }
}

void Looper::clearPendingTasks() {
    if (mWakeEventFd >= 0) {
        uint64_t val = 0;
        while (read(mWakeEventFd, &val, sizeof(val)) > 0) {}
    }
    std::deque<InternalTaskEntry> drained;
    jquick_mutex_lock(mQueueMutex);
    auto *q = static_cast<LooperQueueImpl *>(mInternalQueue);
    if (q) {
        drained.swap(q->tasks);
    }
    jquick_mutex_unlock(mQueueMutex);

    for (auto &st : drained) {
        if (st.task) {
            st.task->tryCleanup();
        }
    }
}

void Looper::stop() {
    jquick_mutex_lock(mQueueMutex);
    __atomic_store_n(&mRunning, 0, __ATOMIC_RELEASE);
    jquick_condition_broadcast(mQueueCond);
    jquick_mutex_unlock(mQueueMutex);
    clearPendingTasks();
}

Handler::Handler()
    : mLooper(tls_looper),
      mMutex(jquick_mutex_create()),
      mCond(jquick_condition_create()) {
    if (mLooper) mLooper->incStrong();
}

Handler::Handler(sp<Looper> looper)
    : mLooper(looper.get()),
      mMutex(jquick_mutex_create()),
      mCond(jquick_condition_create()) {
    if (mLooper) mLooper->incStrong();
}

Handler::~Handler() {
    if (mLooper) mLooper->decStrong();
    jquick_condition_destroy(mCond);
    jquick_mutex_destroy(mMutex);
}

sp<Looper> Handler::getLooper() const {
    return sp<Looper>(mLooper);
}

bool Handler::postAtTime(Task *task, long long uptimeMillis, int what) {
    if (!mLooper || !task) return false;
    mLooper->enqueueAt(task, uptimeMillis > 0 ? uptimeMillis : 0, what);
    return true;
}

bool Handler::postDelayed(Task *task, long long delayMillis, int what) {
    if (!mLooper || !task) return false;
    int64_t due = jquick_get_current_time() + (delayMillis > 0 ? delayMillis : 0);
    mLooper->enqueueAt(task, due, what);
    return true;
}

bool Handler::postAndWait(Task *task) {
    return run(task);
}

namespace {
struct SyncBarrierState {
    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
};

class SyncBarrierTask : public Task {
public:
    Task *mInner;
    std::shared_ptr<SyncBarrierState> mState;

    SyncBarrierTask(Task *inner, std::shared_ptr<SyncBarrierState> state)
        : mInner(inner), mState(std::move(state)) {
        mAutoCleanup = true;
    }

    void run() override {
        Task *inner = mInner;
        mInner = nullptr;
        if (inner) {
            inner->run();
            inner->tryCleanup();
        }
        if (mState) {
            auto st = std::move(mState);
            {
                std::lock_guard<std::mutex> lk(st->mtx);
                st->done = true;
            }
            st->cv.notify_all();
        }
    }

    void tryCleanup() override {
        if (mInner) {
            Task *inner = mInner;
            mInner = nullptr;
            inner->tryCleanup();
        }
        if (mState) {
            auto st = std::move(mState);
            {
                std::lock_guard<std::mutex> lk(st->mtx);
                st->done = true;
            }
            st->cv.notify_all();
        }
        if (mAutoCleanup) {
            delete this;
        }
    }
};
} // namespace

bool Handler::run(Task *task) {
    if (!mLooper || !task) return false;
    if (jquick_thread_get_current() == mLooper->getThreadId()) {
        if (__atomic_load_n(&mLooper->mRunning, __ATOMIC_ACQUIRE) == 0) {
            task->tryCleanup();
            return false;
        }
        task->run();
        task->tryCleanup();
        return true;
    }
    auto state = std::make_shared<SyncBarrierState>();
    auto *barrier = new SyncBarrierTask(task, state);
    if (!mLooper->enqueueIfRunning(barrier, jquick_get_current_time(), 0)) {
        barrier->mInner = nullptr;
        barrier->mState.reset();
        delete barrier;
        mLooper->enqueueAt(task, 0, 0);
        return false;
    }
    std::unique_lock<std::mutex> lk(state->mtx);
    state->cv.wait(lk, [&]() { return state->done; });
    return true;
}

namespace {
struct DetachedFnRunner {
    Function<void ()> fn;
};

void *detached_pool_worker(void *arg) {
    auto *runner = static_cast<DetachedFnRunner *>(arg);
    runner->fn();
    delete runner;
    return nullptr;
}
} // namespace

ThreadPool::ThreadPool() : mImpl(nullptr) {}
ThreadPool::~ThreadPool() = default;

ThreadPool *ThreadPool::instance() {
    static ThreadPool sPool;
    return &sPool;
}

void ThreadPool::execute(Function<void ()> fn) {
    execute("", "jq_pool", fn);
}

void ThreadPool::execute(const std::string & /*group*/, const std::string &name, Function<void ()> fn) {
    auto *runner = new DetachedFnRunner{fn};
    void *th = jquick_thread_create(name.empty() ? "jq_pool" : name.c_str(), detached_pool_worker, runner);
    jquick_thread_destroy(th);
}

} // namespace JQuick
