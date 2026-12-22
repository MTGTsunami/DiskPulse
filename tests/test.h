#ifndef DISKPULSE_TEST_H
#define DISKPULSE_TEST_H

#include <stdio.h>
#include <stdlib.h>

/* Unlike assert(), checks remain active in Release builds with NDEBUG. */
#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        return EXIT_FAILURE; \
    } \
} while (0)

#endif
