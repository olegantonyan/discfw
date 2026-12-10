#include "disctrack.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GAP 1.5f
#define ASPECT 6.0f
#define MIN_PITCH 3.5f
#define TAU 6.28318531f

static float clamp01(float v)
{
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

static float ring_r(const struct disctrack *t, int j)
{
	return t->r0 + t->pitch * ((float)j + 0.5f);
}

static void layout(struct disctrack *t, float r1)
{
	float best = INFINITY, total = 0, len;
	int sum;

	for (int m = 1; m <= TRACK_MAX_RINGS && (r1 - t->r0) / (float)m >= MIN_PITCH; m++) {
		float p = (r1 - t->r0) / (float)m, c = 0, score;

		for (int j = 0; j < m; j++)
			c += TAU * (t->r0 + p * ((float)j + 0.5f));
		score = fabsf(logf(c / (float)t->n / p / ASPECT));
		if (score < best) {
			best = score;
			t->rings = m;
		}
	}
	t->pitch = (r1 - t->r0) / (float)t->rings;
	for (int j = 0; j < t->rings; j++)
		total += TAU * ring_r(t, j);
	for (len = total / (float)t->n;; len *= 0.99f) {
		sum = 0;
		for (int j = 0; j < t->rings; j++) {
			t->first[j] = sum;
			t->segs[j] = (int)(TAU * ring_r(t, j) / len);
			sum += t->segs[j];
		}
		if (sum >= t->n)
			break;
	}
	t->first[t->rings] = sum;
}

static int block_at(const struct disctrack *t, float dx, float dy, float r, float *cov)
{
	int j = (int)floorf((r - t->r0) / t->pitch), k;
	float lo, hi, seg, th, along;

	*cov = 0;
	if (j < 0 || j >= t->rings || !t->segs[j])
		return TRACK_NONE;
	lo = t->r0 + (float)j * t->pitch + GAP / 2;
	hi = lo + t->pitch - GAP;
	seg = TAU / (float)t->segs[j];
	th = atan2f(dx, -dy);
	if (th < 0)
		th += TAU;
	k = (int)(th / seg);
	if (k >= t->segs[j])
		k = t->segs[j] - 1;
	if (t->first[j] + k >= t->n)
		return TRACK_NONE;
	along = fminf(th - (float)k * seg, (float)(k + 1) * seg - th) * r - GAP / 2;
	*cov = fminf(clamp01(fminf(r - lo, hi - r) + 0.5f), clamp01(along + 0.5f));
	return *cov > 0 ? t->first[j] + k : TRACK_NONE;
}

bool disctrack_init(struct disctrack *t, int n, int outer_r, int hub_r)
{
	size_t px;
	float c;

	memset(t, 0, sizeof(*t));
	t->n = n < 1 ? 1 : n >= TRACK_NONE ? TRACK_NONE - 1 : n;
	t->size = 2 * outer_r + 2;
	t->r0 = (float)hub_r + 4;
	px = (size_t)t->size * (size_t)t->size;
	t->idx = malloc(px * sizeof(*t->idx));
	t->cov = malloc(px);
	t->body = malloc(px);
	t->box = malloc((size_t)t->n * sizeof(*t->box));
	if (!t->idx || !t->cov || !t->body || !t->box) {
		disctrack_free(t);
		return false;
	}
	layout(t, (float)outer_r - 3);
	for (int b = 0; b < t->n; b++)
		t->box[b] = (struct disctrack_box){ INT16_MAX, INT16_MAX, -1, -1 };
	c = (float)t->size / 2;
	for (int y = 0; y < t->size; y++)
		for (int x = 0; x < t->size; x++) {
			size_t i = (size_t)y * (size_t)t->size + (size_t)x;
			float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c, r = sqrtf(dx * dx + dy * dy), cov;

			t->body[i] = (uint8_t)lrintf(clamp01(fminf(r - (float)hub_r, (float)outer_r - r) + 0.5f) * 255);
			int b = block_at(t, dx, dy, r, &cov);
			struct disctrack_box *bx = &t->box[b == TRACK_NONE ? 0 : b];

			t->idx[i] = (uint16_t)b;
			t->cov[i] = (uint8_t)lrintf(cov * 255);
			if (b == TRACK_NONE)
				continue;
			bx->x0 = (int16_t)(x < bx->x0 ? x : bx->x0);
			bx->y0 = (int16_t)(y < bx->y0 ? y : bx->y0);
			bx->x1 = (int16_t)(x > bx->x1 ? x : bx->x1);
			bx->y1 = (int16_t)(y > bx->y1 ? y : bx->y1);
		}
	return true;
}

void disctrack_free(struct disctrack *t)
{
	free(t->idx);
	free(t->cov);
	free(t->body);
	free(t->box);
	memset(t, 0, sizeof(*t));
}

void disctrack_point(const struct disctrack *t, float pos, float *x, float *y)
{
	int j = 0;
	float th, r, c = (float)t->size / 2;

	if (pos < 0)
		pos = 0;
	if (pos > (float)t->n - 1)
		pos = (float)t->n - 1;
	while (j + 1 < t->rings && pos >= (float)t->first[j + 1])
		j++;
	r = ring_r(t, j);
	th = (pos - (float)t->first[j] + 0.5f) * TAU / (float)t->segs[j];
	*x = c + r * sinf(th);
	*y = c - r * cosf(th);
}
