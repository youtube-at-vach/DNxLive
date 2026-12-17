#pragma once
#include "DeckLinkAPI.h"
#include "SignalStatus.hpp"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace dnx {
template<class T> struct Owner {
    T *ptr = nullptr;
    Owner() = default;
    Owner(const Owner&) = delete;
    ~Owner() { if (ptr) ptr->Release(); }
    T* operator->() const { return ptr; }
    void **out() { return reinterpret_cast<void**>(&ptr); }
};

struct Mode {
    uint32_t id = 0;
    int width = 0, height = 0;
    int64_t duration = 0, scale = 0;
    std::string name;
};
inline const char *audioName(int64_t route) {
    switch (route) {
        case bmdAudioConnectionEmbedded: return "Embedded";
        case bmdAudioConnectionMicrophone: return "Microphone";
        case bmdAudioConnectionAESEBU: return "AES/EBU";
        case bmdAudioConnectionAnalogXLR: return "XLR";
        case bmdAudioConnectionAnalogRCA: return "RCA";
        case bmdAudioConnectionAnalog: return "Analog";
        default: return "External";
    }
}
struct Signal {
    uint32_t port=0,mode=0;
    bool locked=false;
    const char *name() const {
        return port==bmdVideoConnectionHDMI ? "HDMI" : port==bmdVideoConnectionSDI ? "SDI" : "Other";
    }
    bool compatible(uint32_t target) const {
        return locked && mode==target && (port==bmdVideoConnectionHDMI || port==bmdVideoConnectionSDI);
    }
};
struct Input {
    std::string name, port, audio;
    const char *accessProblem = nullptr;
    bool locked = false;
    uint32_t detected = 0;
    std::vector<Mode> modes;
};
// A full-duplex DNxIQ can capture SDI while OBS owns playback. A status
// snapshot is advisory: the driver still arbitrates EnableVideoInput.
inline const char *inputAccessProblem(HRESULT result, int64_t busy, uint32_t port, int64_t duplex) {
    if (result != S_OK)
        return "Could not check DNxIQ availability. Click Rescan.";
    if (busy & bmdDeviceCaptureBusy)
        return "DNxIQ input is in use. Stop capture in the other app.";
    if (busy & bmdDevicePlaybackBusy) {
        if (port != bmdVideoConnectionSDI)
            return "While DNxIQ output is active, select SDI input and click Rescan.";
        if (duplex != bmdDuplexFull)
            return "Full duplex unavailable. Stop playback and click Rescan.";
    }
    return nullptr;
}
struct Packet {
    bool video;
    int64_t time; // 90 kHz on both streams
    std::vector<uint8_t> bytes;
};
using Receiver = std::function<void(Packet&&)>;

class Callback final : public IDeckLinkEncoderInputCallback {
    std::atomic<ULONG> refs{1};
    Receiver receive;
    uint32_t mode;
    HRESULT copyPacket(IDeckLinkEncoderPacket *packet, bool video) noexcept {
        // The front panel can interrupt delivery briefly, even on the video
        // callback. Only the sustained loss of video ends a live session.
        if (!packet || packet->GetPacketType() != bmdPacketTypeStreamData) return S_OK;
        void *p = nullptr;
        long size = packet->GetSize();
        if (size <= 0 || packet->GetBytes(&p) != S_OK || !p) return S_OK;
        BMDTimeValue t = -1;
        if (packet->GetStreamTime(&t, 90000) != S_OK) t = -1;
        auto *b = static_cast<uint8_t*>(p);
        try { receive(Packet{video, t, {b, b + size}}); }
        catch (...) { failure = "Could not write to the capture buffer."; }
        return S_OK;
    }
public:
    std::atomic<const char*> failure{nullptr};
    std::atomic<bool> changed{false};
    Callback(Receiver fn, uint32_t m) : receive(std::move(fn)), mode(m) {}
    HRESULT QueryInterface(REFIID iid, LPVOID *out) override {
        if (!out) return E_INVALIDARG;
        const auto unknown = CFUUIDGetUUIDBytes(IUnknownUUID);
        *out = nullptr;
        if (memcmp(&iid, &unknown, sizeof(iid)) && memcmp(&iid, &IID_IDeckLinkEncoderInputCallback, sizeof(iid)))
            return E_NOINTERFACE;
        *out = static_cast<IDeckLinkEncoderInputCallback*>(this);
        AddRef();
        return S_OK;
    }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { auto left = --refs; if (!left) delete this; return left; }
    HRESULT VideoInputSignalChanged(BMDVideoInputFormatChangedEvents, IDeckLinkDisplayMode *m, BMDDetectedVideoInputFormatFlags) override {
        if (!m || m->GetDisplayMode()!=mode) changed=true;
        return S_OK;
    }
    HRESULT VideoPacketArrived(IDeckLinkEncoderVideoPacket *p) override { return copyPacket(p,true); }
    HRESULT AudioPacketArrived(IDeckLinkEncoderAudioPacket *p) override { return copyPacket(p,false); }
};

inline void require(bool ok, const char *msg) { if (!ok) throw std::runtime_error(msg); }

class Device {
    Owner<IDeckLink> dev;
    Owner<IDeckLinkEncoderInput> encoder;
    Owner<IDeckLinkEncoderConfiguration> settings;
    Owner<IDeckLinkStatus> status;
    Owner<IDeckLinkConfiguration> config;
    Owner<Callback> cb;
    bool video = false, audio = false, running = false;
    const char *accessProblem(uint32_t port) {
        int64_t busy=0, duplex=0;
        auto result=status->GetInt(bmdDeckLinkStatusBusy,&busy);
        if (result==S_OK && (busy & bmdDevicePlaybackBusy) && !(busy & bmdDeviceCaptureBusy)) {
            Owner<IDeckLinkProfileAttributes> attr;
            if (dev->QueryInterface(IID_IDeckLinkProfileAttributes,attr.out())!=S_OK ||
                attr->GetInt(BMDDeckLinkDuplex,&duplex)!=S_OK) duplex=0;
        }
        return inputAccessProblem(result,busy,port,duplex);
    }
    static std::string stringFrom(CFStringRef s) {
        char text[240]{};
        if (s) {
            CFStringGetCString(s, text, sizeof(text), kCFStringEncodingUTF8);
            CFRelease(s);
        }
        return text;
    }
public:
    Input info;
    Device() {
        Owner<IDeckLinkIterator> it;
        it.ptr = CreateDeckLinkIteratorInstance();
        require(it.ptr, "Check your Desktop Video driver installation.");
        while (it->Next(&dev.ptr) == S_OK) {
            CFStringRef model = nullptr;
            dev->GetModelName(&model);
            info.name = stringFrom(model);
            if (info.name.find("DNxIQ") != std::string::npos) break;
            dev.ptr->Release();
            dev.ptr = nullptr;
        }
        require(dev.ptr, "DNxIQ not found. Connect the device and click Rescan.");
        require(dev->QueryInterface(IID_IDeckLinkEncoderInput, encoder.out()) == S_OK &&
                encoder->QueryInterface(IID_IDeckLinkEncoderConfiguration, settings.out()) == S_OK,
                "Could not access the hardware encoder.");
        require(dev->QueryInterface(IID_IDeckLinkConfiguration, config.out()) == S_OK &&
                dev->QueryInterface(IID_IDeckLinkStatus, status.out()) == S_OK, "Could not read device status.");
        int64_t port = 0, a = 0, detected = 0;
        config->GetInt(bmdDeckLinkConfigVideoInputConnection, &port);
        config->GetInt(bmdDeckLinkConfigAudioInputConnection, &a);
        info.port = port == bmdVideoConnectionHDMI ? "HDMI" : port == bmdVideoConnectionSDI ? "SDI" : "Other";
        info.audio = audioName(a);
        status->GetFlag(bmdDeckLinkStatusVideoInputSignalLocked, &info.locked);
        status->GetInt(bmdDeckLinkStatusDetectedVideoInputMode, &detected);
        info.detected = static_cast<uint32_t>(detected);
        info.accessProblem = accessProblem(uint32_t(port));
        Owner<IDeckLinkDisplayModeIterator> modes;
        require(encoder->GetDisplayModeIterator(&modes.ptr) == S_OK, "Could not list video formats.");
        for (;;) {
            Owner<IDeckLinkDisplayMode> m;
            if (modes->Next(&m.ptr) != S_OK) break;
            Mode item;
            item.id = m->GetDisplayMode();
            item.width = int(m->GetWidth());
            item.height = int(m->GetHeight());
            if (item.width != 1280 && item.width != 1920 && item.width != 3840) continue;
            bool supported = false;
            if (encoder->DoesSupportVideoMode(static_cast<BMDVideoConnection>(port), item.id,
                bmdFormatH265, 0, bmdSupportedVideoModeDefault, &supported) != S_OK || !supported) continue;
            if (m->GetFrameRate(&item.duration, &item.scale) != S_OK || item.duration <= 0 || item.scale <= 0 ||
                item.scale > 60 * item.duration) continue;
            CFStringRef name = nullptr;
            m->GetName(&name);
            item.name = stringFrom(name);
            info.modes.push_back(item);
        }
    }
    void start(uint32_t id, int mbps, Receiver receive) {
        auto current=signal();
        // The device may have changed owners during connection or recovery.
        if (auto issue=accessProblem(current.port)) throw std::runtime_error(issue);
        bool supported=false;
        require(current.compatible(id) && encoder->DoesSupportVideoMode(current.port,id,bmdFormatH265,0,
            bmdSupportedVideoModeDefault,&supported)==S_OK && supported, "The signal or format changed. Click Rescan.");
        require(mbps >= 3 && mbps <= 50, "Invalid encoder settings.");
        require(settings->SetInt(bmdDeckLinkEncoderConfigPreferredBitDepth, 10) == S_OK, "Could not set DNxIQ to 10 bit.");
        require(settings->SetInt(bmdDeckLinkEncoderConfigFrameCodingMode, bmdVideoEncoderFrameCodingModeInter) == S_OK,
                "Could not set the encoder to inter-frame mode.");
        require(settings->SetInt(bmdDeckLinkEncoderConfigH265TargetBitrate, mbps * 1000000) == S_OK,
                "Could not set the target bitrate.");
        cb.ptr = new Callback(std::move(receive), id);
        require(encoder->SetCallback(cb.ptr) == S_OK, "Could not set up the capture callback.");
        const auto hr=encoder->EnableVideoInput(id, bmdFormatH265, bmdVideoInputEnableFormatDetection);
        video = hr == S_OK;
        require(hr != E_ACCESSDENIED, "Could not acquire DNxIQ input. Check for other capture apps.");
        require(video, "Could not start H.265 input. Check the format and device availability.");
        audio = encoder->EnableAudioInput(bmdAudioFormatPCM, bmdAudioSampleRate48kHz, bmdAudioSampleType16bitInteger, 2) == S_OK;
        require(audio, "Could not start stereo audio.");
        running = encoder->StartStreams() == S_OK;
        require(running, "Could not start DNxIQ capture.");
    }
    const char *audioSource() {
        int64_t route=0;
        if (config->GetInt(bmdDeckLinkConfigAudioInputConnection,&route) != S_OK) return nullptr;
        return audioName(route);
    }
    DNVideo videoInfo(bool locked, bool sdi) const {
        return videoStatus(status.ptr, locked, sdi);
    }
    void check() {
        if (cb.ptr) if (auto err = cb->failure.load()) throw std::runtime_error(err);
    }
    bool sourceChanged() {return cb.ptr && cb->changed.exchange(false);}
    Signal signal() {
        bool locked=false;
        int64_t detected=0,port=0;
        config->GetInt(bmdDeckLinkConfigVideoInputConnection,&port);
        status->GetFlag(bmdDeckLinkStatusVideoInputSignalLocked,&locked);
        status->GetInt(bmdDeckLinkStatusDetectedVideoInputMode,&detected);
        return {uint32_t(port),uint32_t(detected),locked};
    }
    void stop() {
        if (running) encoder->StopStreams();
        if (cb.ptr) encoder->SetCallback(nullptr);
        if (audio) encoder->DisableAudioInput();
        if (video) encoder->DisableVideoInput();
        running=audio=video=false;
        if (cb.ptr) { cb.ptr->Release(); cb.ptr=nullptr; }
    }
    ~Device() { stop(); }
};
}
