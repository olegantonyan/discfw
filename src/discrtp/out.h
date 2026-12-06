#pragma once
#include <stddef.h>
#include <stdint.h>

struct out;

struct out *out_open(const char *spec, unsigned rate, int ppm);
int out_write(struct out *o, const int32_t *frames, size_t n);
size_t out_delay(struct out *o);
void out_close(struct out *o);
