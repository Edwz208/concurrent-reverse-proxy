#ifndef VALIDATION_HELPERS_H
#define VALIDATION_HELPERS_H

#include <stdbool.h>

/**
 * @brief Ensures string is an integer within min and max.
 * 
 * @param str The char buffer to convert to int.
 * @param min The minimum integer value it must be > than.
 * @param max The maximum integer value it must be <= to.
 * 
 * @note Preconditions:
 * - str must be a null-terminated string.
 * 
 * @return Whether the string can be converted to an integer or not.
 */
bool validate_num_input(const char *str, int min, int max);

#endif