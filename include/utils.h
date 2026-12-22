#ifndef DISKPULSE_UTILS_H
#define DISKPULSE_UTILS_H

#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>
#include <stdio.h>

bool dp_u64_add(uint64_t a, uint64_t b, uint64_t *result);
bool dp_u64_multiply(uint64_t a, uint64_t b, uint64_t *result);
bool dp_align_up(uint64_t value, uint64_t alignment, uint64_t *result);
bool dp_is_aligned(uint64_t value, uint64_t alignment);
bool dp_is_power_of_two(uint64_t value);
bool dp_alignment_lcm(uint64_t a, uint64_t b, uint64_t *result);
bool dp_parse_u64(const wchar_t *text, uint64_t *result);
bool dp_parse_size(const wchar_t *text, uint64_t *result);
bool dp_directory_syntax(const wchar_t *path, wchar_t drive);
void dp_print_path(const char *label, const wchar_t *path);
bool dp_fprint_path(FILE *stream, const char *label, const wchar_t *path);

/* Deterministic non-cryptographic generator. Unsigned wraparound is intentional. */
uint64_t dp_random_next(uint64_t *state);

#endif
