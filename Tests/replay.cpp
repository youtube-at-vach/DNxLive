// Input consists of little-endian int32 length (negative = PCM), int64 PTS in 90 kHz, payload.
#define DNX_TEST
#include "Media.hpp"
#include <iostream>
using namespace dnx;
int main(int argc, char**argv) try {
    Stats stats;
    Media media(stats);
    const char *url = argc>1 ? argv[1] : nullptr;
    if (url && strstr(url,"://") && strncmp(url,"rtmp://127.0.0.1:",17)) return 2;
    media.open({bmdModeHD1080p30,1920,1080,1,30,"1080p30"},10,nullptr,url);
    int32_t length;
    while (std::cin.read(reinterpret_cast<char*>(&length),4)) {
        require(length >= -2000000 && length<=32000000 && length,"length");
        Packet p{length>0,0,{}};
        p.bytes.resize(std::abs(length));
        std::cin.read(reinterpret_cast<char*>(&p.time),8);
        std::cin.read(reinterpret_cast<char*>(p.bytes.data()),p.bytes.size());
        require(std::cin.good(),"truncated");
        media.push(std::move(p));
    }
    media.finish();
    std::cout << stats.duration << " s / video " << stats.frames << " / AAC " << stats.audio
              << " / gaps " << stats.gaps << " samples / key " << stats.keyInterval << " s\n";
    return 0;
} catch (const std::exception &e) { std::cerr << e.what() << std::endl; return 1; }
