#pragma once
#include <stddef.h>
#include <stdint.h>

void   url_encode(const char *in, char *out, size_t out_sz);
void   base64_encode(const char *in, char *out, size_t out_sz);
void   html_to_text(const char *in, char *out, size_t out_sz);
int    read_file(const char *path, uint8_t **out, size_t *len, size_t max);
int    write_file(const char *path, const void *data, size_t len);
void   make_dirs(const char *path);
uint32_t rng_u32(void);
int    has_image_ext(const char *name);
long   days_from_civil(int y, int m, int d);
void   civil_from_days(long z, int *y, int *m, int *d);
