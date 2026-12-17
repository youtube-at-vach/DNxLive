// Feed 60 synthetic pictures per second into the production HEVC/AAC muxer.
// This tests the rate change and the send path, not the image resolution.
#define DNX_TEST
#include "Media.hpp"
#include "Black.hpp"
#include <cassert>
#include <cstdio>
using namespace dnx;
using namespace std::chrono;

static std::vector<uint8_t> picture(int mbps) {
    auto data=black[3];
    // HEVC filler_data NAL. Preserve the black IDR bitstream.
    data.insert(data.end(),{0,0,0,1,76,1});
    data.resize(mbps*1000000/8/60-1,255);
    data.push_back(128);
    return data;
}

int main() {
    setbuf(stdout,nullptr);
    Stats stats;
    int64_t delivered=0;
    auto next=steady_clock::now();
    Media media(stats);
    media.open({0,128,128,1,60,"test"},35,nullptr,nullptr,[&](const uint8_t *,int n) {
        // Simulate a 35 Mbps sink. Unused bandwidth cannot be saved for later.
        next=std::max(next,steady_clock::now()-milliseconds(2))+nanoseconds(n*8000LL/35);
        std::this_thread::sleep_until(next);
        delivered+=n;
        return true;
    });
    for (int i=0;i<3;++i) media.push({true,0,black[i]});
    auto fast=picture(45), slow=picture(25);
    int64_t peakBytes=0;
    double peakWait=0;
    auto start=steady_clock::now();
    for (int i=0;i<15*60;++i) {
        std::this_thread::sleep_until(start+microseconds(1000000LL*i/60));
        auto pts=i*1500LL;
        media.push({true,pts,i<360?fast:slow});
        media.push({false,pts,std::vector<uint8_t>(3200,12)});
        auto age=stats.send.waitSeconds();
        auto bytes=stats.send.pending.load();
        peakBytes=std::max(peakBytes,bytes);
        peakWait=std::max(peakWait,age);
        if (i%60==59) printf("t=%2d s  input %d Mbps  wait %.2f s  queued %.2f MB\n",
                            (i+1)/60,i<360?45:25,age,bytes*1e-6);
    }
    assert(peakBytes>5000000 && peakWait>1 && stats.send.waitSeconds()<0.4);
    media.finish();
    assert(stats.frames==900 && stats.audio>640 && !stats.gaps);
    assert(!stats.send.pending && delivered==stats.send.written);
    printf("PASS: 60 fps / 45 to 25 Mbps on 35 Mbps sink / peak %.2f MB %.2f s / drained / %lld HEVC, %lld AAC, gaps %lld\n",
           peakBytes*1e-6,peakWait,stats.frames.load(),stats.audio.load(),stats.gaps.load());
}
