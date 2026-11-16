# SPDX-License-Identifier: Apache-2.0
"""Makes Midgard's own bell sound (CC0): assets/third_party/sounds/midgard/bell.wav.

    python tools/make_bell.py

A struck bronze bell from its partials, as a bell founder tunes them: the hum two octaves
below the note heard, the prime an octave below, a minor-third tierce, the quint, the nominal
(the note heard), and the brighter partials above it, each a little out of tune with the next
as real bells are, each fading at its own rate (the high ones first), with a slow beat in the
hum and a short metallic strike at the start. Only the standard library: the same file every
run.
"""
import math
import random
import struct
import wave
from pathlib import Path

RATE = 44100
SECONDS = 4.0
NOMINAL = 523.25  # C5: a hand bell's size, as the World Tour's is
# (ratio to the nominal, loudness, seconds to fade to 1/e)
PARTIALS = (
    (0.250, 0.45, 3.0),   # hum: two octaves under the nominal
    (0.500, 0.55, 2.4),   # prime: an octave under
    (0.600, 0.35, 1.8),   # tierce (a minor third over the prime)
    (0.750, 0.25, 1.5),   # quint
    (1.000, 1.00, 1.6),   # nominal: the note heard
    (1.002, 0.30, 1.6),   # (its twin, a hair sharp: the slow shimmer)
    (1.250, 0.28, 0.9),   # major third over the nominal
    (1.500, 0.22, 0.7),   # twelfth
    (2.005, 0.18, 0.45),  # upper octave
    (2.520, 0.12, 0.30),
    (3.010, 0.08, 0.22),
    (4.170, 0.05, 0.12),
)


def samples() -> list[float]:
    rng = random.Random(1204)
    count = int(RATE * SECONDS)
    out = [0.0] * count
    for ratio, loud, fade in PARTIALS:
        if loud <= 0.0:
            continue
        freq = NOMINAL * ratio
        phase = rng.random() * 2 * math.pi
        step = 2 * math.pi * freq / RATE
        for i in range(count):
            t = i / RATE
            out[i] += loud * math.exp(-t / fade) * math.sin(phase + step * i)
    # The hum's slow beat (a real bell is never quite round).
    for i in range(count):
        t = i / RATE
        out[i] += 0.12 * math.exp(-t / 3.0) * math.sin(2 * math.pi * (NOMINAL * 0.2485) * t)
    # The strike: a few milliseconds of bright noise, shaped by a quick fall.
    last = 0.0
    for i in range(int(RATE * 0.03)):
        t = i / RATE
        noise = rng.uniform(-1.0, 1.0)
        last = 0.6 * last + 0.4 * noise  # (a little smoothed: metal, not hiss)
        out[i] += 0.35 * math.exp(-t / 0.006) * (noise - last)
    # A soft start (no click) and a soft end (to silence).
    for i in range(int(RATE * 0.002)):
        out[i] *= i / (RATE * 0.002)
    tail = int(RATE * 0.5)
    for k in range(tail):
        out[count - tail + k] *= 1.0 - k / tail
    peak = max(abs(v) for v in out)
    return [v / peak * 0.89 for v in out]  # (about -1 dB)


def main() -> None:
    target = Path(__file__).resolve().parents[1] / "assets" / "third_party" / "sounds" / \
        "midgard" / "bell.wav"
    target.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(target), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<h", round(v * 32767)) for v in samples()))
    print(f"wrote {target}")


if __name__ == "__main__":
    main()
