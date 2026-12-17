#pragma once
#include "Capture.hpp"

namespace dnx {
// Never mix pictures from other resolutions or frame rates into a live
// sequence. A different input may need time to lock after a panel change.
class Routing {
    const uint32_t required;
    uint32_t port;
    int64_t stableSince=-1, waitingSince=-1;
public:
    enum Action {pass, pause, wait, restart, expired};
    Routing(uint32_t id,uint32_t initial):required(id),port(initial){}
    bool waiting() const { return waitingSince>=0; }
    int64_t elapsed(int64_t now) const { return waiting()?now-waitingSince:0; }
    Action update(Signal s,int64_t now,bool interrupted) {
        bool ok=s.compatible(required);
        if (!waiting()) {
            if (s.port==port && ok && !interrupted) return pass;
            port=s.port;
            waitingSince=now;
            stableSince=ok ? now:-1;
            return pause;
        }
        if (elapsed(now)>=20000000) return expired;
        if (!ok || port!=s.port) stableSince=-1;
        port=s.port;
        if (ok && stableSince<0) stableSince=now;
        return stableSince>=0 && now-stableSince>=250000 ? restart:wait;
    }
    void resumed() { waitingSince=stableSince=-1; }
    void retry() { stableSince=-1; }
};
}
