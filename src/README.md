# P4 – Concurrent Programming Project

## 1. Description

This project analyzes air quality data and calculates the following statistics for each ID:

- Minimum and maximum values, including their corresponding dates and hours.
- Number of present and missing measurements.

Three versions are implemented:

- **Sequential (secuencial):** Processes the measurement file line by line.
- **Parallel (paralelo):** Multiple worker threads read and process blocks of lines using mutexes.
- **Producer–Consumer (prodcons):** A producer reads blocks of lines and places them in a circular buffer. Consumer threads extract and process these blocks.

The entire measurement file is not loaded into memory. All three versions generate results in TSV format.

## 2. Compilation

From the `src` directory:

    make

To compile with debugging information:

    make debug

## 3. Execution

### Sequential

    ./secuencial <catalog.csv> <measurements.csv>

Example:

    ./secuencial ../catalogo.csv ../XVPCA_small.csv

### Parallel

    ./paralelo <catalog.csv> <measurements.csv> H N

Example:

    ./paralelo ../catalogo.csv ../XVPCA_small.csv 2 100

### Producer–Consumer

    ./prodcons <catalog.csv> <measurements.csv> H N B

Example:

    ./prodcons ../catalogo.csv ../XVPCA_small.csv 2 100 4

### Parameters

- H: Number of worker threads or consumer threads.
- N: Maximum number of lines per block.
- B: Circular buffer capacity in blocks.

To save the results to a file:

    ./secuencial ../catalogo.csv ../XVPCA_small.csv > ../results_small.tsv

## 4. Makefile Commands

| Command | Description |
|---|---|
| `make` | Compiles all three programs. |
| `make debug` | Recompiles the programs with debugging information. |
| `make small` | Processes the small dataset with all three versions. |
| `make full` | Processes the full dataset with all three versions. |
| `make run` | Equivalent to `make small`. |
| `make pretty` | Displays the sequential results as an aligned table. |
| `make test` | Runs the valid test case with all three versions. |
| `make clean` | Removes executables and object files. |

The default parameters are H=2, N=100 and B=4.

These parameters can be changed when running Makefile commands:

    make test H=4 N=10 B=2

For the default Makefile commands, the original CSV datasets must be located in the parent directory of `src`.

## 5. Testing

The `tests` directory contains a reduced catalog and test datasets covering edge cases and invalid input.

Run the valid test case:

    make test

Additional test files can be passed directly to each executable.

The outputs of the three versions can be compared using `diff`.

    diff <(./secuencial tests/catalogo_test.csv tests/valid.csv) \
         <(./paralelo tests/catalogo_test.csv tests/valid.csv 2 10)

    diff <(./secuencial tests/catalogo_test.csv tests/valid.csv) \
         <(./prodcons tests/catalogo_test.csv tests/valid.csv 2 10 4)

All three versions should produce identical results for the same valid input.

In the sequential version, invalid measurement rows are reported to `stderr` with the corresponding line number, and the program terminates with a non-zero exit code.