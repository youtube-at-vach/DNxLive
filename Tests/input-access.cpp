#include "Capture.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using dnx::inputAccessProblem;
    constexpr auto sdi = bmdVideoConnectionSDI, hdmi = bmdVideoConnectionHDMI;
    constexpr auto play = bmdDevicePlaybackBusy, capture = bmdDeviceCaptureBusy;
    for (auto port : {sdi, hdmi}) {
        assert(!inputAccessProblem(S_OK,0,port,0));
        assert(!inputAccessProblem(S_OK,bmdDeviceSerialPortBusy,port,0));
        assert(inputAccessProblem(S_OK,capture,port,bmdDuplexFull));
        assert(inputAccessProblem(S_OK,capture|play,port,bmdDuplexFull));
        assert(inputAccessProblem(E_FAIL,0,port,bmdDuplexFull));
        assert(inputAccessProblem(S_FALSE,play,port,bmdDuplexFull));
    }
    assert(!inputAccessProblem(S_OK,play,sdi,bmdDuplexFull));
    assert(inputAccessProblem(S_OK,play,hdmi,bmdDuplexFull));
    assert(inputAccessProblem(S_OK,play,0,bmdDuplexFull));
    for (auto duplex : {0u, unsigned(bmdDuplexHalf), unsigned(bmdDuplexSimplex), unsigned(bmdDuplexInactive)})
        assert(inputAccessProblem(S_OK,play,sdi,duplex));
    puts("PASS: full-duplex SDI playback, capture contention, unknown status, HDMI");
}
