#ifndef DISCTRACK_H
#define DISCTRACK_H

#include <stdbool.h>
#include <stdint.h>

#define TRACK_NONE 0xffff
#define TRACK_MAX_RINGS 32

struct disctrack_box {
	int16_t x0, y0, x1, y1;
};

struct disctrack {
	int n, size, rings;
	float r0, pitch;
	int first[TRACK_MAX_RINGS + 1], segs[TRACK_MAX_RINGS];
	uint16_t *idx;
	uint8_t *cov, *body;
	struct disctrack_box *box;
};

bool disctrack_init(struct disctrack *t, int n, int outer_r, int hub_r);
void disctrack_free(struct disctrack *t);
void disctrack_point(const struct disctrack *t, float pos, float *x, float *y);

#endif
