#ifndef COMMON_H
#define COMMON_H

#include <stdbool.h>
#include <stdio.h>

#define LINE_SIZE 512
#define HOURS 24

typedef struct
{
    char station_code[LINE_SIZE], magnitude[LINE_SIZE], unit[LINE_SIZE];
    bool loaded;
} CatalogEntry;

typedef struct
{
    bool seen; /* An all-missing ID still has a row in the output. */
    double min, max;
    char min_date[11], max_date[11];
    int min_hour, max_hour;
    long long present, missing;
} Statistics;

typedef struct
{
    int id;
    char date[11];
    double values[HOURS];
    bool available[HOURS];
} Measurement;

typedef struct
{
    int H, N, B;
} Config;

/* Each executable supplies one processing strategy. The input is positioned
   after the header. All workers must finish before the strategy returns. */
typedef bool (*Processor)(FILE *, int, Statistics *, Config);
int run_analysis(int argc, char **argv, int required, Processor process);
CatalogEntry *load_catalog(const char *path, int *size);
bool parse_positive(const char *text, int *value);
/* Parsing modifies the caller's private line. */
bool parse_measurement(char *line, int catalog_size, Measurement *measurement);
/* The caller must protect shared statistics during an update. */
void update_statistics(Statistics *stats, const Measurement *measurement);
void print_results(const CatalogEntry *catalog, const Statistics *stats, int size);

#endif
