// SpeakerVolume: the volume people choose (0..100 %) to the codec's volume (2026-12-07).
//
// The ES8311's volume register runs in 0.5 dB steps from -95.5 dB (1 %) to +32 dB (100 %), about
// 1.28 dB a percent; above ~60 % (-19.5 dB) the digital gain clips and the speaker sounds bad (user,
// 2026-12-07: "Right now the max physical volume is 60%; above that the sound is not good"). So the
// codec's top is a setting (`max`, saved on the body) and the chosen volume spans the 40 dB below it,
// like a volume knob: 100 % = max, 50 % = 20 dB below it, 1 % = 40 dB below; 0 % = silent.
// Pure C++ (native tests).
#pragma once

#include <cstdint>

namespace audio {

constexpr uint8_t kVolumeMaxDefault = 60;  // the codec's top as measured on the unit
constexpr uint8_t kVolumeMaxMin     = 20;
constexpr float kVolumeRangeDb      = 40.0f;
constexpr float kCodecDbPerPercent  = 1.28f;  // 256 register steps of 0.5 dB over 100 %

inline uint8_t clampVolumeMax(int max)
{
    return static_cast<uint8_t>(max < kVolumeMaxMin ? kVolumeMaxMin : (max > 100 ? 100 : max));
}

// The codec's volume (0..100, for audio_io_set_volume) for the chosen volume and the top.
inline uint8_t codecVolume(uint8_t volume, uint8_t max)
{
    if (volume == 0) return 0;
    if (volume > 100) volume = 100;
    max                   = clampVolumeMax(max);
    const float below     = kVolumeRangeDb / kCodecDbPerPercent * static_cast<float>(100 - volume) / 100.0f;
    const float codec     = static_cast<float>(max) - below;
    return codec < 1.0f ? 1 : static_cast<uint8_t>(codec + 0.5f);
}

}  // namespace audio
