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

/* One contiguous allocation per block. Each line has exactly LINE_SIZE bytes. */
typedef struct
{
    size_t nelems;
    char (*lines)[LINE_SIZE];
} cell;

typedef struct
{
    cell *slots;
    size_t capacity, head, tail, count;
    bool closed;
    pthread_mutex_t mutex;
    pthread_cond_t not_empty, not_full;
} BufferMonitor;

typedef struct
{
    BufferMonitor *buffer;
    StatsMonitor *results;
    int catalog_size;
    cell block;
    bool success;
} ThreadArgs;

static void swap_cells(cell *a, cell *b)
{
    cell tmp = *a;
    *a = *b;
    *b = tmp;
}

static bool buffer_init(BufferMonitor *b, size_t B, size_t N)
{
    *b = (BufferMonitor){.capacity = B};
    b->slots = calloc(B, sizeof *b->slots);
    if (!b->slots)
        return false;
    size_t allocated = 0;
    while (allocated < B)
    {
        cell *slot = &b->slots[allocated];
        slot->lines = calloc(N, sizeof *slot->lines);
        if (!slot->lines)
            goto fail_slots;
        ++allocated;
    }
    if (pthread_mutex_init(&b->mutex, NULL))
        goto fail_slots;
    if (pthread_cond_init(&b->not_empty, NULL))
        goto fail_mutex;
    if (pthread_cond_init(&b->not_full, NULL))
        goto fail_empty;
    return true;

fail_empty:
    pthread_cond_destroy(&b->not_empty);
fail_mutex:
    pthread_mutex_destroy(&b->mutex);
fail_slots:
    while (allocated)
        free(b->slots[--allocated].lines);
    free(b->slots);
    return false;
}

/* Called only after joining all consumers. Free the current owners' blocks. */
static void buffer_destroy(BufferMonitor *b)
{
    for (size_t i = 0; i < b->capacity; ++i)
        free(b->slots[i].lines);
    free(b->slots);
    pthread_cond_destroy(&b->not_full);
    pthread_cond_destroy(&b->not_empty);
    pthread_mutex_destroy(&b->mutex);
}

/* Under the mutex, count stays in [0, capacity]. Each insertion makes one
   block available and gives the producer an empty block for its next read. */
static bool buffer_put(BufferMonitor *b, cell *block)
{
    pthread_mutex_lock(&b->mutex);
    while (b->count == b->capacity && !b->closed)
        pthread_cond_wait(&b->not_full, &b->mutex);
    if (b->closed)
    {
        pthread_mutex_unlock(&b->mutex);
        return false;
    }
    swap_cells(block, &b->slots[b->tail]);
    b->tail = (b->tail + 1) % b->capacity;
    ++b->count;
    pthread_cond_signal(&b->not_empty);
    pthread_mutex_unlock(&b->mutex);
    return true;
}

static bool buffer_get(BufferMonitor *b, cell *block)
{
    pthread_mutex_lock(&b->mutex);
    while (!b->count && !b->closed)
        pthread_cond_wait(&b->not_empty, &b->mutex);
    /* Even after closure, consumers drain every pending block. */
    if (!b->count)
    {
        pthread_mutex_unlock(&b->mutex);
        return false;
    }
    block->nelems = 0;
    swap_cells(block, &b->slots[b->head]);
    b->head = (b->head + 1) % b->capacity;
    --b->count;
    pthread_cond_signal(&b->not_full);
    pthread_mutex_unlock(&b->mutex);
    return true;
}

static void buffer_close(BufferMonitor *b)
{
    pthread_mutex_lock(&b->mutex);
    b->closed = true;
    pthread_cond_broadcast(&b->not_empty);
    /* A consumer reporting an error may also need to wake the producer. */
    pthread_cond_broadcast(&b->not_full);
    pthread_mutex_unlock(&b->mutex);
}

static void *consumer(void *arg)
{
    ThreadArgs *data = arg;
    cell *block = &data->block;
    while (buffer_get(data->buffer, block))
    {
        for (size_t i = 0; i < block->nelems; ++i)
        {
            Measurement m;
            if (!parse_measurement(block->lines[i], data->catalog_size, &m))
            {
                fprintf(stderr, "Invalid measurement\n");
                buffer_close(data->buffer);
                return NULL;
            }
            update_shared(data->results, &m);
        }
    }
    data->success = true;
    return NULL;
}

static bool produce(FILE *file, BufferMonitor *buffer, cell *block, size_t N)
{
    for (;;)
    {
        block->nelems = 0;
        while (block->nelems < N && fgets(block->lines[block->nelems], LINE_SIZE, file))
            ++block->nelems;
        if (ferror(file))
        {
            fprintf(stderr, "Input error\n");
            return false;
        }
        if (!block->nelems)
            return true;
        if (!buffer_put(buffer, block))
            return false;
    }
}

static bool process_measurements(FILE *file, int size, Statistics *stats, Config cfg)
{
    BufferMonitor buffer;
    if (!buffer_init(&buffer, cfg.B, cfg.N))
    {
        fprintf(stderr, "Cannot initialize buffer\n");
        return false;
    }
    StatsMonitor results = {.stats = stats, .mutex = PTHREAD_MUTEX_INITIALIZER};
    pthread_t *threads = calloc(cfg.H, sizeof *threads);
    ThreadArgs *args = calloc(cfg.H, sizeof *args);
    cell producer = {.lines = calloc(cfg.N, sizeof *producer.lines)};
    int created = 0;
    bool ok = false;
    if (!threads || !args || !producer.lines)
    {
        fprintf(stderr, "Cannot allocate producer or thread data\n");
        goto cleanup;
    }
    for (int i = 0; i < cfg.H; ++i)
    {
        args[i].buffer = &buffer;
        args[i].results = &results;
        args[i].catalog_size = size;
        args[i].block.lines = calloc(cfg.N, sizeof *args[i].block.lines);
        if (!args[i].block.lines)
        {
            fprintf(stderr, "Cannot allocate consumer block\n");
            goto cleanup;
        }
        int error = pthread_create(&threads[i], NULL, consumer, &args[i]);
        if (error)
        {
            fprintf(stderr, "pthread_create: %s\n", strerror(error));
            free(args[i].block.lines);
            goto cleanup;
        }
        ++created;
    }
    /* The main thread is the sole producer. H counts consumers only. */
    ok = produce(file, &buffer, &producer, cfg.N);

cleanup:
    buffer_close(&buffer);
    for (int i = 0; i < created; ++i)
    {
        join_worker(threads[i]);
        if (!args[i].success)
            ok = false;
        free(args[i].block.lines);
    }
    free(producer.lines);
    free(args);
    free(threads);
    pthread_mutex_destroy(&results.mutex);
    buffer_destroy(&buffer);
    return ok;
}

int main(int argc, char **argv)
{
    return run_analysis(argc, argv, 6, process_measurements);
}