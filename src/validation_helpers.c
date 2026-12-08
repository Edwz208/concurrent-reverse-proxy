#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <stdbool.h>
#include <time.h>

#include "validation_helpers.h"
#include "constants.h"

bool validate_num_input(const char *str, int min, int max) {
    if (str == NULL) {
        return false;
    }
    char *endptr = NULL;
    errno = 0;
    long val = strtol(str, &endptr, 10);

    // No digits were found at all or extra non-numeric characters after number
    if (endptr == str || *endptr != '\0') {
        return false;
    }

    // Number is out of range for a int or out of the user's required range
    if (errno == ERANGE || 
        val >= INT_MAX || val <= INT_MIN ||
        val <= min || val > max) {
        return false;
    }
    return true;
}

// clock_gettime() usage found and assisted by ChatGPT 
// Better than time() due to no jumps and milisecond precision, needed for jitter and exponential backoff.
long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L);
}