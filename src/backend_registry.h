#include <time.h>

typedef struct {
    int id;
    int port;

    bool healthy;

    int consecutive_failures;
    int consecutive_successes;

    struct timespec last_check;
} Backend;