#include "check.h"
#include "disctrack.h"

#include <math.h>

static void check_track(int n)
{
	struct disctrack t;
	int *solid = calloc((size_t)n, sizeof(int)), stray = 0, missed = 0, off_center = 0;

	CHECK(disctrack_init(&t, n, 105, 44));
	CHECK(t.size == 212 && t.rings >= 1 && t.rings <= TRACK_MAX_RINGS);
	CHECK(t.first[t.rings] >= n && t.first[t.rings] - n <= t.rings + n / 20);
	for (int i = 0; i < t.size * t.size; i++) {
		int x = i % t.size, y = i / t.size;
		struct disctrack_box bx;

		if (t.idx[i] == TRACK_NONE)
			continue;
		if (t.idx[i] >= n) {
			stray++;
			continue;
		}
		bx = t.box[t.idx[i]];
		stray += x < bx.x0 || x > bx.x1 || y < bx.y0 || y > bx.y1;
		if (t.cov[i] >= 200)
			solid[t.idx[i]]++;
	}
	for (int b = 0; b < n; b++) {
		float x, y;

		missed += !solid[b];
		disctrack_point(&t, (float)b, &x, &y);
		off_center += t.idx[(int)y * t.size + (int)x] != b;
	}
	if (stray || missed || off_center)
		fprintf(stderr, "n=%d: %d stray pixels, %d blocks without a solid pixel, %d points off their block\n", n, stray,
			missed, off_center);
	CHECK(!stray && !missed && !off_center);
	if (n > 1) {
		float x0, y0, x1, y1, c = (float)t.size / 2;

		disctrack_point(&t, 0, &x0, &y0);
		disctrack_point(&t, (float)n - 1, &x1, &y1);
		CHECK(hypotf(x0 - c, y0 - c) < hypotf(x1 - c, y1 - c) || t.rings == 1);
	}
	disctrack_free(&t);
	CHECK(!t.idx && !t.cov && !t.body && !t.box);
	free(solid);
}

int main(void)
{
	static const int sizes[] = { 1, 2, 7, 50, 174, 200, 216, 512, 768 };

	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
		check_track(sizes[i]);
	CHECK_DONE();
}
