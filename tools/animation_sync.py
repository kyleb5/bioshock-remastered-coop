"""Score pre-correction follower samples from a viewtest build, one log per peer."""
import argparse
from collections import Counter
from pathlib import Path
import re


ROW = re.compile(
    r"^(\d\d:\d\d:\d\d)\.\d+ anim: [0-9A-F]+ follows "
    r"body=([0-9A-F]+)/\S+ want=([0-9A-F]+)/\S+ "
    r"upper=([0-9A-F]+)/\S+ want=([0-9A-F]+)/\S+ fresh=([01])"
)


def score(lines, since):
    counts = Counter()
    for line in lines:
        row = ROW.match(line)
        if not row or row[1] < since:
            continue
        _, body, target, upper, weapon, fresh = row.groups()
        counts["samples"] += 1
        for channel, actual, wanted in (("body", body, target), ("upper", upper, weapon)):
            if channel == "upper" and fresh == "0":
                counts["missing"] += 1
                continue
            if int(wanted, 16):
                counts[channel, "active"] += 1
                counts[channel, "match"] += actual == wanted
            elif int(actual, 16):
                counts[channel, "extra"] += 1
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--since", default="00:00:00", help="HH:MM:SS on the same day")
    args = parser.parse_args()
    for path in args.logs:
        with path.open(errors="replace") as log:
            counts = score(log, args.since)
        print(f"{path.name}: {counts['samples']} follower samples, {counts['missing']} without fresh upper data")
        for channel in ("body", "upper"):
            total = counts[channel, "active"]
            hits = counts[channel, "match"]
            rate = f"{hits}/{total} ({hits/total:.1%})" if total else "no active requests"
            print(f"  {channel}: {rate}, {counts[channel, 'extra']} local-only samples")


if __name__ == "__main__":
    main()
