// SPDX-License-Identifier: MIT
#include "audio_watchdog.h"
#include <dlfcn.h>
#include <thread>
#include <chrono>
#include <algorithm>
#include <pthread.h>
#include <android/log.h>

namespace nfs_audio_watchdog {

static std::atomic<long long> lastCallbackUs{0};

static long long steadyMicroseconds() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void* get_graphics_cache_handle() {
    static void* handle = nullptr;
    if (!handle) {
        handle = dlopen("libgraphics_cache.so", RTLD_NOLOAD);
        if (!handle) handle = dlopen("libgraphics_cache.so", RTLD_NOW | RTLD_GLOBAL);
    }
    return handle;
}

void notifyCallbackRendered() {
    lastCallbackUs.store(steadyMicroseconds(), std::memory_order_relaxed);
    typedef void (*FnNotify)();
    static auto fn = reinterpret_cast<FnNotify>(dlsym(get_graphics_cache_handle(), "nfs_audio_watchdog_notify"));
    if (fn) fn();
}

void serviceSyntheticClock(PcmMixer& mixer) {
    typedef uint32_t (*FnAdvance)(uint32_t);
    static auto fn = reinterpret_cast<FnAdvance>(dlsym(get_graphics_cache_handle(), "nfs_audio_watchdog_synthetic_advance"));
    if (fn) {
        uint32_t rate = mixer.rate ? mixer.rate : 48000;
        uint32_t missed = fn(rate);
        if (missed > 0) {
            mixer.advance(missed);
        }
        return;
    }
    // Non-Android host without libgraphics_cache.so: advance the mixer from
    // wall-clock time so DirectSound buffer positions keep moving. Never do it
    // while a real output callback is alive, or positions advance twice.
    const long long callbackUs = lastCallbackUs.load(std::memory_order_relaxed);
    if (callbackUs != 0 && steadyMicroseconds() - callbackUs < 250000) {
        return;
    }
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
    if (micros <= 0) {
        return;
    }
    last = now;
    const uint32_t rate = mixer.rate ? mixer.rate : 48000;
    const uint64_t frames = (uint64_t)rate * (uint64_t)micros / 1000000ull;
    if (frames > 0) {
        mixer.advance(static_cast<unsigned>(std::min<uint64_t>(frames, 4096)));
    }
}

bool isCallbackStalled() {
    typedef int (*FnStalled)();
    static auto fn = reinterpret_cast<FnStalled>(dlsym(get_graphics_cache_handle(), "nfs_audio_watchdog_stalled"));
    return fn ? (fn() != 0) : false;
}

long long lastCallbackAgeMs() {
    const long long callbackUs = lastCallbackUs.load(std::memory_order_relaxed);
    if (!callbackUs) return -1;
    return (steadyMicroseconds() - callbackUs) / 1000;
}

bool canAttemptReconnect() {
    typedef int (*FnCan)();
    static auto fn = reinterpret_cast<FnCan>(dlsym(get_graphics_cache_handle(), "nfs_audio_watchdog_can_reconnect"));
    return fn ? (fn() != 0) : true;
}

void recordReconnectAttempt() {
    typedef void (*FnRecord)();
    static auto fn = reinterpret_cast<FnRecord>(dlsym(get_graphics_cache_handle(), "nfs_audio_watchdog_record_reconnect"));
    if (fn) fn();
}

static std::thread s_watchdogThread;
static std::atomic<bool> s_watchdogRunning{false};

void startWatchdogThread(PcmMixer& mixer) {
    if (s_watchdogRunning.exchange(true, std::memory_order_acq_rel)) return;
    s_watchdogThread = std::thread([&mixer]() {
        pthread_setname_np(pthread_self(), "nfs_audio_wdog");
        while (s_watchdogRunning.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            serviceSyntheticClock(mixer);
        }
    });
}

void stopWatchdogThread() {
    if (!s_watchdogRunning.exchange(false, std::memory_order_acq_rel)) return;
    if (s_watchdogThread.joinable()) {
        s_watchdogThread.join();
    }
}

} // namespace nfs_audio_watchdog
