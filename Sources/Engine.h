#pragma once
#include <stdint.h>
#include <CoreVideo/CoreVideo.h>
#ifdef __cplusplus
extern "C" {
#endif
// Source metadata only. Missing strings are null. Zero depth and temperature
// valid == 0 indicate unavailable readings, never assumed encoder defaults.
typedef struct {
    int32_t locked, depth, temperature, temperatureValid;
    const char *sampling, *color, *range, *link;
} DNVideo;
typedef struct {
    int32_t left, right;
} DNPeaks;
typedef struct {
    const char *device, *port, *audio, *format, *problem;
    uint32_t mode;
    int32_t recommended;
    DNVideo video;
} DNInput;

typedef struct {
    int32_t state; // 0 connecting, 1 capturing, 2 complete, 3 failed
    int64_t frames, audioPackets, bytes, gaps;
    double left, right, keyInterval, duration;
    const char *problem, *audioSource;
    int32_t filling, recovering; // 1 waiting, 2 format mismatch, 3 restarting
    const char *port;
    int32_t previewError;
    int64_t previewFrames;
    int64_t sentBytes, pendingBytes;
    double sendWait;
    DNVideo video;
    int32_t interruptions;
} DNMeters;
typedef struct DNSession DNSession;
DNInput dn_input(void);
// A null key always stays offline. continuous=0 ends the test after 10 seconds.
DNSession *dn_create(uint32_t mode, int32_t rate, int32_t continuous, const char *key);
// Local display only. Capture, routing and the outgoing media clock keep running.
void dn_set_monitoring(DNSession *, int32_t video, int32_t meters);
CVPixelBufferRef dn_copy_preview(DNSession *) CF_RETURNS_RETAINED;
void dn_start(DNSession *);
DNMeters dn_meters(DNSession *);
// Peak PCM magnitudes since the previous call. One reader, on the UI timer.
DNPeaks dn_take_peaks(DNSession *);
int64_t dn_buffer_capacity(void);
double dn_buffer_seconds(void);
void dn_stop(DNSession *);
void dn_release(DNSession *);
#ifdef __cplusplus
}
#endif
