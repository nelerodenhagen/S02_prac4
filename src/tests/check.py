"""Run from src with python3 tests/check.py."""
import subprocess
import sys
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory

tests = Path("tests")
catalog = tests / "catalogo_test.csv"


def check_counts(data, output):
    with open(data, "rb") as f:
        next(f)
        rows = Counter(int(line.split(b",", 1)[0]) for line in f)
    total = sum(rows.values()) * 24
    counted = 0
    for line in output.splitlines()[1:]:
        fields = line.split(b"\t")
        key = int(fields[0])
        present, missing = map(int, fields[10:12])
        if len(fields) != 12 or present + missing != 24 * rows.pop(key, -1):
            raise ValueError(f"Incorrect count for ID {key}")
        counted += present + missing
    if rows or counted != total:
        raise ValueError(f"Missing IDs or wrong total for {data}")
    print(f"{data}: {counted} hourly positions verified")


def check_case(data, expected, repeats=1):
    for program, args in [("secuencial", []), ("paralelo", [4, 1]),
                          ("prodcons", [1, 1, 1]), ("prodcons", [4, 3, 1]),
                          ("prodcons", [8, 100, 1]), ("prodcons", [2, 1, 4])]:
        cmd = ["./" + program, catalog, data, *map(str, args)]
        for _ in range(repeats if args else 1):
            result = subprocess.check_output(cmd, timeout=10)
            if result != expected:
                raise ValueError(f"Unexpected TSV from {cmd}")
        if not args:
            check_counts(data, result)


def reject(cmd, message):
    result = subprocess.run(cmd, capture_output=True, timeout=10)
    if result.returncode != 1 or result.stdout or message not in result.stderr:
        raise ValueError(f"Unexpected error handling: {cmd}, {result.stderr!r}")


def main():
    expected = (tests / "expected.tsv").read_bytes()
    header = expected.splitlines(keepends=True)[0]
    valid = tests / "valid.csv"
    check_case(valid, expected)
    check_case(tests / "empty.csv", header)
    lines = valid.read_bytes().splitlines(keepends=True)
    with TemporaryDirectory() as tmp:
        path = Path(tmp) / "reversed.csv"
        path.write_bytes(lines[0] + b"".join(reversed(lines[1:])))
        check_case(path, expected)

        # The only reading is zero at H24. The date must stay unchanged.
        path = Path(tmp) / "hour24.csv"
        row = b"0,2026-01-31" + b"," * 24 + b"0\n"
        path.write_bytes(lines[0] + row)
        check_case(path, header + b"0\t00000001\t8\tug/m3\t0.000\t2026-01-31\t24\t"
                   b"0.000\t2026-01-31\t24\t1\t23\n")

        path = Path(tmp) / "bad.csv"
        for bad in [row[:-2] + b"inf\n", row[:-1] + b",1\n", row[:-3] + b"\n"]:
            path.write_bytes(b"".join(lines[:3]) + bad)
            reject(["./secuencial", catalog, path], b"Invalid data at line 4\n")

        # 101 rows force repeated wraparound and a partial final block at N=3.
        path = Path(tmp) / "stress.csv"
        path.write_bytes(lines[0] + row * 101)
        check_case(path, header + b"0\t00000001\t8\tug/m3\t0.000\t2026-01-31\t24\t"
                   b"0.000\t2026-01-31\t24\t101\t2323\n", repeats=10)

    for program, args in [("paralelo", ["2", "10"]), ("prodcons", ["2", "10", "1"])]:
        cmd = ["./" + program, catalog, valid]
        reject(cmd, b"Usage")
        for i in range(len(args)):
            for bad in ["0", "-1", "3x", "99999999999999999999999"]:
                reject(cmd + args[:i] + [bad] + args[i+1:], b"Usage")
    print("All checks passed")


if __name__ == "__main__":
    if len(sys.argv) == 3:
        check_counts(sys.argv[1], Path(sys.argv[2]).read_bytes())
    else:
        main()
