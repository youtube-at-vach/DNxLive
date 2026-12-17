#pragma once
#include <VideoToolbox/VideoToolbox.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace dnx {
// Annex B in the capture callback, 4-byte length prefixes in VideoToolbox.
template<class F> static void eachNAL(const std::vector<uint8_t> &v, F fn) {
    size_t begin=0,zeros=0;
    for (size_t i=0;i<v.size();++i) {
        if (!v[i]) { ++zeros; continue; }
        if (v[i]==1 && zeros>=2) {
            if (begin && i-zeros>=begin+2) fn(v.data()+begin,i-zeros-begin);
            begin=i+1;
        }
        zeros=0;
    }
    if (begin && v.size()-zeros>=begin+2) fn(v.data()+begin,v.size()-zeros-begin);
}

// Never wait for the display or for a decoder on the RTMPS thread. On overload
// abandon this GOP and wait for the next independently decodable picture.
class Preview {
    struct Picture {
        std::vector<uint8_t> parameters, bytes;
        int64_t pts;
        unsigned generation;
    };
    std::mutex mutex;
    std::condition_variable ready;
    std::deque<Picture> queue;
    size_t bytes=0;
    bool closing=false, needKey=true, enabled=true, discardDecoder=false;
    unsigned generation=0, decoding=0;
    CVPixelBufferRef latest=nullptr;
    CMVideoFormatDescriptionRef format=nullptr;
    VTDecompressionSessionRef decoder=nullptr;
    std::vector<uint8_t> config;
    std::thread worker;

    static void decoded(void *ctx,void *,OSStatus status,VTDecodeInfoFlags,
                        CVImageBufferRef image,CMTime,CMTime) {
        auto &self=*static_cast<Preview*>(ctx);
        std::lock_guard lock(self.mutex);
        if (self.generation!=self.decoding || !self.enabled || self.closing) return;
        if (status) { self.failed=true; return; }
        if (!image) return;
        if (self.latest) CFRelease(self.latest);
        self.latest=CVPixelBufferRetain(image);
        self.failed=false;
        ++self.count;
    }
    void teardown() {
        if (decoder) {
            VTDecompressionSessionInvalidate(decoder);
            CFRelease(decoder);
            decoder=nullptr;
        }
        if (format) {CFRelease(format);format=nullptr;}
        config.clear();
    }
    bool configure(const std::vector<uint8_t> &headers) {
        teardown();
        const uint8_t *sets[3]={};
        size_t lengths[3]={};
        eachNAL(headers,[&](const uint8_t *p,size_t size){
            int i=((p[0]>>1)&63)-32;
            if (i>=0 && i<3) {sets[i]=p; lengths[i]=size;}
        });
        if (!sets[0] || !sets[1] || !sets[2]) return false;
        if (CMVideoFormatDescriptionCreateFromHEVCParameterSets(nullptr,3,sets,lengths,4,nullptr,&format)) return false;
        VTDecompressionOutputCallbackRecord cb{decoded,this};
        if (VTDecompressionSessionCreate(nullptr,format,nullptr,nullptr,&cb,&decoder)) return false;
        VTSessionSetProperty(decoder,kVTDecompressionPropertyKey_RealTime,kCFBooleanTrue);
        config=headers;
        return true;
    }
    bool decode(const Picture &pic) {
        if (decoding!=pic.generation) {
            teardown();
            decoding=pic.generation;
        }
        if (!pic.parameters.empty() && (!decoder || pic.parameters!=config) && !configure(pic.parameters)) return false;
        if (!decoder) return false;
        std::vector<uint8_t> buffer;
        buffer.reserve(pic.bytes.size()+64);
        eachNAL(pic.bytes,[&](const uint8_t *p,size_t size) {
            auto type=(p[0]>>1)&63;
            if (type>=32 && type<=35) return;
            for (int shift=24;shift>=0;shift-=8) buffer.push_back(uint8_t(size>>shift));
            buffer.insert(buffer.end(),p,p+size);
        });
        if (buffer.empty()) return false;
        size_t n=buffer.size();
        CMBlockBufferRef data=nullptr;
        if (CMBlockBufferCreateWithMemoryBlock(nullptr,nullptr,n,nullptr,nullptr,0,n,0,&data)) return false;
        CMSampleBufferRef sample=nullptr;
        CMSampleTimingInfo timing{kCMTimeInvalid,CMTimeMake(pic.pts,90000),kCMTimeInvalid};
        OSStatus rc=CMBlockBufferReplaceDataBytes(buffer.data(),data,0,n);
        if (!rc) rc=CMSampleBufferCreateReady(nullptr,data,format,1,1,&timing,1,&n,&sample);
        CFRelease(data);
        if (!rc) {
            rc=VTDecompressionSessionDecodeFrame(decoder,sample,0,nullptr,nullptr);
            CFRelease(sample);
        }
        return !rc;
    }
    void run() {
        for (;;) {
            std::unique_lock lock(mutex);
            ready.wait(lock,[&]{return closing || discardDecoder || !queue.empty();});
            if (closing) break;
            if (discardDecoder) {
                discardDecoder=false;
                lock.unlock();
                teardown();
                continue;
            }
            auto pic=std::move(queue.front());
            queue.pop_front();
            bytes-=pic.bytes.size();
            lock.unlock();
            try {
                if (decode(pic)) continue;
            } catch (...) {}
            teardown();
            lock.lock();
            if (pic.generation==generation) {
                failed=true;
                queue.clear(); bytes=0; needKey=true;
            }
        }
        teardown();
    }
    void resetLocked() {
        ++generation; queue.clear(); bytes=0; needKey=true;
        if (latest) {CFRelease(latest);latest=nullptr;}
    }
public:
    std::atomic<bool> failed{false};
    std::atomic<int64_t> count{0};
    Preview() {worker=std::thread([this]{run();});}
    ~Preview() {
        {std::lock_guard lock(mutex); closing=true; resetLocked();}
        ready.notify_one();
        worker.join();
    }
    void reset() {
        std::lock_guard lock(mutex);
        resetLocked();
        failed=false;
    }
    void setEnabled(bool on) {
        std::lock_guard lock(mutex);
        if (enabled==on) return;
        enabled=on;
        if (on) return; // resetLocked already armed the next keyframe.
        resetLocked();
        failed=false;
        // Only the worker owns the VT session. Never wait on it from the UI.
        discardDecoder=true;
        ready.notify_one();
    }
    void submit(const std::vector<uint8_t> &header,const std::vector<uint8_t> &data,
                int64_t pts,bool key) noexcept {
        std::lock_guard lock(mutex);
        if (!enabled) return;
        if (queue.size()>=12 || bytes+data.size()>12u*1024*1024) resetLocked();
        if (needKey && !key) return;
        try {
            queue.push_back({key ? header : std::vector<uint8_t>{}, data,pts,generation});
            bytes+=data.size();
            needKey=false;
            ready.notify_one();
        } catch (...) { resetLocked(); failed=true; }
    }
    CVPixelBufferRef take() {
        std::lock_guard lock(mutex);
        auto image=latest;
        latest=nullptr;
        return image;
    }
};
}
