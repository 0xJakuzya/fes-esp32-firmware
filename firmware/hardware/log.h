#ifndef LOG_H
#define LOG_H

#include <stdbool.h>

#define LOG_CHANNEL         0

// Longer windows make low-frequency pulse measurements less dependent on phase luck.
#define LOG_SAMPLE_COUNT    3000
#define LOG_WINDOW_MS       3000
#define LOG_SAMPLE_DELAY_MS (LOG_WINDOW_MS / LOG_SAMPLE_COUNT)
#define LOG_ZERO_RAW        37
#define LOG_SPIKE_RAW       20400
#define LOG_OUTLIER_MULT    5
#define LOG_MIN_POSITIVE    3
#define LOG_TRIM_PERCENT    10
#define LOG_IDLE_POLL_MS    100

#define LOG_TASK_STACK_SIZE 4096
#define LOG_TASK_PRIORITY   2
#define LOG_TASK_CORE       0

void log_start(void);

bool log_acquire_ina(void);
void log_release_ina(void);

#endif
