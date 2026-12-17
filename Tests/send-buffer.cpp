// Deterministic backpressure tests. No device, socket or stream key.
#include "SendBuffer.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <future>
using namespace dnx;

static void burst() {
    SendStats stats;
    std::promise<void> blocked, release;
    auto resume=release.get_future();
    int received=0;
    // Eight seconds at 45 Mbps and 60 fps, held behind a blocked first write.
    // Reuse the source buffer to check that queued data remains independent.
    constexpr int bytes=93750, frames=480;
    SendBuffer tx(stats,[&](const uint8_t *data,int n){
        if (received==0) {blocked.set_value();resume.wait();}
        assert(n==bytes);
        const uint8_t expected=uint8_t(received++);
        assert(std::all_of(data,data+n,[&](uint8_t v){return v==expected;}));
        return true;
    });
    std::vector<uint8_t> data(bytes);
    for (int i=0;i<frames;++i) {
        std::fill(data.begin(),data.end(),uint8_t(i));
        assert(tx.push(data.data(),bytes));
        if (i==0) blocked.get_future().wait();
    }
    assert(stats.pending==bytes*frames && !stats.written && stats.waitSeconds()>0);
    release.set_value();
    tx.finish();
    assert(received==frames && stats.written==bytes*frames && !stats.pending && !stats.oldest);
    puts("PASS: 45 Mbps x 8 s / 480 ordered blocks / backlog fully drained");
}

static void limits(bool age) {
    SendStats stats;
    std::promise<void> blocked, release;
    auto resume=release.get_future();
    SendBuffer tx(stats,[&](const uint8_t *,int){
        blocked.set_value(); resume.wait(); return true;
    });
    uint8_t b=1;
    assert(tx.push(&b,1));
    blocked.get_future().wait();
    // Put the in-flight block exactly at the boundary without a 15 s sleep.
    if (age) stats.oldest=av_gettime_relative()-SendBuffer::maxAgeUs;
    else stats.pending=SendBuffer::maxBytes;
    assert(!tx.push(&b,1));
    release.set_value();
    try {tx.finish();assert(false);}
    catch (const std::runtime_error &e) {
        assert(std::string(e.what()).find(age ? "15 seconds":"96 MiB")!=std::string::npos);
    }
}
int main() {
    burst();
    limits(true);
    limits(false);
    SendStats stats;
    SendBuffer tx(stats,[](const uint8_t *,int){return false;});
    uint8_t b=0;
    assert(tx.push(&b,1));
    try {tx.finish();assert(false);}
    catch (const std::runtime_error &) {}
    assert(!stats.written && !tx.push(&b,1));
    puts("PASS: 15 s limit / 96 MiB limit / output failure propagation");
}
