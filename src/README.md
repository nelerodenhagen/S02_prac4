# P4 — Air quality in Catalonia

Run the commands below from `src`. Use GCC and GNU Make on the course VM.
The extra checks and measurements use Python 3.8+ with the standard library.
Keep `catalogo.csv`, `XVPCA_small.csv` and `XVPCA.csv` in the parent directory.

## Build and run

```sh
make clean && make all
./secuencial ../catalogo.csv ../XVPCA_small.csv
./paralelo ../catalogo.csv ../XVPCA_small.csv 2 10
./prodcons ../catalogo.csv ../XVPCA_small.csv 2 10 2
```

All versions use `common.c` for parsing, statistics and TSV output.
In `paralelo`, H workers read up to N consecutive rows under a file mutex.
In `prodcons`, the main thread supplies H consumers through a circular buffer
of B blocks. Swapping blocks transfers ownership without copying the rows.
Both versions parse private blocks and lock the results separately.

## Check the results

- `make test` compares the programs on valid and header-only input and checks invalid rows.
- `make check H=4 N=1 B=1` also checks the hand-calculated TSV, reversed rows,
  hour 24, invalid arguments, late errors and repeated buffer wraparound.
- `make small` and `make full` write TSV files in the parent directory and compare them.
- `make verify` runs both datasets and checks hourly counts per ID and overall.
  Compare `../results_small.tsv` separately with the official reference using `diff -u`.

## Profiling and timing

Use `make debug` for Callgrind and Memcheck. For timings, rebuild with
`make clean && make all` and run `python3 -B benchmark.py` on the course VM.
Run one benchmark at a time, outside Valgrind. Each configuration is checked
against the sequential output before one warm-up and five timed runs.
The script chooses the smallest N within 5% of the best mean at H=2.
The timestamped folder above src contains system details and times in seconds.
`make clean` removes the executables and object files.
