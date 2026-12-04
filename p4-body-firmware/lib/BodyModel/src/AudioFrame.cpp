#include "AudioFrame.h"

namespace audio {

size_t encodeHeader(uint8_t* buf, const Header& h)
{
    buf[0] = 'A';
    buf[1] = 'U';
    buf[2] = kVersion;
    buf[3] = static_cast<uint8_t>(h.kind);
    buf[4] = static_cast<uint8_t>(h.seq & 0xFF);
    buf[5] = static_cast<uint8_t>(h.seq >> 8);
    buf[6] = static_cast<uint8_t>(h.length & 0xFF);
    buf[7] = static_cast<uint8_t>(h.length >> 8);
    return kHeaderBytes;
}

bool decodeHeader(const uint8_t* d, size_t len, Header& out)
{
    if (len < kHeaderBytes || d[0] != 'A' || d[1] != 'U' || d[2] != kVersion) return false;
    const uint8_t k = d[3];
    if (k < static_cast<uint8_t>(Kind::Hello) || k > static_cast<uint8_t>(kLastKind)) return false;
    out.kind   = static_cast<Kind>(k);
    out.seq    = static_cast<uint16_t>(d[4] | (d[5] << 8));
    out.length = static_cast<uint16_t>(d[6] | (d[7] << 8));
    if (out.length > kMaxPayload || kHeaderBytes + out.length > len) return false;
    const bool pcm = out.kind == Kind::SpeakerPcm || out.kind == Kind::MicPcm || out.kind == Kind::MicRef;
    return !(pcm && (out.length % 2) != 0);
}

}  // namespace audio
