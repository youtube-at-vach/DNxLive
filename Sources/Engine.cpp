#include "Engine.h"
#include "Media.hpp"
#include "Routing.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
using namespace dnx;

DNInput dn_input() {
    static thread_local Input current;
    static thread_local std::string error;
    current = {};
    error.clear();
    static thread_local std::string format;
    format.clear();
    int recommended = 10;
    DNVideo video{};
    try {
        Device device;
        current = std::move(device.info);
        video = device.videoInfo(current.locked,current.port=="SDI");
        if (!current.locked) error = "No signal. Check the cable and input in Desktop Video Setup.";
        else {
            for (auto &m: current.modes) if (m.id == current.detected) {
                format = m.name;
                bool high = m.scale > 30*m.duration;
                recommended = m.height==720 ? 6 : m.height==1080 ? (high ? 12:10) : (high ? 35:30);
            }
            if (format.empty()) error = "Unsupported input. Use 720p, 1080p or 2160p.";
        }
        if (current.accessProblem) error = current.accessProblem;
    } catch (const std::exception &e) { error = e.what(); }
    return {current.name.c_str(),current.port.c_str(),current.audio.c_str(),format.c_str(),
        error.c_str(), current.detected,recommended,video};
}

struct DNSession {
    const uint32_t id;
    const int mbps;
    const bool test;
    std::string key;
    std::atomic<int> state{0};
    std::string error;
    Stats stats;
    std::mutex videoMutex;
    DNVideo video{};
    std::atomic<int> interruptions{0};
    Preview preview;
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Packet> queue;
    size_t bytes = 0;
    bool overflow = false;
    std::thread worker;
    DNSession(uint32_t m, int b, int continuous, const char *k):id(m),mbps(b),test(!k && !continuous),key(k?k:"") {}
    void eraseKey() {
        volatile char *data = key.data();
        for (size_t i=0; i<key.size(); ++i) data[i]=0;
        key.clear();
    }
    void enqueue(Packet &&p) {
        std::lock_guard lock(mutex);
        if (stats.stop) return;
        if (queue.size()>=480 || bytes+p.bytes.size()>(32u<<20)) overflow = true;
        else {
            bytes += p.bytes.size();
            queue.push_back(std::move(p));
        }
        ready.notify_one();
    }
    void run() {
        Media media(stats,&preview);
        Device device;
        auto &modes = device.info.modes;
        auto mode = std::find_if(modes.begin(),modes.end(),[this](const Mode &m){return m.id==id;});
        if (device.info.accessProblem) throw std::runtime_error(device.info.accessProblem);
        require(mode!=modes.end() && device.info.locked && device.info.detected==id,
            "DNxIQ input changed. Click Rescan.");
        if (stats.stop) return;
        media.open(*mode,mbps,key.empty()?nullptr:key.c_str());
        eraseKey();
        if (stats.stop) return;
        auto receiver=[this](Packet&& p){enqueue(std::move(p));};
        auto initial=device.signal();
        Routing route(id,initial.port);
        stats.port=initial.name();
        device.start(id,mbps,receiver);
        auto start=av_gettime_relative(), lastVideo=start, nextCheck=start;
        int64_t prevVideo=0, lastRestart=0, nextDetails=0;
        Signal previous{};
        while (!stats.stop) {
            media.checkSender();
            device.check();
            auto now=av_gettime_relative();
            if (stats.frames!=prevVideo) {
                lastVideo=now; prevVideo=stats.frames; stats.recovering=0;
            }
            if (prevVideo && stats.audio>0) state=1;
            if (test && now-start>=10000000) break;
            bool event=device.sourceChanged();
            if (now>=nextCheck || event) {
                nextCheck=now+100000;
                if (auto source=device.audioSource()) stats.audioSource=source;
                auto signal=device.signal();
                stats.port=signal.name();
                // Use the worker's existing signal check. Never poll the device
                // from the UI timer or hold a lock across SDK calls.
                if (stats.metering && (now>=nextDetails || previous.locked!=signal.locked ||
                                       previous.port!=signal.port || previous.mode!=signal.mode)) {
                    auto detail=device.videoInfo(signal.locked,signal.port==bmdVideoConnectionSDI);
                    previous=signal;
                    nextDetails=now+1000000;
                    std::lock_guard guard(videoMutex);
                    video=detail;
                }
                bool stalled=now-lastVideo>=2000000 && (!lastRestart || now-lastRestart>=10000000);
                auto action=route.update(signal,now,event || stalled);
                if (action==Routing::expired)
                    throw std::runtime_error("The original format did not return within 20 seconds. Click Rescan.");
                if (action==Routing::pause) {
                    ++interruptions;
                    device.stop();
                    {
                        std::lock_guard guard(mutex);
                        queue.clear(); bytes=0; overflow=false;
                    }
                    media.restartInput();
                    prevVideo=stats.frames;
                }
                if (route.waiting()) {
                    stats.recovering=signal.locked && signal.mode!=id ? 2:1;
                    media.hold(route.elapsed(now));
                    if (action==Routing::restart && !stats.stop) {
                        stats.recovering=3;
                        try {
                            device.start(id,mbps,receiver);
                            route.resumed();
                            lastVideo=lastRestart=av_gettime_relative();
                        } catch (const std::runtime_error &) {
                            device.stop();
                            route.retry();
                            std::lock_guard guard(mutex);
                            queue.clear(); bytes=0; overflow=false;
                        }
                    }
                }
            }
            if (!route.waiting() && now-lastVideo>=4000000)
                throw std::runtime_error("Video did not resume. Check the input signal.");
            std::unique_lock lock(mutex);
            ready.wait_for(lock,std::chrono::milliseconds(100),[this]{return stats.stop || overflow || !queue.empty();});
            require(!overflow,"This Mac cannot keep up with capture. Turn off the preview and check CPU usage.");
            if (queue.empty() || stats.stop) continue;
            auto p=std::move(queue.front());
            queue.pop_front();
            bytes-=p.bytes.size();
            lock.unlock();
            media.push(std::move(p));
        }
        if (!stats.stop) media.finish();
    }
    void main() noexcept {
        try { run(); }
        catch (const std::exception &e) { if (!stats.stop) error=e.what(); }
        eraseKey();
        state.store(error.empty()?2:3);
    }
};

DNSession *dn_create(uint32_t id, int32_t mbps, int32_t continuous, const char *key) {
    try { return new DNSession(id,mbps,continuous,key); } catch (...) { return nullptr; }
}
void dn_set_monitoring(DNSession *s, int32_t video, int32_t meters) {
    s->stats.metering=meters!=0;
    s->preview.setEnabled(video!=0);
}
CVPixelBufferRef dn_copy_preview(DNSession *s) {return s->preview.take();}
void dn_start(DNSession *s) {
    try { s->worker = std::thread([s]{s->main();}); }
    catch (...) { s->error="Could not start the session."; s->state=3; }
}
DNMeters dn_meters(DNSession *s) {
    auto &m = s->stats;
    int state = s->state.load();
    std::lock_guard guard(s->videoMutex);
    return {state,m.frames,m.audio,m.bytes,m.gaps,m.left,m.right,m.keyInterval,m.duration,
            state==3 ? s->error.c_str() : "",m.audioSource.load(),m.filling.load(),m.recovering.load(),
            m.port.load(),s->preview.failed.load(),s->preview.count.load(),
            m.send.written.load(),m.send.pending.load(),m.send.waitSeconds(),s->video,s->interruptions.load()};
}
DNPeaks dn_take_peaks(DNSession *s) {return s->stats.takePeaks();}
int64_t dn_buffer_capacity() {return SendBuffer::maxBytes;}
double dn_buffer_seconds() {return SendBuffer::maxAgeUs * 1e-6;}
void dn_stop(DNSession *s) { s->stats.stop=true; s->ready.notify_all(); }
void dn_release(DNSession *s) {
    dn_stop(s);
    if (s->worker.joinable()) s->worker.join();
    delete s;
}
