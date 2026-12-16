#ifndef NVS_H
#define NVS_H

#include <stdbool.h>
#include <stddef.h>

#define NVS_NAMESPACE "config"

bool nvs_init(void);
bool nvs_load_blob(const char *key, void *buf, size_t *size);
bool nvs_save_blob(const char *key, const void *data, size_t size);

#endif
