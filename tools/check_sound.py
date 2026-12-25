"""Finds silence, gaps and clipping in sound a run recorded (WAV, 16 bits).

Prints for each file its length, its loudest sample, the clipped places, the short gaps inside sound and the long silences, then
the loudest sample of each period. A gap is up to half a second of pure zeros with sound right before and after it.
"""

import argparse
import array
import pathlib
import sys
import wave

BLOCK_MS = 1
#: How loud the milliseconds beside a gap are at least; quieter sound may well fade into zeros.
SOUND = 300
LONGEST_GAP_MS = 500
SHORTEST_SILENCE_MS = 1000
FULL = 32767


def peak(samples: array.array) -> int:
    return max(max(samples), -min(samples)) if samples else 0


def silences(blocks: list[int]) -> list[tuple[int, int]]:
    """The first block and the count of each run of blocks that hold zeros alone."""
    runs = []
    start = None
    for index, level in enumerate([*blocks, 1]):
        if level == 0 and start is None:
            start = index
        elif level != 0 and start is not None:
            runs.append((start, index - start))
            start = None
    return runs


def check(file: pathlib.Path, period: int) -> int:
    """Prints what the file holds and returns how many gaps and clipped places it has."""
    with wave.open(str(file)) as sound:
        channels, rate = sound.getnchannels(), sound.getframerate()
        samples = array.array("h", sound.readframes(sound.getnframes()))
    if sys.byteorder == "big":
        samples.byteswap()
    step = rate * channels * BLOCK_MS // 1000
    blocks = [peak(samples[at:at + step]) for at in range(0, len(samples), step)]
    clipped = [at for at, level in enumerate(blocks) if level >= FULL]
    places = [at for before, at in zip([-1000, *clipped], clipped) if at - before > 100]
    gaps, quiet = [], []
    for start, count in silences(blocks):
        around = blocks[max(start - 2, 0):start], blocks[start + count:start + count + 2]
        if count >= SHORTEST_SILENCE_MS:
            quiet.append((start, count))
        elif count <= LONGEST_GAP_MS and all(side and max(side) >= SOUND for side in around):
            gaps.append((start, count))
    print(f"{file}: {len(blocks) / 1000:.1f} s, {channels} channels, {rate} Hz, loudest {max(blocks, default=0)}")
    print(f"  clipped: {len(places)} places" + "".join(f" {at / 1000:.1f}s" for at in places[:20]))
    print(f"  gaps: {len(gaps)}" + "".join(f" {at / 1000:.2f}s+{count}ms" for at, count in gaps[:40]))
    print(f"  silences: {len(quiet)}" + "".join(f" {at / 1000:.1f}s+{count / 1000:.1f}s" for at, count in quiet[:40]))
    size = period * 1000 // BLOCK_MS
    print(f"  loudest in each {period} s:", *(max(blocks[at:at + size]) for at in range(0, len(blocks), size)))
    return len(gaps) + len(places)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="+", type=pathlib.Path)
    parser.add_argument("--period", type=int, default=5, help="seconds for each level at the end (default 5)")
    options = parser.parse_args()
    return 1 if sum(check(file, options.period) for file in options.files) else 0


if __name__ == "__main__":
    sys.exit(main())
