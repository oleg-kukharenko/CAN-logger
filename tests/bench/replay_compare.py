#!/usr/bin/env python3
"""Compare a recording with its replay, both log files of the logger (plain
text, already decompressed), for the bench report.

    replay_compare.py ORIGINAL REPLAYED

The frames of the replayed file are matched to the original in order (the
replay sends every frame once, in order); the report gives how many match by
identifier and data, and how far the gaps between consecutive frames differ.
"""
import statistics
import sys


def frames(path):
    out = []
    with open(path, encoding="ascii", errors="replace") as f:
        for line in f:
            if not line.startswith("("):
                continue
            stamp, _interface, frame = line.split()
            ident = frame.split("#")[0]
            if len(ident) == 8 and int(ident, 16) & 0x20000000:
                continue  # an error frame
            out.append((float(stamp.strip("()")), frame))
    return out


def main() -> int:
    original, replayed = frames(sys.argv[1]), frames(sys.argv[2])
    if not original or not replayed:
        print("no frames", file=sys.stderr)
        return 1
    # Frames of other nodes on the bus (identifiers the recording does not
    # have) are not part of the replay.
    ids = {f.split("#")[0] for _, f in original}
    foreign = [f for _, f in replayed if f.split("#")[0] not in ids]
    replayed = [(t, f) for t, f in replayed if f.split("#")[0] in ids]
    # The replay starts with the first frame of the original.
    start = next((i for i, (_, f) in enumerate(replayed) if f == original[0][1]), None)
    if start is None:
        print("the first frame of the original is not in the replay", file=sys.stderr)
        return 1
    replayed = replayed[start:start + len(original)]
    pairs = list(zip(original, replayed))
    same = sum(1 for (_, a), (_, b) in pairs if a == b)
    deviations = [abs((b2[0] - b1[0]) - (a2[0] - a1[0])) * 1000
                  for (a1, b1), (a2, b2) in zip(pairs, pairs[1:])]
    deviations.sort()
    p95 = deviations[int(len(deviations) * 0.95)] if deviations else 0
    duration_a = original[-1][0] - original[0][0]
    duration_b = replayed[-1][0] - replayed[0][0]
    print(f"| frames in the original | {len(original)} |")
    print(f"| frames compared | {len(pairs)} |")
    print(f"| frames of other nodes, left out | {len(foreign)} ({', '.join(sorted({f.split('#')[0] for f in foreign})) or '-'}) |")
    print(f"| same identifier and data, in order | {same} |")
    print(f"| duration original / replay, s | {duration_a:.3f} / {duration_b:.3f} |")
    print(f"| gap deviation median / p95 / max, ms | {statistics.median(deviations):.3f} / {p95:.3f} / {deviations[-1]:.3f} |")
    return 0 if same == len(pairs) else 1


if __name__ == "__main__":
    sys.exit(main())
