// SPDX-License-Identifier: MIT
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace openfalcon {

class AidClient {
public:
    using EventCallback = std::function<void(const std::string &eventType, const std::string &rawJson)>;

    AidClient() = default;
    ~AidClient();

    void start(EventCallback onEvent);
    void stop();

    bool isVoiceRecording() const { return mVoiceRecording.load(); }

    static std::string socketPath();
    static bool request(const std::string &method,
                        const std::string &path,
                        const std::string &jsonBody,
                        std::string &respOut,
                        int timeoutMs = 4000,
                        int *httpCodeOut = nullptr);

    static void requestAsync(const std::string &method,
                             const std::string &path,
                             const std::string &jsonBody,
                             int timeoutMs = 15000,
                             std::function<void(bool ok, const std::string &resp)> done = nullptr);

private:
    EventCallback mOnEvent;
    std::atomic<bool> mRunning{false};
    std::atomic<bool> mVoiceRecording{false};
    std::atomic<int> mSubFd{-1};
    std::thread mWatchThread;

    void watchLoop();
};

} // namespace openfalcon
