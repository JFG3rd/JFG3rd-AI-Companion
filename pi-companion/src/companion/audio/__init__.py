"""Audio (Milestone 4): the body's voice link, text-to-speech and (next) speech-to-text.

frames.py   the binary frame format of ws://<pi>:8765/audio (shared with the body firmware)
hub.py      the body's audio connection: stream speech to its speaker, receive its mic
tts.py      Piper voices (English, German), resampled to the link's 16 kHz
"""
