#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include <errno.h>
#include <ctype.h>
#include <limits.h>
#include <pthread.h>

#define LINE_SIZE 512
#define HOURS 24

typedef struct {
    char station_code[LINE_SIZE], magnitude[LINE_SIZE], unit[LINE_SIZE];
} CatalogEntry;

typedef struct {
    bool seen;
    double min, max;
    char min_date[11], max_date[11];
    int min_hour, max_hour;
    long long present, missing;
} Statistics;

typedef struct {
    int id;
    char date[11];
    double values[HOURS];
    bool available[HOURS];
} Measurement;

typedef struct {
    size_t nelems;
    char **lines;
} cell;

typedef struct {
    cell *slots;
    size_t capacity, head, tail, count;
    bool closed;
    pthread_mutex_t mutex;
    pthread_cond_t not_empty, not_full;
} BufferMonitor;

typedef struct {
    Statistics *stats;
    pthread_mutex_t mutex;
} StatsMonitor;

typedef struct {
    BufferMonitor *buffer;
    StatsMonitor *results;
    int catalog_size;
    cell block;
    bool success;
} ThreadArgs;

// CSV parsing and statistics (same rules as secuencial.c)
int split_csv(char *line, char *fields[], int max_fields)
{
    int count = 1;
    line[strcspn(line, "\r\n")] = '\0';
    fields[0] = line;
    for (char *p = line; *p; p++) {
        if (*p == ',') {
            if (count >= max_fields) return -1;
            *p = '\0';
            fields[count++] = p + 1;
        }
    }
    return count;
}

CatalogEntry *load_catalog(const char *path, int *size)
{
    FILE *file = fopen(path, "r");
    if (!file) { perror(path); return NULL; }
    char line[LINE_SIZE];
    int count = 0;
    if (!fgets(line, sizeof(line), file)) { fclose(file); return NULL; }
    while (fgets(line, sizeof(line), file)) {
        if (count == INT_MAX) { fclose(file); return NULL; }
        count++;
    }
    if (ferror(file) || !count) { fclose(file); return NULL; }
    CatalogEntry *catalog = calloc(count, sizeof(*catalog));
    if (!catalog) { fclose(file); return NULL; }
    rewind(file);
    if (!fgets(line, sizeof(line), file)) goto fail;
    while (fgets(line, sizeof(line), file)) {
        char *fields[6], *end;
        if (split_csv(line, fields, 6) != 6) goto fail;
        errno = 0;
        long id = strtol(fields[0], &end, 10);
        if (errno == ERANGE || end == fields[0] || *end || id < 0 || id >= count)
            goto fail;
        strcpy(catalog[id].station_code, fields[1]);
        strcpy(catalog[id].magnitude, fields[3]);
        strcpy(catalog[id].unit, fields[5]);
    }
    if (ferror(file)) goto fail;
    fclose(file);
    *size = count;
    return catalog;
fail:
    free(catalog);
    fclose(file);
    return NULL;
}

bool is_decimal(const char *text)
{
    const char *p = text;
    bool has_digit = false;
    if (*p == '+' || *p == '-') p++;
    while (isdigit((unsigned char)*p)) { has_digit = true; p++; }
    if (*p == '.') {
        p++;
        while (isdigit((unsigned char)*p)) { has_digit = true; p++; }
    }
    if (!has_digit) return false;
    if (*p == 'e' || *p == 'E') {
        p++;
        if (*p == '+' || *p == '-') p++;
        if (!isdigit((unsigned char)*p)) return false;
        while (isdigit((unsigned char)*p)) p++;
    }
    return *p == '\0';
}

bool parse_measurement(char *line, int catalog_size, Measurement *measurement)
{
    char *fields[HOURS + 2], *end;
    if (split_csv(line, fields, HOURS + 2) != HOURS + 2) return false;
    errno = 0;
    long id = strtol(fields[0], &end, 10);
    if (errno == ERANGE || end == fields[0] || *end || id < 0 || id >= catalog_size)
        return false;
    measurement->id = (int)id;
    if (strlen(fields[1]) != 10) return false;
    strcpy(measurement->date, fields[1]);
    for (int i = 0; i < HOURS; i++) {
        char *field = fields[i + 2];
        if (!*field) {
            measurement->available[i] = false;
            measurement->values[i] = 0.0;
        } else {
            double value = strtod(field, &end);
            if (!is_decimal(field) || end == field || *end || !isfinite(value))
                return false;
            measurement->available[i] = true;
            measurement->values[i] = value;
        }
    }
    return true;
}

bool is_earlier(const char *date, int hour, const char *other_date, int other_hour)
{
    int comparison = strcmp(date, other_date);
    return comparison < 0 || (comparison == 0 && hour < other_hour);
}

void update_statistics(Statistics *stats, const Measurement *measurement)
{
    stats->seen = true;
    for (int i = 0; i < HOURS; i++) {
        if (!measurement->available[i]) { stats->missing++; continue; }
        double value = measurement->values[i];
        int hour = i + 1;
        if (!stats->present || value < stats->min ||
            (value == stats->min && is_earlier(measurement->date, hour, stats->min_date, stats->min_hour))) {
            stats->min = value;
            strcpy(stats->min_date, measurement->date);
            stats->min_hour = hour;
        }
        if (!stats->present || value > stats->max ||
            (value == stats->max && is_earlier(measurement->date, hour, stats->max_date, stats->max_hour))) {
            stats->max = value;
            strcpy(stats->max_date, measurement->date);
            stats->max_hour = hour;
        }
        stats->present++;
    }
}

// Allocate one reusable block of N lines.
void cell_destroy(cell *block, size_t N)
{
    if (block->lines) {
        for (size_t i = 0; i < N; i++) free(block->lines[i]);
        free(block->lines);
    }
    *block = (cell){0};
}

bool cell_init(cell *block, size_t N)
{
    *block = (cell){0};
    block->lines = calloc(N, sizeof(*block->lines));
    if (!block->lines) return false;
    for (size_t i = 0; i < N; i++) {
        block->lines[i] = malloc(LINE_SIZE);
        if (!block->lines[i]) { cell_destroy(block, N); return false; }
    }
    return true;
}

void swap_cells(cell *a, cell *b)
{
    cell temp = *a;
    *a = *b;
    *b = temp;
}

// Circular buffer monitor
bool buffer_init(BufferMonitor *buffer, size_t B, size_t N)
{
    *buffer = (BufferMonitor){0};
    buffer->capacity = B;
    buffer->slots = calloc(B, sizeof(*buffer->slots));
    if (!buffer->slots) return false;
    for (size_t i = 0; i < B; i++) {
        if (!cell_init(&buffer->slots[i], N)) goto fail_slots;
    }
    if (pthread_mutex_init(&buffer->mutex, NULL)) goto fail_slots;
    if (pthread_cond_init(&buffer->not_empty, NULL)) goto fail_mutex;
    if (pthread_cond_init(&buffer->not_full, NULL)) goto fail_empty;
    return true;
fail_empty:
    pthread_cond_destroy(&buffer->not_empty);
fail_mutex:
    pthread_mutex_destroy(&buffer->mutex);
fail_slots:
    for (size_t i = 0; i < B; i++) cell_destroy(&buffer->slots[i], N);
    free(buffer->slots);
    return false;
}

void buffer_destroy(BufferMonitor *buffer, size_t N)
{
    for (size_t i = 0; i < buffer->capacity; i++) cell_destroy(&buffer->slots[i], N);
    free(buffer->slots);
    pthread_cond_destroy(&buffer->not_full);
    pthread_cond_destroy(&buffer->not_empty);
    pthread_mutex_destroy(&buffer->mutex);
}

bool buffer_put(BufferMonitor *buffer, cell *block)
{
    pthread_mutex_lock(&buffer->mutex);
    while (buffer->count == buffer->capacity && !buffer->closed)
        pthread_cond_wait(&buffer->not_full, &buffer->mutex);
    if (buffer->closed) {
        pthread_mutex_unlock(&buffer->mutex);
        return false;
    }
    swap_cells(block, &buffer->slots[buffer->tail]);
    buffer->tail = (buffer->tail + 1) % buffer->capacity;
    buffer->count++;
    pthread_cond_signal(&buffer->not_empty);
    pthread_mutex_unlock(&buffer->mutex);
    return true;
}

bool buffer_get(BufferMonitor *buffer, cell *block)
{
    pthread_mutex_lock(&buffer->mutex);
    while (buffer->count == 0 && !buffer->closed)
        pthread_cond_wait(&buffer->not_empty, &buffer->mutex);
    if (buffer->count == 0) {
        pthread_mutex_unlock(&buffer->mutex);
        return false;
    }
    block->nelems = 0;
    swap_cells(block, &buffer->slots[buffer->head]);
    buffer->head = (buffer->head + 1) % buffer->capacity;
    buffer->count--;
    pthread_cond_signal(&buffer->not_full);
    pthread_mutex_unlock(&buffer->mutex);
    return true;
}

void buffer_close(BufferMonitor *buffer)
{
    pthread_mutex_lock(&buffer->mutex);
    buffer->closed = true;
    pthread_cond_broadcast(&buffer->not_empty);
    pthread_cond_broadcast(&buffer->not_full);
    pthread_mutex_unlock(&buffer->mutex);
}

void update_shared(StatsMonitor *results, const Measurement *measurement)
{
    pthread_mutex_lock(&results->mutex);
    update_statistics(&results->stats[measurement->id], measurement);
    pthread_mutex_unlock(&results->mutex);
}

// Consumers own their extracted block until the next extraction.
void *consumer(void *arg)
{
    ThreadArgs *data = arg;
    data->success = true;
    while (buffer_get(data->buffer, &data->block)) {
        for (size_t i = 0; i < data->block.nelems; i++) {
            Measurement measurement;
            if (!strchr(data->block.lines[i], '\n') ||
                !parse_measurement(data->block.lines[i], data->catalog_size, &measurement)) {
                fprintf(stderr, "Invalid measurement\n");
                data->success = false;
                buffer_close(data->buffer);
                return NULL;
            }
            update_shared(data->results, &measurement);
        }
    }
    return NULL;
}

// The main thread is the only producer.
bool produce(FILE *file, BufferMonitor *buffer, cell *block, size_t N)
{
    for (;;) {
        block->nelems = 0;
        while (block->nelems < N && fgets(block->lines[block->nelems], LINE_SIZE, file))
            block->nelems++;
        if (ferror(file)) { fprintf(stderr, "Error reading measurements\n"); return false; }
        if (block->nelems == 0) return true;
        if (!buffer_put(buffer, block)) return false;
    }
}

bool process_measurements(const char *path, int catalog_size, Statistics *stats,
                          int H, int N, int B)
{
    FILE *file = fopen(path, "r");
    if (!file) { perror(path); return false; }
    char header[LINE_SIZE];
    if (!fgets(header, sizeof(header), file)) {
        fprintf(stderr, "Error reading header\n"); fclose(file); return false;
    }
    BufferMonitor buffer;
    StatsMonitor results = {.stats = stats};
    cell producer_block = {0};
    pthread_t *threads = NULL;
    ThreadArgs *args = NULL;
    bool success = false;
    int created = 0;
    if (!buffer_init(&buffer, B, N)) {
        fprintf(stderr, "Error initializing buffer\n"); fclose(file); return false;
    }
    if (pthread_mutex_init(&results.mutex, NULL)) {
        fprintf(stderr, "Error initializing results mutex\n");
        buffer_destroy(&buffer, N); fclose(file); return false;
    }
    threads = calloc(H, sizeof(*threads));
    args = calloc(H, sizeof(*args));
    if (!threads || !args || !cell_init(&producer_block, N)) {
        fprintf(stderr, "Error allocating blocks or threads\n"); goto cleanup;
    }
    // Allocate all private blocks before starting any thread.
    for (int i = 0; i < H; i++) {
        args[i].buffer = &buffer;
        args[i].results = &results;
        args[i].catalog_size = catalog_size;
        if (!cell_init(&args[i].block, N)) {
            fprintf(stderr, "Error allocating consumer block\n"); goto cleanup;
        }
    }
    for (int i = 0; i < H; i++) {
        if (pthread_create(&threads[i], NULL, consumer, &args[i])) {
            fprintf(stderr, "Error creating thread\n"); goto cleanup;
        }
        created++;
    }
    success = produce(file, &buffer, &producer_block, N);
cleanup:
    // Wake waiting consumers, then wait before freeing any shared resource.
    buffer_close(&buffer);
    for (int i = 0; i < created; i++) {
        pthread_join(threads[i], NULL);
        if (!args[i].success) success = false;
    }
    if (args) {
        for (int i = 0; i < H; i++) cell_destroy(&args[i].block, N);
    }
    cell_destroy(&producer_block, N);
    free(args);
    free(threads);
    pthread_mutex_destroy(&results.mutex);
    buffer_destroy(&buffer, N);
    fclose(file);
    return success;
}

void print_results(const CatalogEntry *catalog, const Statistics *stats, int catalog_size)
{
    printf("ID\tCODI_EOI\tMAGNITUD\tUNIDAD\tMIN\tFECHA_MIN\tHORA_MIN\tMAX\tFECHA_MAX\tHORA_MAX\tPRESENTES\tAUSENTES\n");
    for (int i = 0; i < catalog_size; i++) {
        if (!stats[i].seen) continue;
        printf("%d\t%s\t%s\t%s\t", i, catalog[i].station_code, catalog[i].magnitude, catalog[i].unit);
        if (!stats[i].present) printf("NA\tNA\tNA\tNA\tNA\tNA\t");
        else {
            printf("%.3f\t%s\t%02d\t", stats[i].min, stats[i].min_date, stats[i].min_hour);
            printf("%.3f\t%s\t%02d\t", stats[i].max, stats[i].max_date, stats[i].max_hour);
        }
        printf("%lld\t%lld\n", stats[i].present, stats[i].missing);
    }
}

bool parse_positive(const char *text, int *value)
{
    char *end;
    errno = 0;
    long number = strtol(text, &end, 10);
    if (errno == ERANGE || end == text || *end || number <= 0 || number > INT_MAX)
        return false;
    *value = (int)number;
    return true;
}

int main(int argc, char *argv[])
{
    int H, N, B;
    if (argc != 6 || !parse_positive(argv[3], &H) ||
        !parse_positive(argv[4], &N) || !parse_positive(argv[5], &B)) {
        fprintf(stderr, "Usage: %s <catalog> <measurements> H N B\n", argv[0]);
        return EXIT_FAILURE;
    }
    int catalog_size = 0;
    CatalogEntry *catalog = load_catalog(argv[1], &catalog_size);
    if (!catalog) { fprintf(stderr, "Error loading catalog\n"); return EXIT_FAILURE; }
    Statistics *stats = calloc(catalog_size, sizeof(*stats));
    if (!stats) { fprintf(stderr, "Error allocating statistics\n"); free(catalog); return EXIT_FAILURE; }
    bool success = process_measurements(argv[2], catalog_size, stats, H, N, B);
    if (success) print_results(catalog, stats, catalog_size);
    free(stats);
    free(catalog);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
