#include "common.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct
{
    Statistics *stats;
    pthread_mutex_t mutex;
} StatsMonitor;

/* Parsing is private. Lock only for the shared update of one row. */
static void update_shared(StatsMonitor *results, const Measurement *m)
{
    pthread_mutex_lock(&results->mutex);
    update_statistics(&results->stats[m->id], m);
    pthread_mutex_unlock(&results->mutex);
}

static void join_worker(pthread_t thread)
{
    int error = pthread_join(thread, NULL);
    if (error)
    {
        /* Without a successful join we cannot safely release shared storage. */
        fprintf(stderr, "pthread_join: %s\n", strerror(error));
        exit(EXIT_FAILURE);
    }
}

typedef struct
{
    FILE *file;
    pthread_mutex_t mutex;
} FileMonitor;

typedef struct
{
    FileMonitor *reader;
    StatsMonitor *results;
    int catalog_size, N;
    bool success;
} ThreadArgs;

/* One lock covers all N reads so a block always contains consecutive rows. */
static int read_block(FileMonitor *reader, char block[][LINE_SIZE], int N)
{
    int count = 0;
    pthread_mutex_lock(&reader->mutex);
    while (count < N && fgets(block[count], LINE_SIZE, reader->file))
        ++count;
    if (ferror(reader->file))
        count = -1;
    pthread_mutex_unlock(&reader->mutex);
    return count;
}

static void *worker(void *arg)
{
    ThreadArgs *data = arg;
    char (*block)[LINE_SIZE] = calloc(data->N, sizeof *block);
    if (!block)
    {
        fprintf(stderr, "Cannot allocate private block\n");
        return NULL;
    }
    for (;;)
    {
        int count = read_block(data->reader, block, data->N);
        if (count <= 0)
        {
            if (count < 0)
                fprintf(stderr, "Input error\n");
            data->success = count == 0;
            break;
        }
        /* The file mutex has already been released. */
        for (int i = 0; i < count; ++i)
        {
            Measurement m;
            if (!parse_measurement(block[i], data->catalog_size, &m))
            {
                fprintf(stderr, "Invalid measurement\n");
                free(block);
                return NULL;
            }
            update_shared(data->results, &m);
        }
    }
    free(block);
    return NULL;
}

static bool process_measurements(FILE *file, int size, Statistics *stats, Config cfg)
{
    FileMonitor reader = {.file = file, .mutex = PTHREAD_MUTEX_INITIALIZER};
    StatsMonitor results = {.stats = stats, .mutex = PTHREAD_MUTEX_INITIALIZER};
    pthread_t *threads = calloc(cfg.H, sizeof *threads);
    ThreadArgs *args = calloc(cfg.H, sizeof *args);
    int created = 0;
    if (!threads || !args)
        fprintf(stderr, "Cannot allocate worker data\n");
    else
    {
        for (int i = 0; i < cfg.H; ++i)
        {
            args[i] = (ThreadArgs){&reader, &results, size, cfg.N, false};
            int error = pthread_create(&threads[i], NULL, worker, &args[i]);
            if (error)
            {
                fprintf(stderr, "pthread_create: %s\n", strerror(error));
                break;
            }
            ++created;
        }
    }
    bool ok = created == cfg.H;
    for (int i = 0; i < created; ++i)
    {
        join_worker(threads[i]);
        if (!args[i].success)
            ok = false;
    }
    free(args);
    free(threads);
    pthread_mutex_destroy(&results.mutex);
    pthread_mutex_destroy(&reader.mutex);
    return ok;
}

int main(int argc, char **argv)
{
    return run_analysis(argc, argv, 5, process_measurements);
}
