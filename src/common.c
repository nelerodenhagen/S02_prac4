#include "common.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Keep empty fields, including H24 when the last character is a comma. */
static bool split_csv(char *line, char **fields, int expected)
{
    char *end = strchr(line, '\n');
    if (!end)
        return false;
    if (end > line && end[-1] == '\r')
        --end;
    *end = '\0';
    fields[0] = line;
    int count = 1;
    for (char *p = line; *p; ++p)
    {
        if (*p != ',')
            continue;
        if (count == expected)
            return false;
        *p = '\0';
        fields[count++] = p + 1;
    }
    return count == expected;
}

static bool parse_integer(const char *text, int *value)
{
    char *end;
    errno = 0;
    if (isspace((unsigned char)*text))
        return false;
    long n = strtol(text, &end, 10);
    if (errno || end == text || *end || n < 0 || n > INT_MAX)
        return false;
    *value = (int)n;
    return true;
}

bool parse_positive(const char *text, int *value)
{
    return parse_integer(text, value) && *value > 0;
}

CatalogEntry *load_catalog(const char *path, int *size)
{
    FILE *file = fopen(path, "r");
    if (!file)
    {
        perror(path);
        return NULL;
    }
    CatalogEntry *catalog = NULL;
    char line[LINE_SIZE], *fields[6];
    int count = 0;
    if (!fgets(line, sizeof line, file))
        goto fail;
    while (fgets(line, sizeof line, file))
    {
        if (count == INT_MAX)
            goto fail;
        ++count;
    }
    if (ferror(file) || !count || fseek(file, 0, SEEK_SET) ||
        !fgets(line, sizeof line, file))
        goto fail;

    catalog = calloc(count, sizeof *catalog);
    if (!catalog)
        goto fail;
    for (int i = 0; i < count; ++i)
    {
        int id;
        if (!fgets(line, sizeof line, file) || !split_csv(line, fields, 6) ||
            !parse_integer(fields[0], &id) || id >= count || catalog[id].loaded)
            goto fail;
        /* Each destination fits an entire input line, including the NUL. */
        strcpy(catalog[id].station_code, fields[1]);
        strcpy(catalog[id].magnitude, fields[3]);
        strcpy(catalog[id].unit, fields[5]);
        catalog[id].loaded = true;
    }
    fclose(file);
    *size = count;
    return catalog;
fail:
    fprintf(stderr, "Cannot load catalog %s (format, read or memory error)\n", path);
    free(catalog);
    fclose(file);
    return NULL;
}

/* Decimal notation with optional sign, fraction and base-10 exponent.
   strtod alone also accepts hexadecimal numbers, infinity and NaN. */
static bool is_decimal(const char *p)
{
    if (*p == '+' || *p == '-')
        ++p;
    const char *start = p;
    while (isdigit((unsigned char)*p))
        ++p;
    bool digits = p != start;
    if (*p == '.')
    {
        start = ++p;
        while (isdigit((unsigned char)*p))
            ++p;
        digits = digits || p != start;
    }
    if (!digits)
        return false;
    if (*p == 'e' || *p == 'E')
    {
        ++p;
        if (*p == '+' || *p == '-')
            ++p;
        if (!isdigit((unsigned char)*p))
            return false;
        while (isdigit((unsigned char)*p))
            ++p;
    }
    return *p == '\0';
}

bool parse_measurement(char *line, int size, Measurement *m)
{
    char *fields[HOURS + 2];
    if (!split_csv(line, fields, HOURS + 2) ||
        !parse_integer(fields[0], &m->id) || m->id >= size ||
        strlen(fields[1]) != 10)
        return false;
    strcpy(m->date, fields[1]);
    for (int i = 0; i < HOURS; ++i)
    {
        char *field = fields[i + 2], *end;
        m->available[i] = *field != '\0';
        if (!m->available[i])
            continue;
        if (!is_decimal(field))
            return false;
        m->values[i] = strtod(field, &end);
        if (*end || !isfinite(m->values[i]))
            return false;
    }
    return true;
}

/* ISO dates sort chronologically. Hour 24 belongs to the original day. */
static bool is_earlier(const char *date, int hour, const char *other, int h)
{
    int order = strcmp(date, other);
    return order < 0 || (order == 0 && hour < h);
}

void update_statistics(Statistics *s, const Measurement *m)
{
    s->seen = true;
    for (int i = 0; i < HOURS; ++i)
    {
        if (!m->available[i])
        {
            ++s->missing;
            continue;
        }
        double x = m->values[i];
        int h = i + 1;
        if (!s->present || x < s->min ||
            (x == s->min && is_earlier(m->date, h, s->min_date, s->min_hour)))
        {
            s->min = x;
            strcpy(s->min_date, m->date);
            s->min_hour = h;
        }
        if (!s->present || x > s->max ||
            (x == s->max && is_earlier(m->date, h, s->max_date, s->max_hour)))
        {
            s->max = x;
            strcpy(s->max_date, m->date);
            s->max_hour = h;
        }
        ++s->present;
    }
}

void print_results(const CatalogEntry *catalog, const Statistics *stats, int size)
{
    puts("ID\tCODI_EOI\tMAGNITUD\tUNIDAD\tMIN\tFECHA_MIN\tHORA_MIN\t"
         "MAX\tFECHA_MAX\tHORA_MAX\tPRESENTES\tAUSENTES");
    for (int i = 0; i < size; ++i)
    {
        const Statistics *s = &stats[i];
        if (!s->seen)
            continue;
        printf("%d\t%s\t%s\t%s\t", i, catalog[i].station_code,
               catalog[i].magnitude, catalog[i].unit);
        if (s->present)
            printf("%.3f\t%s\t%02d\t%.3f\t%s\t%02d\t", s->min, s->min_date,
                   s->min_hour, s->max, s->max_date, s->max_hour);
        else
            printf("NA\tNA\tNA\tNA\tNA\tNA\t");
        printf("%lld\t%lld\n", s->present, s->missing);
    }
}

int run_analysis(int argc, char **argv, int required, Processor process)
{
    Config cfg = {1, 1, 1};
    if (argc != required ||
        (required >= 5 && (!parse_positive(argv[3], &cfg.H) ||
                           !parse_positive(argv[4], &cfg.N))) ||
        (required == 6 && !parse_positive(argv[5], &cfg.B)))
    {
        fprintf(stderr, "Usage: %s catalogo.csv XVPCA.csv%s\n", argv[0],
                required == 3 ? "" : required == 5 ? " H N"
                                                   : " H N B");
        return EXIT_FAILURE;
    }
    int size;
    CatalogEntry *catalog = load_catalog(argv[1], &size);
    if (!catalog)
        return EXIT_FAILURE;
    Statistics *stats = calloc(size, sizeof *stats);
    FILE *file = fopen(argv[2], "r");
    char header[LINE_SIZE];
    bool ok = false;
    if (!file)
        perror(argv[2]);
    else if (!stats)
        fprintf(stderr, "Cannot allocate statistics\n");
    else if (!fgets(header, sizeof header, file) || !strchr(header, '\n'))
        fprintf(stderr, "Error reading header\n");
    else if (process(file, size, stats, cfg))
    {
        print_results(catalog, stats, size);
        ok = fflush(stdout) == 0 && !ferror(stdout);
        if (!ok)
            fprintf(stderr, "Output error\n");
    }
    if (file)
        fclose(file);
    free(stats);
    free(catalog);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}