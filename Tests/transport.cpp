// Send the audio-switch fixture over a TLS link restricted to loopback.
#include "Media.hpp"
#include <iostream>
#include <fstream>
int main(int argc, char **argv) {
    if (argc!=4) return 2;
    auto url="rtmps://127.0.0.1:"+std::to_string(std::stoi(argv[1]))+"/live2/";
    dnx::Options opt;
    opt.set("rtmp_playpath","local-test");
    opt.set("rtmp_enhanced_codecs","hvc1");
    opt.set("tls_verify","1");
    opt.set("ca_file",argv[2]);
    AVIOContext *io=nullptr;
    int rc=avio_open2(&io,url.c_str(),AVIO_FLAG_WRITE,nullptr,&opt.dict);
    if (rc<0 || av_dict_count(opt.dict)!=0) {
        std::cerr<<"TLS connection failed or options not consumed: "<<rc<<"\n";
        return 1;
    }
    std::ifstream fixture(argv[3],std::ios::binary);
    if (!fixture) return 2;
    dnx::SendStats stats;
    dnx::SendBuffer sender(stats,[io](const uint8_t *data,int n) {
        avio_write(io,data,n);
        avio_flush(io);
        return !io->error;
    });
    auto start=av_gettime_relative();
    char bytes[65536];
    while (fixture.read(bytes,sizeof bytes) || fixture.gcount()) {
        if (!sender.push(reinterpret_cast<const uint8_t*>(bytes),int(fixture.gcount()))) return 3;
    }
    sender.finish();
    auto us=av_gettime_relative()-start;
    printf("Loopback, unpaced: %lld bytes / %.2f Mbps\n",stats.written.load(),stats.written*8./us);
    // Let the local TLS relay consume the last socket writes before teardown.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return avio_closep(&io)<0 ? 4:0;
}
