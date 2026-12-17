#!/usr/bin/env python3
"""Generate original procedural audio for the CSE technical demo.

No samples are fetched or copied: every waveform is synthesized here from
sine/triangle waves and a small deterministic noise generator. The output
WAV files are original works released under CC0-1.0.
"""

from __future__ import annotations

import math
import random
import struct
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "resources" / "audio"
RATE = 32000


def write_wav(name: str, samples: list[float], rate: int = RATE) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    path = OUT / name
    peak = max(1e-9, max(abs(s) for s in samples))
    scale = 0.86 / peak
    frames = bytearray()
    for s in samples:
        v = int(max(-1.0, min(1.0, s * scale)) * 32767.0)
        frames += struct.pack("<h", v)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(frames)
    print(f"wrote {path.relative_to(ROOT)} ({len(samples) / rate:.2f}s)")


def hz(note: float) -> float:
    return 440.0 * (2.0 ** ((note - 69.0) / 12.0))


def midi(name: str) -> float:
    names = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5, "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}
    pitch = name[:-1]
    octave = int(name[-1])
    return 12.0 * (octave + 1) + names[pitch]


def generate_theme() -> list[float]:
    duration = 24.0
    n = int(duration * RATE)
    out = [0.0] * n
    chords = [
        ("D3", "A3", "D4", "F4"),
        ("B2", "F3", "B3", "D4"),
        ("F3", "A3", "C4", "F4"),
        ("C3", "G3", "C4", "E4"),
    ]
    bar_len = 3.0
    bars = 8
    # Warm detuned pad: each bar fades in/out so every loop boundary is clean.
    for bar in range(bars):
        chord = chords[bar % len(chords)]
        start = bar * bar_len
        i0 = int(start * RATE)
        i1 = min(n, int((start + bar_len) * RATE))
        for voice, note in enumerate(chord):
            freq = hz(midi(note))
            for detune in (-0.0025, 0.0025):
                f = freq * (1.0 + detune)
                phase0 = (bar * 1.37 + voice * 0.61 + detune * 300.0)
                for i in range(i0, i1):
                    t = (i - i0) / RATE
                    local = t / bar_len
                    env = math.sin(math.pi * local) ** 0.8
                    env *= 0.25 + 0.75 * math.sin(math.pi * min(1.0, local * 2.0)) * 0.4 + 0.15
                    phase = 2.0 * math.pi * f * (i / RATE) + phase0
                    out[i] += env * (0.040 if voice > 0 else 0.060) * math.sin(phase)
    # Gentle arpeggio with delay, designed to loop cleanly because every note finishes before the end.
    pattern = [0, 2, 1, 3, 2, 1, 3, 2]
    step = 0.375
    for bar in range(bars):
        chord = chords[bar % len(chords)]
        for s in range(8):
            note = midi(chord[pattern[s]]) + 12.0
            start = bar * bar_len + s * step
            f = hz(note)
            i0 = int(start * RATE)
            length = int(1.1 * RATE)
            for j in range(length):
                i = i0 + j
                if i >= n:
                    break
                t = j / RATE
                env = math.exp(-t * 4.2) * min(1.0, t / 0.012)
                tone = math.sin(2.0 * math.pi * f * t) + 0.32 * math.sin(4.0 * math.pi * f * t) * math.exp(-t * 8.0)
                out[i] += 0.085 * env * tone
                for delay, gain in ((0.19, 0.25), (0.37, 0.13)):
                    k = i + int(delay * RATE)
                    if k < n:
                        out[k] += 0.085 * envelope(t) * 0.0 + 0.085 * gain * math.exp(-t * 5.5) * tone
    # Soft heartbeat-like bass pulse on each bar.
    for bar in range(bars):
        root = midi(chords[bar % len(chords)][0]) - 12.0
        f = hz(root)
        i0 = int((bar * bar_len) * RATE)
        length = int(2.2 * RATE)
        for j in range(length):
            i = i0 + j
            if i >= n:
                break
            t = j / RATE
            env = math.exp(-t * 2.2) * min(1.0, t / 0.08)
            out[i] += 0.070 * env * math.sin(2.0 * math.pi * f * t)
    # Tiny deterministic air layer.
    rng = random.Random(20261217)
    lp = 0.0
    for i in range(n):
        white = rng.uniform(-1.0, 1.0)
        lp += 0.012 * (white - lp)
        t = i / RATE
        edge = min(1.0, t / 0.4, (duration - t) / 0.4)
        out[i] += 0.035 * edge * lp
    # Global micro fades avoid any first/last-sample discontinuity.
    fade = int(0.03 * RATE)
    for i in range(fade):
        g = i / fade
        out[i] *= g
        out[n - 1 - i] *= g
    return out


def envelope(t: float) -> float:
    return math.exp(-t * 4.2) * min(1.0, t / 0.012)


def generate_attack() -> list[float]:
    rng = random.Random(4242)
    n = int(0.26 * RATE)
    out = [0.0] * n
    lp = 0.0
    lp2 = 0.0
    for i in range(n):
        t = i / RATE
        env = math.sin(min(1.0, t / 0.012) * math.pi / 2.0) * math.exp(-t * 13.0)
        # Swept noise whoosh plus a bright metallic "shing".
        cutoff = 0.04 + 0.32 * math.exp(-t * 9.0)
        lp += cutoff * (rng.uniform(-1.0, 1.0) - lp)
        lp2 += cutoff * (lp - lp2)
        sweep = math.sin(2.0 * math.pi * (420.0 + 1250.0 * t) * t)
        out[i] = env * (0.9 * (lp - lp2) + 0.25 * sweep * math.exp(-t * 7.0))
    fade = int(0.02 * RATE)
    for i in range(fade):
        g = i / fade
        out[i] *= g
        out[n - 1 - i] *= g
    return out


def generate_tone(name: str, notes: list[tuple[float, float, float]], duration: float) -> list[float]:
    n = int(duration * RATE)
    out = [0.0] * n
    for midi_note, offset, length in notes:
        f = hz(midi_note)
        i0 = int(offset * RATE)
        count = int(length * RATE)
        for j in range(count):
            i = i0 + j
            if i >= n:
                break
            t = j / RATE
            env = min(1.0, t / 0.006) * math.exp(-t * 9.0)
            s = math.sin(2.0 * math.pi * f * t) + 0.3 * math.sin(6.0 * math.pi * f * t) * math.exp(-t * 16.0)
            out[i] += 0.42 * env * s
    fade = int(0.012 * RATE)
    for i in range(fade):
        g = i / fade
        out[i] *= g
        out[n - 1 - i] *= g
    return out


def main() -> None:
    write_wav("theme_loop.wav", generate_theme())
    write_wav("attack.wav", generate_attack())
    write_wav("ui_click.wav", generate_tone("ui_click", [(83, 0.0, 0.08), (88, 0.035, 0.08)], 0.12))
    write_wav("save.wav", generate_tone("save", [(84, 0.0, 0.28), (88, 0.10, 0.28), (91, 0.20, 0.30)], 0.55))
    write_wav("selftest.wav", generate_tone("selftest", [(74, 0.0, 0.30), (77, 0.09, 0.30), (81, 0.18, 0.32), (86, 0.27, 0.35)], 0.70))


if __name__ == "__main__":
    main()
