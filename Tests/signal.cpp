#include "Media.hpp"
#include <cassert>
#include <cstdio>
using namespace dnx;
struct Source {
    HRESULT result=S_OK;
    int64_t flags=bmdDetectedVideoInputYCbCr422|bmdDetectedVideoInput8BitDepth;
    int calls=0;
    HRESULT GetInt(BMDDeckLinkStatusID key,int64_t *n) {
        ++calls;
        switch(key) {
            case bmdDeckLinkStatusDetectedVideoInputFormatFlags: *n=flags;break;
            case bmdDeckLinkStatusDetectedVideoInputColorspace: *n=bmdColorspaceRec709;break;
            case bmdDeckLinkStatusDetectedVideoInputDynamicRange:*n=bmdDynamicRangeSDR;break;
            case bmdDeckLinkStatusDetectedSDILinkConfiguration:*n=bmdLinkConfigurationSingleLink;break;
            case bmdDeckLinkStatusDeviceTemperature:*n=41;break;
            default: return E_NOTIMPL;
        }
        return result;
    }
};
int main() {
    Source s;
    auto a=videoStatus(&s,true,true);
    assert(a.locked && a.depth==8 && !strcmp(a.color,"Rec.709") && !strcmp(a.range,"SDR"));
    assert(!strcmp(a.link,"Single Link") && !strcmp(a.sampling,"YCbCr 4:2:2") && a.temperatureValid && a.temperature==41);
    s.calls=0;
    s.flags=bmdDetectedVideoInputRGB444|bmdDetectedVideoInput10BitDepth;
    a=videoStatus(&s,true,false);
    assert(!a.link && !strcmp(a.sampling,"RGB 4:4:4") && a.depth==10 && s.calls==4);
    s.calls=0;
    a=videoStatus(&s,false,true);
    assert(!a.locked && !a.link && !a.sampling && !a.color && !a.depth && !a.range && s.calls==1);
    for (auto hr:{S_FALSE,E_NOTIMPL}) {
        s.result=hr;
        a=videoStatus(&s,true,true);
        assert(a.locked && !a.link && !a.depth && !a.sampling && !a.temperatureValid && !a.color && !a.range);
    }
    Stats stats;
    stats.observePeaks(32768,17);
    stats.observePeaks(5,16503);
    auto p=stats.takePeaks();
    assert(p.left==32768 && p.right==16503);
    assert(stats.takePeaks().left==0 && stats.takePeaks().right==0);
    puts("PASS: SDI 8-bit / HDMI RGB / loss / unsupported SDK read / PCM peak latch");
}
