
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include <errno.h>
#include <ctype.h>
#include <pthread.h>
#include <limits.h>

#define LINE_SIZE 512
#define HOURS 24

typedef struct
{
    char station_code[LINE_SIZE];
    char magnitude[LINE_SIZE];
    char unit[LINE_SIZE];
} CatalogEntry;

typedef struct
{
    bool seen;

    double min;
    double max;

    char min_date[11];
    char max_date[11];

    int min_hour;
    int max_hour;

    long long present;
    long long missing;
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
    FILE *file;
    pthread_mutex_t mutex;
} FileMonitor;

typedef struct
{
    Statistics *stats;
    pthread_mutex_t mutex;
} StatsMonitor;

typedef struct
{
    FileMonitor *reader;
    StatsMonitor *results;
    int catalog_size;
    int N;
    bool success;
} ThreadArgs;

int split_csv(char *line, char *fields[], int max_fields)
{
    int count = 1;

    line[strcspn(line, "\r\n")] = '\0';
    fields[0] = line;

    for (char *p = line; *p != '\0'; p++)
    {
        if (*p == ',')
        {
            if (count >= max_fields)
            {
                return -1;
            }

            *p = '\0';
            fields[count] = p + 1;
            count++;
        }
    }

    return count;
}

CatalogEntry *load_catalog(const char *path, int *size)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        perror(path);
        return NULL;
    }

    char line[LINE_SIZE];
    int count = 0;

    // Skip header
    if (fgets(line, sizeof(line), file) == NULL)
    {
        fclose(file);
        return NULL;
    }

    // Count catalog entries
    while (fgets(line, sizeof(line), file) != NULL)
    {
        count++;
    }

    if (ferror(file) || count == 0)
    {
        fclose(file);
        return NULL;
    }

    // Allocate memory
    CatalogEntry *catalog = calloc(count, sizeof(CatalogEntry));

    if (catalog == NULL)
    {
        fclose(file);
        return NULL;
    }

    // Return to the beginning
    rewind(file);
    fgets(line, sizeof(line), file);

    // Read catalog entries
    while (fgets(line, sizeof(line), file) != NULL)
    {
        char *fields[6];

        if (split_csv(line, fields, 6) != 6)
        {
            free(catalog);
            fclose(file);
            return NULL;
        }

        char *end;
        long id = strtol(fields[0], &end, 10);

        if (end == fields[0] || *end != '\0' ||
            id < 0 || id >= count)
        {
            free(catalog);
            fclose(file);
            return NULL;
        }

        strcpy(catalog[id].station_code, fields[1]);
        strcpy(catalog[id].magnitude, fields[3]);
        strcpy(catalog[id].unit, fields[5]);
    }

    if (ferror(file))
    {
        free(catalog);
        fclose(file);
        return NULL;
    }

    fclose(file);
    *size = count;

    return catalog;
}

bool is_decimal(const char *text)
{

    const char *p = text;
    bool has_digit = false;

    if (*p == '+' || *p == '-')
    {
        p++;
    }

    while (isdigit((unsigned char)*p))
    {
        has_digit = true;
        p++;
    }

    if (*p == '.')
    {
        p++;

        while (isdigit((unsigned char)*p))
        {
            has_digit = true;
            p++;
        }
    }

    if (!has_digit)
    {
        return false;
    }

    if (*p == 'e' || *p == 'E')
    {
        p++;

        if (*p == '+' || *p == '-')
        {
            p++;
        }

        if (!isdigit((unsigned char)*p))
        {
            return false;
        }

        while (isdigit((unsigned char)*p))
        {
            p++;
        }
    }

    return *p == '\0';
}

bool parse_measurement(char *line, int catalog_size,
                       Measurement *measurement)
{

    char *fields[HOURS + 2];

    // Check number of fields
    if (split_csv(line, fields, HOURS + 2) != HOURS + 2)
    {
        return false;
    }

    // Parse and validate ID
    char *end;
    errno = 0;
    long id = strtol(fields[0], &end, 10);

    if (errno == ERANGE || end == fields[0] ||
        *end != '\0' || id < 0 || id >= catalog_size)
    {
        return false;
    }

    measurement->id = (int)id;

    // Copy date
    if (strlen(fields[1]) != 10)
    {
        return false;
    }

    strcpy(measurement->date, fields[1]);

    // Parse hourly measurements
    for (int i = 0; i < HOURS; i++)
    {

        char *field = fields[i + 2];

        if (field[0] == '\0')
        {
            measurement->available[i] = false;
            measurement->values[i] = 0.0;
        }
        else
        {
            double value = strtod(field, &end);

            if (!is_decimal(field) ||
                end == field || *end != '\0' ||
                !isfinite(value))
            {
                return false;
            }

            measurement->available[i] = true;
            measurement->values[i] = value;
        }
    }

    return true;
}

bool is_earlier(const char *date, int hour,
                const char *other_date, int other_hour)
{

    int comparison = strcmp(date, other_date);

    return comparison < 0 ||
           (comparison == 0 && hour < other_hour);
}

void update_statistics(Statistics *stats,
                       const Measurement *measurement)
{

    stats->seen = true;

    for (int i = 0; i < HOURS; i++)
    {

        if (!measurement->available[i])
        {
            stats->missing++;
            continue;
        }

        double value = measurement->values[i];
        int hour = i + 1;

        // Update minimum
        if (stats->present == 0 ||
            value < stats->min ||
            (value == stats->min &&
             is_earlier(measurement->date, hour,
                        stats->min_date, stats->min_hour)))
        {

            stats->min = value;
            strcpy(stats->min_date, measurement->date);
            stats->min_hour = hour;
        }

        // Update maximum
        if (stats->present == 0 ||
            value > stats->max ||
            (value == stats->max &&
             is_earlier(measurement->date, hour,
                        stats->max_date, stats->max_hour)))
        {

            stats->max = value;
            strcpy(stats->max_date, measurement->date);
            stats->max_hour = hour;
        }

        stats->present++;
    }
}

int read_block(FileMonitor *reader,
               char block[][LINE_SIZE], int N)
{
    int count = 0;

    pthread_mutex_lock(&reader->mutex);

    while (count < N &&
           fgets(block[count], LINE_SIZE, reader->file) != NULL)
    {
        count++;
    }

    if (ferror(reader->file))
    {
        count = -1;
    }

    pthread_mutex_unlock(&reader->mutex);

    return count;
}

void update_shared(StatsMonitor *results,
                   const Measurement *measurement)
{
    pthread_mutex_lock(&results->mutex);

    update_statistics(&results->stats[measurement->id],
                      measurement);

    pthread_mutex_unlock(&results->mutex);
}

void *worker(void *arg)
{
    ThreadArgs *data = arg;

    char (*block)[LINE_SIZE] =
        calloc(data->N, sizeof(*block));

    if (block == NULL)
    {
        fprintf(stderr, "Error allocating block\n");
        data->success = false;
        return NULL;
    }

    int count;
    data->success = true;

    while ((count = read_block(data->reader,
                               block, data->N)) > 0)
    {
        for (int i = 0; i < count; i++)
        {
            Measurement measurement;

            if (!parse_measurement(block[i],
                                   data->catalog_size,
                                   &measurement))
            {
                fprintf(stderr, "Invalid measurement\n");
                data->success = false;
                break;
            }

            update_shared(data->results, &measurement);
        }

        if (!data->success)
        {
            break;
        }
    }

    if (count < 0)
    {
        fprintf(stderr, "Error reading measurements\n");
        data->success = false;
    }

    free(block);

    return NULL;
}

bool process_measurements(const char *path,
                          int catalog_size,
                          Statistics *stats,
                          int H, int N)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        perror(path);
        return false;
    }

    char header[LINE_SIZE];

    // Skip header
    if (fgets(header, sizeof(header), file) == NULL)
    {
        fprintf(stderr, "Error reading header\n");
        fclose(file);
        return false;
    }

    FileMonitor reader = {.file = file};
    StatsMonitor results = {.stats = stats};

    if (pthread_mutex_init(&reader.mutex, NULL) != 0)
    {
        fprintf(stderr, "Error initializing read mutex\n");
        fclose(file);
        return false;
    }

    if (pthread_mutex_init(&results.mutex, NULL) != 0)
    {
        fprintf(stderr, "Error initializing results mutex\n");
        pthread_mutex_destroy(&reader.mutex);
        fclose(file);
        return false;
    }

    pthread_t *threads = calloc(H, sizeof(*threads));
    ThreadArgs *args = calloc(H, sizeof(*args));

    bool success = true;
    int created = 0;

    if (threads == NULL || args == NULL)
    {
        fprintf(stderr, "Error allocating threads\n");
        success = false;
    }
    else
    {
        // Create worker threads
        for (int i = 0; i < H; i++)
        {
            args[i].reader = &reader;
            args[i].results = &results;
            args[i].catalog_size = catalog_size;
            args[i].N = N;
            args[i].success = false;

            if (pthread_create(&threads[i], NULL,
                               worker, &args[i]) != 0)
            {
                fprintf(stderr, "Error creating thread\n");
                success = false;
                break;
            }

            created++;
        }

        // Wait for workers
        for (int i = 0; i < created; i++)
        {
            pthread_join(threads[i], NULL);

            if (!args[i].success)
            {
                success = false;
            }
        }
    }

    pthread_mutex_destroy(&reader.mutex);
    pthread_mutex_destroy(&results.mutex);

    free(threads);
    free(args);
    fclose(file);

    return success;
}

void print_results(const CatalogEntry *catalog,
                   const Statistics *stats,
                   int catalog_size)
{

    // Print header
    printf("ID\tCODI_EOI\tMAGNITUD\tUNIDAD\t"
           "MIN\tFECHA_MIN\tHORA_MIN\t"
           "MAX\tFECHA_MAX\tHORA_MAX\t"
           "PRESENTES\tAUSENTES\n");

    for (int i = 0; i < catalog_size; i++)
    {

        // Skip IDs without measurement rows
        if (!stats[i].seen)
        {
            continue;
        }

        // Print catalog information
        printf("%d\t%s\t%s\t%s\t",
               i,
               catalog[i].station_code,
               catalog[i].magnitude,
               catalog[i].unit);

        // Print minimum and maximum
        if (stats[i].present == 0)
        {

            printf("NA\tNA\tNA\tNA\tNA\tNA\t");
        }
        else
        {

            printf("%.3f\t%s\t%02d\t",
                   stats[i].min,
                   stats[i].min_date,
                   stats[i].min_hour);

            printf("%.3f\t%s\t%02d\t",
                   stats[i].max,
                   stats[i].max_date,
                   stats[i].max_hour);
        }

        // Print counters
        printf("%lld\t%lld\n",
               stats[i].present,
               stats[i].missing);
    }
}

bool parse_positive(const char *text, int *value)
{
    char *end;
    errno = 0;

    long number = strtol(text, &end, 10);

    if (errno == ERANGE || end == text ||
        *end != '\0' || number <= 0 ||
        number > INT_MAX)
    {
        return false;
    }

    *value = (int)number;

    return true;
}

int main(int argc, char *argv[])
{
    int H, N;

    if (argc != 5 ||
        !parse_positive(argv[3], &H) ||
        !parse_positive(argv[4], &N))
    {
        fprintf(stderr,
                "Usage: %s <catalog> <measurements> H N\n",
                argv[0]);

        return EXIT_FAILURE;
    }

    const char *catalog_path = argv[1];
    const char *measurements_path = argv[2];

    int catalog_size = 0;

    CatalogEntry *catalog =
        load_catalog(catalog_path, &catalog_size);

    if (catalog == NULL)
    {
        fprintf(stderr, "Error loading catalog\n");
        return EXIT_FAILURE;
    }

    Statistics *stats =
        calloc(catalog_size, sizeof(Statistics));

    if (stats == NULL)
    {
        fprintf(stderr, "Error allocating statistics\n");
        free(catalog);
        return EXIT_FAILURE;
    }

    if (!process_measurements(measurements_path,
                              catalog_size, stats, H, N))
    {
        free(stats);
        free(catalog);
        return EXIT_FAILURE;
    }

    print_results(catalog, stats, catalog_size);

    free(stats);
    free(catalog);

    return EXIT_SUCCESS;
}