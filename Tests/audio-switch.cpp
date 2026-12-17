// Replay DNxIQ timing without a camera, microphone, network or stream key.
#define DNX_TEST
#include "Media.hpp"
#include "Routing.hpp"
#include <cassert>
#include <cstdio>
using namespace dnx;

#include "Black.hpp"

struct Interruption final : IDeckLinkEncoderVideoPacket {
    HRESULT QueryInterface(REFIID, LPVOID *) override {return E_NOINTERFACE;}
    ULONG AddRef() override {return 1;}
    ULONG Release() override {return 1;}
    BMDPacketType GetPacketType() override {return bmdPacketTypeStreamInterruptedMarker;}
    HRESULT GetBytes(void**) override {return E_FAIL;}
    long GetSize() override {return 0;}
    HRESULT GetStreamTime(BMDTimeValue*,BMDTimeScale) override {return E_FAIL;}
    BMDPixelFormat GetPixelFormat() override {return bmdFormatH265;}
    HRESULT GetHardwareReferenceTimestamp(BMDTimeScale,BMDTimeValue*,BMDTimeValue*) override {return E_FAIL;}
    HRESULT GetTimecode(BMDTimecodeFormat,IDeckLinkTimecode**) override {return E_FAIL;}
};
int main(int argc,char**argv) {
    const auto hd=bmdModeHD1080p30;
    Signal hdmi{bmdVideoConnectionHDMI,hd,true},sdi{bmdVideoConnectionSDI,hd,true};
    Signal loss{bmdVideoConnectionSDI,bmdModeUnknown,false};
    Signal other{bmdVideoConnectionSDI,bmdModeHD1080p5994,true};
    Routing route(hd,hdmi.port);
    assert(route.update(hdmi,0,false)==Routing::pass);
    assert(route.update(sdi,100000,false)==Routing::pause);
    assert(route.update(sdi,300000,false)==Routing::wait);
    assert(route.update(sdi,400000,false)==Routing::restart);
    route.resumed();
    assert(route.update(loss,500000,false)==Routing::pause);
    assert(route.update(other,6000000,false)==Routing::wait);
    assert(route.update(hdmi,6100000,false)==Routing::wait);
    assert(route.update(hdmi,6500000,false)==Routing::restart);
    route.resumed();
    assert(route.update(other,7000000,true)==Routing::pause);
    assert(route.update(other,27000000,false)==Routing::expired);
    Stats stats;
    assert(!strcmp(audioName(bmdAudioConnectionMicrophone),"Microphone"));
    Interruption marker;
    Callback cb([](Packet&&){assert(false);},bmdModeHD1080p30);
    cb.VideoPacketArrived(&marker);
    cb.AudioPacketArrived(nullptr);
    assert(!cb.failure.load());

    Preview preview;
    Media mux(stats,&preview);
    auto checkPreview=[&]{
        CVPixelBufferRef buffer=nullptr;
        for(int n=0;n<100 && !buffer;++n) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            buffer=preview.take();
        }
        assert(buffer && CVPixelBufferGetWidth(buffer)==128 && CVPixelBufferGetHeight(buffer)==128);
        CFRelease(buffer);
    };
    const char *path=argc==2 ? argv[1]:nullptr;
    if (path && strstr(path,":")) return 2;
    mux.open({0,128,128,1,30,"test"},10,nullptr,path);
    auto parameters=[&]{for(int i=0;i<3;++i)mux.push({true,0,black[i]});};
    auto video=[&](int tick){mux.push({true,tick*3000LL,black[3]});};
    auto sound=[&](int tick){mux.push({false,tick*3000LL,std::vector<uint8_t>(6400,12)});};
    parameters();
    // Both switches produced a marker followed by a 3-frame gap.
    int64_t pausedAt=0;
    for (int t=0;t<120;++t) {
        if (t==15) {
            checkPreview();
            preview.setEnabled(false);
            pausedAt=preview.count;
            stats.metering=false;
            stats.left=stats.right=0;
        }
        if ((t>=17 && t<20) || (t>=90 && t<93)) continue;
        video(t);
        sound(t);
    }
    assert(stats.gaps==9600 && stats.frames==113);
    assert(stats.audio>100 && stats.left==0 && stats.right==0);
    assert(!preview.take() && preview.count==pausedAt);
    stats.metering=true;
    auto before=stats.audio.load();
    // More than the old 4 s audio timeout, followed by a mic clock reset.
    for(int t=120;t<285;++t) video(t);
    assert(stats.filling && stats.audio>before+210 && stats.left==0);
    for(int t=285;t<330;++t) {
        video(t);
        sound(t-285);
    }
    assert(!stats.filling && stats.left>0 && stats.right>0);
    assert(stats.frames==323 && stats.gaps>=9600+160*1600);
    // The hardware repeats PTS zero on some restarts. Keep video pictures
    // separate and continue on the same muxer after rearming the encoder.
    for(int i=0;i<30;++i) { video(0); sound(45+i); }
    mux.restartInput();
    parameters();
    for(int t=0;t<60;++t){
        if (t==30) {
            // Neither an input restart nor fresh parameter sets may undo pause.
            assert(!preview.take() && preview.count==pausedAt && !preview.failed);
            assert(stats.left>0 && stats.right>0);
            preview.setEnabled(true);
            // A non-key picture must not be sent to a fresh decoder.
            preview.submit({},black[3],0,false);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            assert(!preview.failed && !preview.take());
        }
        video(t); sound(t);
    }
    checkPreview();
    assert(preview.count>pausedAt);
    puts("PASS: preview and meters off, audio and video continue, resume at keyframe");
    mux.restartInput();
    assert(!preview.take());
    assert(stats.frames==414 && std::abs(stats.duration-14)<0.002);
    auto preSwitch=stats.audio.load();
    for(int i=1;i<=54;++i) mux.hold(i*100000);
    assert(stats.audio>preSwitch+225 && stats.frames==414 && stats.filling);
    parameters();
    for(int t=0;t<30;++t){video(t); sound(t);}
    mux.finish();
    checkPreview();
    assert(stats.frames==444 && !stats.filling);
    assert(std::abs(stats.duration-20.4)<0.002);
    printf("PASS: HDMI / SDI wait / 5.4 s silence / resume, %lld video %lld audio\n",
           stats.frames.load(),stats.audio.load());
    puts("PASS: video interrupt marker / 2 routing changes / 5.5 s audio loss / clock reset / capture restart");
}
