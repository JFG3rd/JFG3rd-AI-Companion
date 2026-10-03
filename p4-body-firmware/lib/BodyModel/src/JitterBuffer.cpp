#include "JitterBuffer.h"

#include <cstring>

namespace audio {

JitterBuffer::JitterBuffer(int16_t* storage, size_t capacity, size_t prefill)
    : _buf(storage), _cap(capacity), _prefill(prefill > capacity ? capacity : prefill)
{
}

bool JitterBuffer::push(const int16_t* s, size_t n)
{
    if (n > _cap - _count) {
        ++_overruns;
        return false;
    }
    _ended = false;  // more samples: the utterance goes on
    size_t tail = (_head + _count) % _cap;
    for (size_t i = 0; i < n; ++i) {
        _buf[tail] = s[i];
        tail       = tail + 1 == _cap ? 0 : tail + 1;
    }
    _count += n;
    return true;
}

void JitterBuffer::clear()
{
    _head = _count = 0;
    _playing = _ended = false;
}

bool JitterBuffer::pop(int16_t* out, size_t n)
{
    if (!_playing && (_count >= _prefill || (_ended && _count > 0))) {
        _playing = true;  // enough buffered (or a short, finished utterance): go
    }
    if (!_playing) {
        std::memset(out, 0, n * sizeof(int16_t));
        return false;
    }
    const size_t take = n < _count ? n : _count;
    for (size_t i = 0; i < take; ++i) {
        out[i] = _buf[_head];
        _head  = _head + 1 == _cap ? 0 : _head + 1;
    }
    _count -= take;
    if (take < n) {
        std::memset(out + take, 0, (n - take) * sizeof(int16_t));
        if (_ended) {
            _playing = _ended = false;  // played out: stop
            return take > 0;
        }
        ++_underruns;  // a gap in the middle: silence, keep going
    }
    return true;
}

}  // namespace audio
