"""Run from src on the course VM after make clean && make all."""

import csv
import os
import platform
import statistics
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, "tests")
from check import check_counts

catalog = "../catalogo.csv"
data = "../XVPCA.csv"
repetitions = 5


def choose_n(times):
    limit = min(times.values()) * 1.05
    return min(n for n, seconds in times.items() if seconds <= limit)


def measure(program, reference, writer, stream, baseline=None, *args):
    cmd = ["./" + program, catalog, data, *map(str, args)]
    print(*cmd, flush=True)
    if subprocess.check_output(cmd) != reference:
        raise ValueError(f"Different output: {cmd}")

    samples = []
    for i in range(repetitions + 1):
        start = time.perf_counter()
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
        elapsed = time.perf_counter() - start
        if i:  # Skip the warm-up.
            samples.append(elapsed)

    mean = statistics.mean(samples)
    speedup = baseline / mean if baseline is not None else 1.0
    writer.writerow(
        [
            program,
            *args,
            *([""] * (3 - len(args))),
            *samples,
            mean,
            statistics.stdev(samples),
            speedup,
        ]
    )
    stream.flush()
    return mean


def main():
    reference = subprocess.check_output(["./secuencial", catalog, data])
    check_counts(data, reference)
    folder = Path("..") / time.strftime("measurements-%Y%m%d-%H%M%S")
    folder.mkdir()
    with (folder / "system.txt").open("w") as info:
        print(platform.platform(), file=info)
        print("Logical CPUs", os.cpu_count(), file=info)
        print(
            "RAM bytes",
            os.sysconf("SC_PHYS_PAGES") * os.sysconf("SC_PAGE_SIZE"),
            file=info,
        )
        print(subprocess.check_output(["gcc", "--version"], text=True), file=info)

    with (folder / "times.csv").open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(
            [
                "version",
                "H",
                "N",
                "B",
                "t1",
                "t2",
                "t3",
                "t4",
                "t5",
                "mean_s",
                "sample_sd_s",
                "speedup",
            ]
        )
        baseline = measure("secuencial", reference, writer, stream)
        times = {}
        for h in (1, 2, 4):
            for n in (1, 10, 100, 1000):
                if n == 10 and h != 2:
                    continue
                mean = measure("paralelo", reference, writer, stream, baseline, h, n)
                if h == 2:
                    times[n] = mean

        n = choose_n(times)
        print("Selected N =", n)
        for h in (1, 2, 4):
            for b in (1, 4):
                measure("prodcons", reference, writer, stream, baseline, h, n, b)
    print("Saved measurements in", folder)


if __name__ == "__main__":
    main()
