# ESP32 WebRTC Audio Processing

WebRTC 的 VAD、AEC、AGC、NS 四大音频处理模块，从 WebRTC 源码抽取并精简，专为 ESP32 + Arduino/PlatformIO 优化。

## 功能

| 模块 | 说明 | 原始来源 |
|------|------|----------|
| **VAD** | 语音活动检测 (GMM-based) | `modules/audio_processing/vad/` |
| **AEC** | 回声消除 (Fixed-point AECM) | `modules/audio_processing/aecm/` |
| **AGC** | 自动增益控制 | `modules/audio_processing/agc/` |
| **NS** | 噪声抑制 (Wiener filter) | `modules/audio_processing/ns/` |

## 规格

- **采样率**: 16kHz
- **帧长**: 10ms (160 samples)
- **运算**: 全定点 (fixed-point)，无浮点依赖
- **内存**: ~30KB RAM (ESP32 可接受)
- **框架**: Arduino (PlatformIO)

## 安装

### PlatformIO (推荐)

1. 将 `esp32-webrtc-audio` 文件夹复制到项目的 `lib/` 目录
2. 或在 `platformio.ini` 中添加库依赖

### 手动安装

将 `src/` 目录内容复制到你的 Arduino 项目的库目录。

## 快速开始

```cpp
#include <WebRTC_Audio.h>

WebRtcAudioPipeline pipeline;

void setup() {
    pipeline.begin(16000);
    // 可选: 调整参数
    pipeline.setAecMode(AECM_MODE_NORMAL);
    pipeline.setNsLevel(NS_LEVEL_MODERATE);
    pipeline.setVadMode(VAD_MODE_NORMAL);
}

void loop() {
    int16_t mic[160];    // 麦克风输入
    int16_t ref[160];    // 参考/播放信号
    int16_t out[160];    // 处理后输出

    // 从 I2S 读取 mic 和 ref ...

    pipeline.process(mic, ref, out);

    if (pipeline.hasVoice()) {
        // 检测到语音
    }
}
```

## 单独使用模块

每个模块也可以独立使用 (C API):

```c
#include "webrtc_vad/webrtc_vad.h"
#include "webrtc_aec/webrtc_aecm.h"
#include "webrtc_agc/webrtc_agc.h"
#include "webrtc_ns/webrtc_ns.h"

// VAD
WebRtcVadInst* vad = WebRtcVad_Create();
WebRtcVad_Init(vad);
WebRtcVad_set_mode(vad, VAD_MODE_AGGRESSIVE);
int is_speech = WebRtcVad_Process(vad, 16000, audio_frame, 160);

// AEC
WebRtcAecmInst* aec = WebRtcAecm_Create();
WebRtcAecm_Init(aec, 16000);
WebRtcAecm_Process(aec, mic, output, ref, 0);

// NS
WebRtcNsInst* ns = WebRtcNs_Create();
WebRtcNs_Init(ns, 16000);
WebRtcNs_set_policy(ns, NS_LEVEL_HIGH);
WebRtcNs_Process(ns, input, output);

// AGC
WebRtcAgcInst* agc = WebRtcAgc_Create();
WebRtcAgc_Init(agc, 0, 255, AGC_MODE_ADAPTIVE, 16000);
int sat = 0;
WebRtcAgc_Process(agc, input, 1, 160, output, NULL, &sat);
```

## 处理流程

```
Mic ──► [AEC] ──► [NS] ──► [AGC] ──► [VAD] ──► Output
             ▲
        Ref (speaker/playback signal)
```

## API 参考

### WebRtcAudioPipeline (C++ 便捷类)

| 方法 | 说明 |
|------|------|
| `begin(sample_rate)` | 初始化 (仅支持 16000) |
| `end()` | 释放资源 |
| `process(mic, ref, out)` | 完整处理 (AEC+NS+AGC+VAD) |
| `processNoAec(mic, out)` | 无回声消除处理 (NS+AGC+VAD) |
| `hasVoice()` | 是否检测到语音 |
| `getSignalLevel()` | 当前信号电平 |
| `setAecMode(mode)` | 设置 AEC 模式 (0-3) |
| `setNsLevel(level)` | 设置降噪等级 (0-3) |
| `setVadMode(mode)` | 设置 VAD 灵敏度 (0-3) |

### AEC 模式

| 模式 | 说明 |
|------|------|
| `AECM_MODE_MUTED` | 静音/禁用 |
| `AECM_MODE_QUIET` | 低活动度 |
| `AECM_MODE_NORMAL` | 正常 (默认) |
| `AECM_MODE_ACTIVE` | 高回声场景 |

### NS 降噪等级

| 等级 | 抑制量 |
|------|--------|
| `NS_LEVEL_LOW` | ~6dB |
| `NS_LEVEL_MODERATE` | ~12dB (默认) |
| `NS_LEVEL_HIGH` | ~18dB |
| `NS_LEVEL_VERY_HIGH` | ~21dB |

### VAD 灵敏度

| 模式 | 说明 |
|------|------|
| `VAD_MODE_NORMAL` | 保守，少误检 |
| `VAD_MODE_LOW_BIT` | 低码率模式 |
| `VAD_MODE_AGGRESSIVE` | 激进 |
| `VAD_MODE_VERY_AGGRESSIVE` | 最灵敏 |

## 内存占用

| 模块 | RAM 估算 |
|------|----------|
| VAD | ~2 KB |
| AEC | ~15 KB |
| AGC | ~1 KB |
| NS | ~10 KB |
| **总计** | **~28 KB** |

## 注意事项

1. **AEC 参考信号**: 回声消除需要播放信号 (speaker output) 作为参考。如果参考信号不对，AEC 效果会很差。
2. **ESP32 原版**: 原版 ESP32 (非 S3) 没有 DSP 指令集，FFT 可能较慢。如需更高性能，建议 ESP32-S3。
3. **16kHz only**: 当前版本仅支持 16kHz 采样率。如需 8kHz，需修改配置。
4. **定点精度**: 全部使用定点运算，精度略低于浮点版本，但适合嵌入式。

## License

Based on WebRTC project (BSD-3-Clause).
Extracted and adapted for ESP32 embedded use.
