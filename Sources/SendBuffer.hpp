#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>
extern "C" {
#include <libavutil/time.h>
}

namespace dnx {
struct SendStats {
    std::atomic<int64_t> pending{0}, oldest{0}, written{0};
    double waitSeconds() const {
        const auto start=oldest.load();
        return start ? (av_gettime_relative()-start)*1e-6 : 0;
    }
};

// The muxer produces one ordered FLV byte stream. Only this worker accesses
// the open RTMPS socket. Count the current write until it actually returns.
class SendBuffer {
public:
    using Write = std::function<bool(const uint8_t *,int)>;
    static constexpr int64_t maxBytes=96LL<<20, maxAgeUs=15000000;
private:
    struct Block {int64_t time; std::vector<uint8_t> data;};
    SendStats &stats;
    Write write;
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Block> queue;
    bool ending=false;
    std::atomic<bool> cancelled{false};
    std::atomic<const char *> issue{nullptr};
    std::thread worker;

    bool fail(const char *message) {
        const char *expected=nullptr;
        issue.compare_exchange_strong(expected,message);
        return false;
    }
    bool withinLimits(int64_t now,int n) {
        if (stats.pending>maxBytes-n)
            return fail("Send buffer reached 96 MiB. Lower the target bitrate.");
        auto first=stats.oldest.load();
        if (first && now-first>=maxAgeUs)
            return fail("Send delay reached 15 seconds. Check upload speed and lower the target bitrate.");
        return true;
    }
    void run() noexcept {
        try {
            for (;;) {
                std::unique_lock lock(mutex);
                ready.wait(lock,[&]{return ending || interrupted() || !queue.empty();});
                if (interrupted() || queue.empty() || !withinLimits(av_gettime_relative(),0)) return;
                auto block=std::move(queue.front());
                queue.pop_front();
                lock.unlock();
                if (!write(block.data.data(),int(block.data.size()))) {
                    if (!cancelled) fail("Disconnected or timed out. Check your network and streaming destination.");
                    return;
                }
                lock.lock();
                stats.written+=block.data.size();
                stats.pending-=block.data.size();
                stats.oldest=queue.empty() ? 0:queue.front().time;
            }
        } catch (...) {fail("Could not continue streaming.");}
    }
    void end(bool cancel) {
        if (!worker.joinable()) return;
        {
            std::lock_guard lock(mutex);
            ending=true;
            cancelled=cancel;
        }
        ready.notify_one();
        worker.join();
    }
public:
    SendBuffer(SendStats &s,Write fn):stats(s),write(std::move(fn)),worker([this]{run();}) {}
    ~SendBuffer() {end(true);}
    bool interrupted() const {return cancelled || issue.load()!=nullptr;}
    void check() const {if (auto msg=issue.load()) throw std::runtime_error(msg);}
    // Called from the AVIO C callback. No exception may cross that boundary.
    bool push(const uint8_t *data,int size) noexcept {
        if (size<=0) return size==0;
        try {
            std::lock_guard lock(mutex);
            const auto now=av_gettime_relative();
            if (ending || interrupted() || !withinLimits(now,size)) return false;
            queue.push_back({now,{data,data+size}});
            if (!stats.pending) stats.oldest=now;
            stats.pending+=size;
            ready.notify_one();
            return true;
        } catch (...) {return fail("Insufficient memory for the send buffer.");}
    }
    void finish() {end(false);check();}
};
}
