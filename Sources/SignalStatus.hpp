#pragma once
#include "Engine.h"
#include "DeckLinkAPI.h"

namespace dnx {
// Status reads are optional. In particular, SDR is encoded as zero and
// must not be inferred from an unimplemented GetInt or S_FALSE.
template<class Status> DNVideo videoStatus(Status *status, bool locked, bool sdi) {
    DNVideo v{};
    v.locked=locked;
    auto read=[&](BMDDeckLinkStatusID key) -> int64_t {
        int64_t n=0;
        return status && status->GetInt(key,&n)==S_OK ? n : -1;
    };
    auto temp=read(bmdDeckLinkStatusDeviceTemperature);
    if (temp>=0 && temp<=INT32_MAX) {v.temperature=int32_t(temp); v.temperatureValid=1;}
    if (!locked) return v;
    auto flags=read(bmdDeckLinkStatusDetectedVideoInputFormatFlags);
    if (flags>=0) {
        switch (flags & (bmdDetectedVideoInputYCbCr422|bmdDetectedVideoInputRGB444)) {
            case bmdDetectedVideoInputYCbCr422: v.sampling="YCbCr 4:2:2"; break;
            case bmdDetectedVideoInputRGB444: v.sampling="RGB 4:4:4"; break;
        }
        switch (flags & (bmdDetectedVideoInput8BitDepth|bmdDetectedVideoInput10BitDepth|bmdDetectedVideoInput12BitDepth)) {
            case bmdDetectedVideoInput8BitDepth: v.depth=8; break;
            case bmdDetectedVideoInput10BitDepth: v.depth=10; break;
            case bmdDetectedVideoInput12BitDepth: v.depth=12; break;
        }
    }
    switch (read(bmdDeckLinkStatusDetectedVideoInputColorspace)) {
        case bmdColorspaceRec601: v.color="Rec.601"; break;
        case bmdColorspaceRec709: v.color="Rec.709"; break;
        case bmdColorspaceRec2020: v.color="Rec.2020"; break;
    }
    switch (read(bmdDeckLinkStatusDetectedVideoInputDynamicRange)) {
        case bmdDynamicRangeSDR: v.range="SDR"; break;
        case bmdDynamicRangeHDRStaticPQ: v.range="HDR PQ"; break;
        case bmdDynamicRangeHDRStaticHLG: v.range="HDR HLG"; break;
    }
    if (sdi) switch (read(bmdDeckLinkStatusDetectedSDILinkConfiguration)) {
        case bmdLinkConfigurationSingleLink: v.link="Single Link"; break;
        case bmdLinkConfigurationDualLink: v.link="Dual Link"; break;
        case bmdLinkConfigurationQuadLink: v.link="Quad Link"; break;
    }
    return v;
}
}
