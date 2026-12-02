# P4 – Concurrent Programming Project

## 1. Description

The sequential program analyzes air quality data and calculates the following statistics for each ID:

- Minimum and maximum values, including their corresponding dates and hours.
- Number of present and missing measurements.

The measurement file is processed line by line without loading the entire dataset into memory. Results are generated in TSV format.

## 2. Compilation

From the `src` directory:

    make

## 3. Execution

The program takes two arguments: the catalog file and the measurement file.

    ./secuencial <catalog.csv> <measurements.csv>

Example:

    ./secuencial ../catalogo.csv ../XVPCA_small.csv

To save the results to a file:

    ./secuencial ../catalogo.csv ../XVPCA_small.csv > ../results_small.tsv

## 4. Makefile Commands

| Command | Description |
|---|---|
| `make` | Compiles the program. |
| `make small` | Processes the small dataset and generates `results_small.tsv`. |
| `make full` | Processes the full dataset and generates `results_full.tsv`. |
| `make run` | Equivalent to `make small`. |
| `make pretty` | Displays the small dataset results as an aligned table. |
| `make test` | Runs the valid test case. |
| `make clean` | Removes the executable. |

For the default Makefile commands, the original CSV datasets must be located in the parent directory of `src`.

## 5. Testing

The `tests` directory contains a reduced catalog and test datasets covering edge cases and invalid input.

Run the valid test case:

    make test

Additional test files can be passed directly to the executable.

Invalid measurement rows are reported to `stderr` with the corresponding line number, and the program terminates with a non-zero exit code.