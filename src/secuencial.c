#include "common.h"

static bool process_measurements(FILE *file, int size, Statistics *stats, Config cfg)
{
    (void)cfg;
    char line[LINE_SIZE];
    long line_number = 1; /* run_analysis already consumed the header. */
    while (fgets(line, sizeof line, file))
    {
        Measurement m;
        ++line_number;
        if (!parse_measurement(line, size, &m))
        {
            fprintf(stderr, "Invalid data at line %ld\n", line_number);
            return false;
        }
        update_statistics(&stats[m.id], &m);
    }
    if (ferror(file))
    {
        fprintf(stderr, "Error reading measurements\n");
        return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    return run_analysis(argc, argv, 3, process_measurements);
}
