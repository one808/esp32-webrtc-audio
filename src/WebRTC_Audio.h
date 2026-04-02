/*
 * WebRTC Audio Processing for ESP32
 * Unified API header - includes VAD, AEC, AGC, NS
 *
 * Usage:
 *   #include <WebRTC_Audio.h>
 *
 * All modules use 16kHz, 10ms frames (160 samples).
 * Fixed-point arithmetic throughout - optimized for ESP32.
 */

#ifndef WEBRTC_AUDIO_H
#define WEBRTC_AUDIO_H

#include "common/webrtc_common.h"
#include "webrtc_vad/webrtc_vad.h"
#include "webrtc_aec/webrtc_aecm.h"
#include "webrtc_agc/webrtc_agc.h"
#include "webrtc_ns/webrtc_ns.h"

#ifdef __cplusplus

/**
 * WebRTC Audio Pipeline
 *
 * Convenience C++ class that chains: AEC -> NS -> AGC -> VAD
 *
 * Typical usage:
 *   WebRtcAudioPipeline pipeline;
 *   pipeline.begin(16000);
 *
 *   // Each audio frame (10ms = 160 samples at 16kHz):
 *   pipeline.process(mic_data, ref_data, output);
 *   bool voice = pipeline.hasVoice();
 *
 *   pipeline.end();
 */
class WebRtcAudioPipeline {
public:
    WebRtcAudioPipeline();
    ~WebRtcAudioPipeline();

    /**
     * Initialize the full audio processing pipeline
     * @param sample_rate  Sample rate (only 16000 supported)
     * @return true on success
     */
    bool begin(int sample_rate = 16000);

    /**
     * Free all resources
     */
    void end();

    /**
     * Process one audio frame through the full pipeline
     *
     * Processing order:
     *   1. AEC: Remove echo from mic using reference signal
     *   2. NS:  Suppress background noise
     *   3. AGC: Normalize gain level
     *   4. VAD: Detect voice activity (on output)
     *
     * @param mic_in       Microphone input (160 samples)
     * @param ref_in       Far-end/reference signal (160 samples)
     * @param output       Processed output (160 samples)
     * @return true on success
     */
    bool process(const int16_t* mic_in,
                 const int16_t* ref_in,
                 int16_t* output);

    /**
     * Process without echo cancellation (NS + AGC + VAD only)
     * @param mic_in       Microphone input (160 samples)
     * @param output       Processed output (160 samples)
     * @return true on success
     */
    bool processNoAec(const int16_t* mic_in, int16_t* output);

    /**
     * Get voice activity result (call after process)
     * @return true if voice detected in last frame
     */
    bool hasVoice() const { return _voiceDetected; }

    /**
     * Get current signal level (RMS, after AGC)
     */
    int getSignalLevel() const;

    /* Individual module access */
    WebRtcAecmInst* getAec() { return _aec; }
    WebRtcNsInst*   getNs()  { return _ns; }
    WebRtcAgcInst*  getAgc() { return _agc; }
    WebRtcVadInst*  getVad() { return _vad; }

    /* Module configuration */
    void setAecMode(int mode);
    void setNsLevel(int level);    // NS_LEVEL_*
    void setAgcMode(int mode);     // AGC_MODE_*
    void setVadMode(int mode);     // VAD_MODE_*

private:
    WebRtcAecmInst* _aec;
    WebRtcNsInst*   _ns;
    WebRtcAgcInst*  _agc;
    WebRtcVadInst*  _vad;

    int  _sampleRate;
    bool _initialized;
    bool _voiceDetected;

    /* Intermediate buffers */
    int16_t _aecOut[WEBRTC_FRAME_SAMPLES];
    int16_t _nsOut[WEBRTC_FRAME_SAMPLES];
};

#endif /* __cplusplus */

#endif /* WEBRTC_AUDIO_H */
