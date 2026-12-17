#pragma once
#include "Capture.hpp"
#include "Preview.hpp"
#include "SendBuffer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <memory>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/time.h>
#include <libswresample/swresample.h>
}

namespace dnx {
struct Stats {
    SendStats send;
    std::atomic<bool> stop{false}, filling{false}, metering{true};
    std::atomic<const char*> audioSource{nullptr};
    std::atomic<int> recovering{0};
    std::atomic<const char*> port{nullptr};
    std::atomic<int64_t> frames{0}, audio{0}, bytes{0}, gaps{0};
    std::atomic<double> left{0}, right{0}, keyInterval{0}, duration{0};
    // One audio writer, one UI reader. The only concurrent modification by
    // the reader is an exchange to zero. Keep transients between UI ticks.
    std::atomic<int> peakL{0}, peakR{0};
    void observePeaks(int l, int r) {
        if (l>peakL.load(std::memory_order_relaxed)) peakL.store(l,std::memory_order_relaxed);
        if (r>peakR.load(std::memory_order_relaxed)) peakR.store(r,std::memory_order_relaxed);
    }
    DNPeaks takePeaks() {return {peakL.exchange(0),peakR.exchange(0)};}
};

struct Options {
    AVDictionary *dict = nullptr;
    ~Options() { av_dict_free(&dict); }
    void set(const char *k, const char *v) { require(av_dict_set(&dict,k,v,0) == 0, "Could not configure the output."); }
};
struct OutputPacket {
    AVPacket *p = av_packet_alloc();
    OutputPacket() { require(p, "Could not allocate a packet."); }
    ~OutputPacket() { av_packet_free(&p); }
};

// One hardware-encoded video stream. Only PCM goes through a software codec.
class Media {
    Stats &stats;
    Preview *preview;
    bool changedParameters=false;
    int64_t holdStart=0;
    std::vector<uint8_t> fresh;
    int freshMask=0;
    AVFormatContext *out = nullptr;
    AVStream *video = nullptr, *audio = nullptr;
    AVCodecContext *aac = nullptr;
    SwrContext *resampler = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVFrame *frame = nullptr;
    int64_t deadline = 0;
    AVIOContext *connection = nullptr;
    std::unique_ptr<SendBuffer> sender;
    std::atomic<bool> shuttingDown{false};
    bool started = false;
    int64_t origin = -1, inputSamples = 0, outputSamples = 0;
    int64_t pendingTime = -1, lastKey = -1;
    int64_t resumeAt = -1, videoOffset = 0;
    int64_t videoSamples = 0, audioOffset = 0;
    static constexpr int audioGrace = 7200; // 150 ms of 48 kHz PCM
    bool pendingKey = false;
    std::vector<uint8_t> params, pending, prefix;
    std::deque<Packet> earlyAudio;
    int sets = 0;
    static constexpr AVRational clock{1,90000};
    static constexpr AVRational pcmTime{1,48000};
    static constexpr AVRational aacTime{1,44100};

    static int interrupt(void *opaque) {
        auto &m = *static_cast<Media*>(opaque);
        return m.stats.stop || m.shuttingDown || av_gettime_relative() > m.deadline;
    }
    void timeout() { deadline = av_gettime_relative() + 8000000; }
    static int muxWrite(void *ctx,const uint8_t *data,int size) noexcept {
        auto *tx=static_cast<SendBuffer*>(ctx);
        if (tx && !tx->push(data,size)) return AVERROR(EIO);
        return size; // Local preview/test discards bytes in memory.
    }
    void attachOutput(SendBuffer::Write sink={}) {
        if (sink) sender=std::make_unique<SendBuffer>(stats.send,std::move(sink));
        auto *buffer=static_cast<uint8_t*>(av_malloc(65536));
        require(buffer,"Out of memory.");
        out->pb=avio_alloc_context(buffer,65536,1,sender.get(),nullptr,muxWrite,nullptr);
        if (!out->pb) {av_free(buffer);throw std::runtime_error("Could not prepare the output.");}
        out->flags|=AVFMT_FLAG_CUSTOM_IO;
    }
    void connect(const char *url,Options &opt) {
        AVIOInterruptCB interruptCB{interrupt,this};
        timeout();
        int rc=avio_open2(&connection,url,AVIO_FLAG_WRITE,&interruptCB,&opt.dict);
        require(rc>=0 && !av_dict_get(opt.dict,"rtmp_enhanced_codecs",nullptr,0) &&
                !av_dict_get(opt.dict,"tls_verify",nullptr,0),
                "Connection failed. Check the network, stream key and stream settings.");
        // Only the writer touches the socket and its deadline until it joins.
        // Continued input must never extend a stalled write's timeout.
        attachOutput([this](const uint8_t *data,int size) {
            if (stats.stop || shuttingDown) return false;
            timeout();
            avio_write(connection,data,size);
            avio_flush(connection);
            return !connection->error;
        });
    }
    void checkOutput(int rc,const char *message) {
        checkSender();
        require(rc>=0 && !out->pb->error,message);
    }
    void makeAudio() {
        auto codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        require(codec && (aac = avcodec_alloc_context3(codec)), "Could not initialize AAC.");
        aac->sample_rate = 44100;
        aac->bit_rate = 128000;
        aac->time_base = aacTime;
        aac->sample_fmt = AV_SAMPLE_FMT_FLTP;
        aac->ch_layout = AV_CHANNEL_LAYOUT_STEREO;
        aac->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        require(avcodec_open2(aac,codec,nullptr) >= 0 &&
            avcodec_parameters_from_context(audio->codecpar, aac) >= 0, "Could not configure AAC.");
        audio->time_base = aacTime;
        AVChannelLayout layout = AV_CHANNEL_LAYOUT_STEREO;
        require(swr_alloc_set_opts2(&resampler,&layout,aac->sample_fmt,44100,
            &layout,AV_SAMPLE_FMT_S16,48000,0,nullptr) >= 0 && swr_init(resampler) >= 0, "Could not initialize the audio converter.");
        frame = av_frame_alloc();
        fifo = av_audio_fifo_alloc(aac->sample_fmt,2,aac->frame_size);
        require(frame && fifo,"Could not allocate the audio buffer.");
        frame->nb_samples = aac->frame_size;
        frame->format = aac->sample_fmt;
        frame->sample_rate = aac->sample_rate;
        frame->ch_layout = layout;
        require(av_frame_get_buffer(frame,0) >= 0, "Insufficient memory for audio.");
    }
    void write(AVPacket *p, AVStream *st, AVRational timebase) {
        p->stream_index = st->index;
        av_packet_rescale_ts(p,timebase,st->time_base);
        checkOutput(av_interleaved_write_frame(out,p),"Could not multiplex video and audio.");
    }
    void encode(AVFrame *data) {
        require(avcodec_send_frame(aac,data) >= 0, "AAC encoding failed.");
        OutputPacket packet;
        for (;;) {
            int rc = avcodec_receive_packet(aac,packet.p);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) break;
            require(rc >= 0, "Could not retrieve an AAC packet.");
            if (packet.p->pts >= 0) {
                write(packet.p,audio,aacTime);
                stats.audio++;
            }
            av_packet_unref(packet.p);
        }
    }
    void resample(const uint8_t *pcm, int count) {
        float l[4096],r[4096];
        uint8_t *planes[] = {reinterpret_cast<uint8_t*>(l),reinterpret_cast<uint8_t*>(r)};
        int n = swr_convert(resampler,planes,4096,pcm ? &pcm : nullptr,count);
        require(n >= 0 && av_audio_fifo_write(fifo,reinterpret_cast<void**>(planes),n) == n, "Audio conversion failed.");
        inputSamples += count;
        while (av_audio_fifo_size(fifo) >= aac->frame_size) {
            require(av_frame_make_writable(frame) >= 0 &&
                av_audio_fifo_read(fifo,reinterpret_cast<void**>(frame->data),aac->frame_size) == aac->frame_size, "Could not read audio.");
            frame->pts = outputSamples;
            outputSamples += aac->frame_size;
            encode(frame);
        }
    }
    void fillUntil(int64_t target) {
        static const uint8_t silence[4096*4]{};
        while (inputSamples < target) {
            int step = int(std::min<int64_t>(target-inputSamples,4096));
            resample(silence,step);
            stats.gaps += step;
        }
    }
    // The video clock keeps the AAC encoder running during an input switch.
    // Leave room for the usual skew between audio and video callbacks.
    void advanceAudio(int64_t videoTime) {
        videoSamples = av_rescale_q(videoTime-origin,clock,pcmTime);
        if (videoSamples - inputSamples <= audioGrace) return;
        stats.filling = true;
        stats.left = 0;
        stats.right = 0;
        fillUntil(videoSamples-audioGrace);
    }
    void addAudio(const Packet &p) {
        if (p.bytes.empty() || p.bytes.size()%4 != 0 || p.bytes.size()>48000*4) return;
        if (inputSamples > videoSamples+24000) return; // video stalled
        int64_t target=inputSamples;
        if (p.time>=0) {
            int64_t source=av_rescale_q(p.time-origin,clock,pcmTime);
            target=source+audioOffset;
            // A new audio source can start a new timestamp epoch. Never inject
            // an unbounded gap or discard seconds of mic samples after a reset.
            if (target < videoSamples-24000 || target > videoSamples+24000) {
                target=std::max(inputSamples,videoSamples);
                audioOffset=target-source;
            }
        }
        int64_t diff=target-inputSamples;
        if (std::abs(diff)<=2) diff=0;
        if (diff>0) fillUntil(target);
        int count = int(p.bytes.size()/4);
        int offset = int(std::max<int64_t>(-diff,0));
        if (offset >= count) return;
        stats.filling = false;
        if (stats.metering) {
            int peakL=0,peakR=0;
            for (int j=offset;j<count;++j) {
                int16_t pair[2];
                memcpy(pair,p.bytes.data()+4*j,4);
                peakL = std::max(peakL,std::abs(int(pair[0])));
                peakR = std::max(peakR,std::abs(int(pair[1])));
            }
            stats.observePeaks(peakL,peakR);
            stats.left = std::max(peakL/32768.0,stats.left.load()*0.88);
            stats.right = std::max(peakR/32768.0,stats.right.load()*0.88);
        }
        while (offset<count) {
            int step = std::min(count-offset,4096);
            resample(p.bytes.data()+offset*4,step);
            offset += step;
        }
    }
    void header(int64_t time) {
        require(sets == 7,"Incomplete H.265 parameter sets (VPS, SPS, PPS).");
        AVCodecParameters *c = video->codecpar;
        c->extradata = static_cast<uint8_t*>(av_mallocz(params.size()+AV_INPUT_BUFFER_PADDING_SIZE));
        require(c->extradata,"Could not initialize video.");
        c->extradata_size = int(params.size());
        memcpy(c->extradata,params.data(),params.size());
        Options opt;
        opt.set("flvflags","no_duration_filesize+no_sequence_end");
        checkOutput(avformat_write_header(out,&opt.dict),"Could not write the stream header.");
        started = true;
        origin = time;
        for (auto &p: earlyAudio) addAudio(p);
        earlyAudio.clear();
    }
    void flushVideo() {
        if (pending.empty()) return;
        OutputPacket pkt;
        require(av_new_packet(pkt.p,int(pending.size())) == 0, "Insufficient memory for video.");
        memcpy(pkt.p->data,pending.data(),pending.size());
        pkt.p->pts = pkt.p->dts = pendingTime - origin;
        pkt.p->duration = av_rescale_q(1,av_inv_q(video->avg_frame_rate),clock);
        if (pendingKey) {
            pkt.p->flags |= AV_PKT_FLAG_KEY;
            if (lastKey >= 0) stats.keyInterval = (pendingTime-lastKey)/90000.0;
            lastKey = pendingTime;
        }
        require(lastKey >= 0 && pendingTime-lastKey <= 360000, "Keyframes are more than 4 seconds apart.");
        if (changedParameters && pendingKey) {
            auto *data=av_packet_new_side_data(pkt.p,AV_PKT_DATA_NEW_EXTRADATA,params.size());
            require(data,"Could not reconfigure video.");
            memcpy(data,params.data(),params.size());
            changedParameters=false;
        }
        if (preview) preview->submit(params,pending,pkt.p->pts,pendingKey);
        advanceAudio(pendingTime);
        write(pkt.p,video,clock);
        stats.bytes += pending.size();
        stats.frames++;
        stats.duration = (pendingTime-origin)/90000.0 + av_q2d(av_inv_q(video->avg_frame_rate));
        pending.clear();
        pendingKey = false;
    }
    void videoNAL(const Packet &p) {
        const auto &b = p.bytes;
        size_t i = 0;
        while (i < b.size() && b[i] == 0) ++i;
        require(i>=2 && i+3<=b.size() && b[i]==1,"Invalid H.265 NAL unit.");
        int type = (b[i+1] >> 1) & 63;
        if (type >= 32 && type <= 34 && !started) {
            if (!(sets & (1 << (type-32)))) params.insert(params.end(),b.begin(),b.end());
            sets |= 1 << (type-32);
            return;
        }
        if (type>=32) {
            if (type>=32 && type<=34 && resumeAt>=0) {
                int bit=1<<(type-32);
                if (!(freshMask & bit)) fresh.insert(fresh.end(),b.begin(),b.end());
                freshMask|=bit;
                return;
            }
            if (type==40 && !pending.empty()) pending.insert(pending.end(),b.begin(),b.end());
            else if (type==39 || (type>=32 && type<=34)) prefix.insert(prefix.end(),b.begin(),b.end());
            require(prefix.size() < (1u<<22), "Too much video metadata.");
            return;
        }
        // first_slice_segment_in_pic_flag separates pictures even if the
        // DNxIQ repeats a time stamp during a routing change.
        if (i+3>=b.size()) return;
        bool first=(b[i+3] & 0x80)!=0;
        bool key=type>=16 && type<=21;
        int64_t raw=std::max<int64_t>(0,p.time);
        if (!started) {
            if (!key || !first) { prefix.clear(); return; }
            header(raw);
        }
        if (resumeAt>=0) {
            if (!key || !first) return;
            if (freshMask==7 && fresh!=params) {
                params=fresh;
                changedParameters=true;
            }
            origin=raw-resumeAt;
            videoSamples=av_rescale_q(resumeAt,clock,pcmTime);
            resumeAt=-1;
            audioOffset=videoOffset=0;
            for (auto &a:earlyAudio) addAudio(a);
            earlyAudio.clear();
        }
        if (first) {
            auto period=av_inv_q(video->avg_frame_rate);
            int64_t time=raw+videoOffset;
            if (pendingTime>=0) {
                int64_t n=stats.frames.load();
                int64_t step=av_rescale_q(n+1,period,clock)-av_rescale_q(n,period,clock);
                if (time<=pendingTime || time-pendingTime>360000 || p.time<0) {
                    time=pendingTime+step;
                    videoOffset=time-raw;
                }
                flushVideo();
            }
            pendingTime=time;
        } else if (pending.empty()) return;
        pendingKey |= key;
        pending.insert(pending.end(),prefix.begin(),prefix.end());
        prefix.clear();
        pending.insert(pending.end(),b.begin(),b.end());
        require(pending.size() <= (32u<<20),"Video frame too large.");
    }
public:
    explicit Media(Stats &s, Preview *display=nullptr) : stats(s), preview(display) {}
    Media(const Media&) = delete;
    void checkSender() const {if (sender) sender->check();}
    ~Media() {
        shuttingDown=true;
        sender.reset();
        if (connection) {
            shuttingDown=false;
            timeout();
            avio_closep(&connection);
        }
        if (out) {
            if (out->pb) {
                av_freep(&out->pb->buffer);
                avio_context_free(&out->pb);
            }
            avformat_free_context(out);
        }
        swr_free(&resampler);
        av_audio_fifo_free(fifo);
        av_frame_free(&frame);
        avcodec_free_context(&aac);
    }
    void open(const Mode &mode, int mbps, const char *key
#ifdef DNX_TEST
              , const char *testURL=nullptr,SendBuffer::Write localSink={}
#endif
    ) {
        av_log_set_level(AV_LOG_QUIET);
        require(avformat_alloc_output_context2(&out,nullptr,"flv",nullptr) >= 0 && out, "Could not prepare FLV output.");
        out->flags |= AVFMT_FLAG_FLUSH_PACKETS;
        out->max_interleave_delta=300000;
        video = avformat_new_stream(out,nullptr);
        audio = avformat_new_stream(out,nullptr);
        require(video && audio,"Could not prepare the output.");
        video->time_base = clock;
        video->avg_frame_rate = {int(mode.scale),int(mode.duration)};
        auto *c = video->codecpar;
        c->codec_type = AVMEDIA_TYPE_VIDEO;
        c->codec_id = AV_CODEC_ID_HEVC;
        c->width = mode.width;
        c->height = mode.height;
        c->bit_rate = mbps * 1000000;
        makeAudio();
#ifdef DNX_TEST
        if (localSink) {
            require(!key && !testURL,"Conflicting test outputs.");
            attachOutput(std::move(localSink));
            return;
        }
        if (testURL) {
            require(!key, "Test and stream are mutually exclusive");
            Options test;
            if (strncmp(testURL,"rtmp://127.0.0.1:",17)==0) test.set("rtmp_enhanced_codecs","hvc1");
            connect(testURL,test);
            return;
        }
#endif
        if (!key) {
            attachOutput();
            return;
        }
        const size_t length = strlen(key);
        require(length>=8 && length<=200 && strspn(key,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")==length,
                "Enter only your YouTube stream key.");
        Options opt;
        opt.set("rtmp_playpath",key);
        opt.set("rtmp_enhanced_codecs","hvc1");
        opt.set("tls_verify","1");
        connect("rtmps://a.rtmps.youtube.com:443/live2/",opt);
    }
    void restartInput() {
        prefix.clear();
        earlyAudio.clear();
        fresh.clear(); freshMask=0;
        if (resumeAt<0) flushVideo();
        if (preview) preview->reset();
        if (!started) {params.clear(); sets=0; return;}
        if (resumeAt>=0) return;
        int64_t next=pendingTime-origin+av_rescale_q(1,av_inv_q(video->avg_frame_rate),clock);
        resumeAt=std::max(next,av_rescale_q(inputSamples,pcmTime,clock));
        holdStart=av_rescale_q(resumeAt,clock,pcmTime);
        lastKey=pendingTime=-1;
    }
    // Silence advances the existing AAC track even while the input is unlocked.
    // Do not replay a previous camera shot or write a second FLV header.
    void hold(int64_t elapsedUs) {
        if (!started || resumeAt<0) return;
        stats.filling=true;
        stats.left=stats.right=0;
        fillUntil(holdStart+av_rescale(elapsedUs,48000,1000000));
        resumeAt=std::max(resumeAt,av_rescale_q(inputSamples,pcmTime,clock));
        stats.duration=resumeAt/90000.0;
    }
    void push(Packet &&p) {
        if (p.video) videoNAL(p);
        else if (started && resumeAt<0) addAudio(p);
        else if (earlyAudio.size()<180) earlyAudio.emplace_back(std::move(p));
    }
    void finish() {
        require(started && stats.frames>0,"No video received.");
        flushVideo();
        if (stats.filling) fillUntil(videoSamples);
        resample(nullptr,0);
        encode(nullptr);
        checkOutput(av_write_trailer(out),"Could not finalize the output.");
        if (sender) sender->finish();
    }
};
}
