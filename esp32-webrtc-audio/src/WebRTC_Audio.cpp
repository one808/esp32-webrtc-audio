/*
 * WebRTC Audio Pipeline Implementation
 */

#include "WebRTC_Audio.h"

WebRtcAudioPipeline::WebRtcAudioPipeline()
    : _aec(nullptr)
    , _ns(nullptr)
    , _agc(nullptr)
    , _vad(nullptr)
    , _sampleRate(16000)
    , _initialized(false)
    , _voiceDetected(false)
{
    memset(_aecOut, 0, sizeof(_aecOut));
    memset(_nsOut, 0, sizeof(_nsOut));
}

WebRtcAudioPipeline::~WebRtcAudioPipeline() {
    end();
}

bool WebRtcAudioPipeline::begin(int sample_rate) {
    if (_initialized) end();
    if (sample_rate != 16000) return false;  /* Only 16kHz supported for now */

    _sampleRate = sample_rate;

    /* Create modules */
    _aec = WebRtcAecm_Create();
    _ns  = WebRtcNs_Create();
    _agc = WebRtcAgc_Create();
    _vad = WebRtcVad_Create();

    if (!_aec || !_ns || !_agc || !_vad) {
        end();
        return false;
    }

    /* Initialize */
    if (WebRtcAecm_Init(_aec, sample_rate) != AECM_OK) { end(); return false; }
    if (WebRtcNs_Init(_ns, sample_rate) != NS_OK) { end(); return false; }
    if (WebRtcAgc_Init(_agc, 0, 255, AGC_MODE_ADAPTIVE, sample_rate) != AGC_OK) { end(); return false; }
    if (WebRtcVad_Init(_vad) != VAD_OK) { end(); return false; }

    /* Set default modes */
    WebRtcAecm_SetMode(_aec, AECM_MODE_NORMAL);
    WebRtcNs_set_policy(_ns, NS_LEVEL_MODERATE);
    WebRtcVad_set_mode(_vad, VAD_MODE_NORMAL);

    _initialized = true;
    return true;
}

void WebRtcAudioPipeline::end() {
    if (_aec) { WebRtcAecm_Free(_aec); _aec = nullptr; }
    if (_ns)  { WebRtcNs_Free(_ns);    _ns  = nullptr; }
    if (_agc) { WebRtcAgc_Free(_agc);  _agc = nullptr; }
    if (_vad) { WebRtcVad_Free(_vad);  _vad = nullptr; }
    _initialized = false;
}

bool WebRtcAudioPipeline::process(const int16_t* mic_in,
                                   const int16_t* ref_in,
                                   int16_t* output) {
    if (!_initialized || !mic_in || !ref_in || !output) return false;

    int frame_len = WEBRTC_FRAME_SAMPLES;

    /* Step 1: AEC - Echo cancellation */
    if (WebRtcAecm_Process(_aec, mic_in, _aecOut, ref_in, 0) != AECM_OK) {
        /* AEC failed, pass through mic input */
        memcpy(_aecOut, mic_in, frame_len * sizeof(int16_t));
    }

    /* Step 2: NS - Noise suppression */
    if (WebRtcNs_Process(_ns, _aecOut, _nsOut) != NS_OK) {
        memcpy(_nsOut, _aecOut, frame_len * sizeof(int16_t));
    }

    /* Step 3: AGC - Automatic gain control */
    int saturation = 0;
    if (WebRtcAgc_Process(_agc, _nsOut, 1, frame_len, output, nullptr, &saturation) != AGC_OK) {
        memcpy(output, _nsOut, frame_len * sizeof(int16_t));
    }

    /* Step 4: VAD - Voice activity detection */
    _voiceDetected = (WebRtcVad_Process(_vad, _sampleRate, output, frame_len) == 1);

    return true;
}

bool WebRtcAudioPipeline::processNoAec(const int16_t* mic_in,
                                         int16_t* output) {
    if (!_initialized || !mic_in || !output) return false;

    int frame_len = WEBRTC_FRAME_SAMPLES;

    /* Step 1: NS - Noise suppression */
    if (WebRtcNs_Process(_ns, mic_in, _nsOut) != NS_OK) {
        memcpy(_nsOut, mic_in, frame_len * sizeof(int16_t));
    }

    /* Step 2: AGC - Automatic gain control */
    int saturation = 0;
    if (WebRtcAgc_Process(_agc, _nsOut, 1, frame_len, output, nullptr, &saturation) != AGC_OK) {
        memcpy(output, _nsOut, frame_len * sizeof(int16_t));
    }

    /* Step 3: VAD - Voice activity detection */
    _voiceDetected = (WebRtcVad_Process(_vad, _sampleRate, output, frame_len) == 1);

    return true;
}

int WebRtcAudioPipeline::getSignalLevel() const {
    if (!_agc) return 0;
    return WebRtcAgc_GetMicLevel(const_cast<WebRtcAgcInst*>(_agc));
}

void WebRtcAudioPipeline::setAecMode(int mode) {
    if (_aec) WebRtcAecm_SetMode(_aec, mode);
}

void WebRtcAudioPipeline::setNsLevel(int level) {
    if (_ns) WebRtcNs_set_policy(_ns, level);
}

void WebRtcAudioPipeline::setAgcMode(int mode) {
    /* AGC mode is set at init, but we can re-init if needed */
}

void WebRtcAudioPipeline::setVadMode(int mode) {
    if (_vad) WebRtcVad_set_mode(_vad, mode);
}
