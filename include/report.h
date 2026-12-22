#ifndef DISKPULSE_REPORT_H
#define DISKPULSE_REPORT_H

#include "suite.h"

#define DP_EXPORT_CAPACITY ((size_t)1048576)
/* Pure bounded serialization. No export files are opened; no paths/usernames,
 * environment data, device serial numbers or arbitrary error strings exported. */
bool dp_report_serialize(const dp_suite_report *report, dp_output_format format,
                         char *buffer, size_t capacity, size_t *length);
bool dp_report_print(const dp_suite_report *report, FILE *output);

#endif
