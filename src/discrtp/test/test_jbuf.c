#include "../../common/test/check.h"
#include "../jbuf.h"
#include "../proto.h"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <syslog.h>

#define RATE 48000
#define PKT 206
#define CHUNK 480

static uint32_t sample(uint32_t frame, int ch)
{
	return ((frame + 1) * 2654435761u + ch * 40503u) >> 8;
}

static void packet(uint8_t *out, uint32_t first, size_t frames)
{
	for (size_t f = 0; f < frames; f++)
		for (int ch = 0; ch < 2; ch++) {
			uint32_t v = sample(first + f, ch);
			*out++ = v >> 16;
			*out++ = v >> 8;
			*out++ = v;
		}
}

static int32_t expect(uint32_t frame, int ch)
{
	return (int32_t)(sample(frame, ch) << 8);
}

struct feed {
	struct jbuf j;
	uint32_t ts0;
	uint16_t seq0;
	int32_t out[(CHUNK + 1) * 2];
	int32_t *all;
	size_t nall, cap;
};

static void collect(struct feed *f)
{
	jb_take(&f->j, f->out, CHUNK, 0);
	if (f->nall + CHUNK <= f->cap)
		memcpy(f->all + f->nall * 2, f->out, CHUNK * 2 * sizeof(int32_t));
	f->nall += CHUNK;
}

static void send_pkt(struct feed *f, unsigned k, uint32_t ts_extra, uint16_t seq_extra)
{
	uint8_t p[PKT * L24_STEREO];

	packet(p, k * PKT, PKT);
	jb_packet(&f->j, f->seq0 + k + seq_extra, f->ts0 + k * PKT + ts_extra, p, PKT);
}

static size_t first_audio(const struct feed *f)
{
	for (size_t i = 0; i < f->nall; i++)
		if (f->all[i * 2] || f->all[i * 2 + 1])
			return i;
	return f->nall;
}

static void feed_init(struct feed *f, unsigned target_ms)
{
	static int32_t buf[RATE * 20 * 2];

	memset(f, 0, sizeof(*f));
	f->all = buf;
	f->cap = RATE * 20;
	f->ts0 = 0xfffff000u;
	f->seq0 = 65500;
	jb_start(&f->j, RATE, target_ms);
}

static void run(struct feed *f, unsigned packets, int skip, int swap, int jump_at, uint32_t jump)
{
	double tp = 0;
	unsigned k = 0;

	while (k < packets) {
		while (k < packets && k * (double)PKT <= tp + CHUNK) {
			if (swap >= 0 && (int)k == swap) {
				send_pkt(f, k + 1, 0, 0);
				send_pkt(f, k, 0, 0);
				k += 2;
				continue;
			}
			if ((int)k != skip)
				send_pkt(f, k, jump_at >= 0 && (int)k >= jump_at ? jump : 0, 0);
			k++;
		}
		collect(f);
		tp += CHUNK;
	}
	for (int i = 0; i < 100; i++)
		collect(f);
}

static void exact(void)
{
	struct feed f;
	size_t s, ok = 0;
	uint32_t f0;

	feed_init(&f, 100);
	run(&f, 2000, -1, -1, -1, 0);
	s = first_audio(&f);
	CHECK(s < f.nall);
	for (f0 = 0; f0 < 2000 * PKT && expect(f0, 0) != f.all[s * 2]; f0++)
		;
	for (size_t i = s; i < f.nall && f0 + (i - s) < 2000 * PKT; i++)
		ok += f.all[i * 2] == expect(f0 + (i - s), 0) && f.all[i * 2 + 1] == expect(f0 + (i - s), 1);
	CHECK(ok == 2000 * PKT - f0);
	CHECK(f.j.packets == 2000 && f.j.lost == 0 && f.j.underruns <= 1 && f.j.dropped == 0 && f.j.repeated == 0);
	jb_free(&f.j);
}

static size_t zero_run(const struct feed *f, size_t from)
{
	size_t best = 0, n = 0, end = f->nall;

	while (end > from && !f->all[end * 2 - 2] && !f->all[end * 2 - 1])
		end--;
	for (size_t i = from; i < end; i++) {
		if (!f->all[i * 2] && !f->all[i * 2 + 1]) {
			if (++n > best)
				best = n;
		} else {
			n = 0;
		}
	}
	return best;
}

static void loss(void)
{
	struct feed f;

	feed_init(&f, 100);
	run(&f, 1000, 500, -1, -1, 0);
	CHECK(f.j.lost == 1 && f.j.late == 0);
	CHECK(zero_run(&f, first_audio(&f)) == PKT);
	jb_free(&f.j);
}

static void reorder(void)
{
	struct feed f;

	feed_init(&f, 100);
	run(&f, 1000, -1, 500, -1, 0);
	CHECK(f.j.late == 1 && f.j.lost == 1);
	jb_free(&f.j);
}

static void small_gap(void)
{
	struct feed f;

	feed_init(&f, 100);
	run(&f, 1000, -1, -1, 500, 500);
	CHECK(f.j.rebases == 0);
	CHECK(zero_run(&f, first_audio(&f)) == 500);
	jb_free(&f.j);
}

static void jump(void)
{
	struct feed f;
	size_t s;

	feed_init(&f, 100);
	run(&f, 1000, -1, -1, 500, 1000000);
	CHECK(f.j.rebases == 1);
	s = first_audio(&f);
	CHECK(zero_run(&f, s) == 0);
	jb_free(&f.j);
}

static void idle_ignores(void)
{
	struct jbuf j = { 0 };
	uint8_t p[PKT * L24_STEREO] = { 0 };
	int32_t out[(CHUNK + 1) * 2];

	jb_start(&j, RATE, 100);
	jb_stop(&j);
	jb_packet(&j, 1, 1, p, PKT);
	CHECK(j.packets == 0 && j.fill == 0);
	out[0] = 5;
	jb_take(&j, out, CHUNK, 0);
	CHECK(out[0] == 0);
	jb_free(&j);
}

struct sim {
	double ppm, loss;
	unsigned burst_ms, seconds, stall_at, stall_ms, target_ms;
	size_t delay;
};

struct res {
	uint64_t underruns, rebuffers, resyncs, slips, slips_last, late_dropped;
	double min_ms, max_ms;
};

static uint32_t rnd(void)
{
	static uint32_t s = 12345;

	s = s * 1103515245u + 12345u;
	return s >> 8;
}

static struct res simulate(struct sim s)
{
	static uint8_t p[PKT * L24_STEREO];
	static int32_t out[(CHUNK + 1) * 2];
	struct jbuf j = { 0 };
	struct res r = { .min_ms = 1e9 };
	double prate = RATE * (1 + s.ppm * 1e-6);
	uint64_t k = 0, slips_hour = 0;
	uint64_t takes = (uint64_t)s.seconds * RATE / CHUNK;

	memset(p, 0x11, sizeof(p));
	jb_start(&j, RATE, s.target_ms);
	for (uint64_t m = 0; m < takes; m++) {
		double t = (double)m * CHUNK / RATE;
		for (;;) {
			double g = (double)k * PKT / prate, d = g;
			if (s.burst_ms)
				d = ceil(g * 1000 / s.burst_ms) * s.burst_ms / 1000;
			if (s.stall_ms && g >= s.stall_at && g < s.stall_at + s.stall_ms / 1000.0)
				d = s.stall_at + s.stall_ms / 1000.0;
			if (d > t)
				break;
			if (!s.loss || rnd() % 10000 >= s.loss * 10000)
				jb_packet(&j, (uint16_t)k, (uint32_t)(k * PKT), p, PKT);
			k++;
		}
		jb_take(&j, out, CHUNK, s.delay);
		if ((m + 1) * CHUNK % RATE == 0) {
			jb_drift(&j);
			if (t >= 120 && j.state == JB_RUNNING) {
				double ms = (j.fill + j.delay) * 1000.0 / RATE;
				r.min_ms = ms < r.min_ms ? ms : r.min_ms;
				r.max_ms = ms > r.max_ms ? ms : r.max_ms;
			}
			if (t + 1 >= s.seconds - 3600 && !slips_hour)
				slips_hour = j.dropped + j.repeated + 1;
		}
	}
	r.underruns = j.underruns;
	r.rebuffers = j.rebuffers;
	r.resyncs = j.resyncs;
	r.late_dropped = j.late_dropped;
	r.slips = j.dropped + j.repeated;
	r.slips_last = slips_hour ? r.slips - (slips_hour - 1) : 0;
	if (s.ppm > 0)
		CHECK(j.repeated <= j.dropped / 100);
	if (s.ppm < 0)
		CHECK(j.dropped <= j.repeated / 100);
	jb_free(&j);
	return r;
}

static void report(const char *what, struct res r)
{
	printf("  %-28s underruns %llu rebuffers %llu resyncs %llu slips %llu (last hour %llu) level %.0f..%.0f ms\n", what,
	       (unsigned long long)r.underruns, (unsigned long long)r.rebuffers, (unsigned long long)r.resyncs, (unsigned long long)r.slips,
	       (unsigned long long)r.slips_last, r.min_ms, r.max_ms);
}

static void drift(void)
{
	struct res r;
	double hour = 3600.0 * RATE * 1e-6;

	r = simulate((struct sim){ .seconds = 1800, .target_ms = 250 });
	report("no drift", r);
	CHECK(r.slips == 0 && r.underruns == 0 && r.resyncs == 0);

	r = simulate((struct sim){ .seconds = 1800, .target_ms = 250, .burst_ms = 200, .loss = 0.01 });
	report("no drift, bursts, loss", r);
	CHECK(r.slips < 50 && r.underruns == 0 && r.resyncs == 0);

	r = simulate((struct sim){ .seconds = 1800, .target_ms = 250, .delay = 1920 });
	report("no drift, ALSA delay", r);
	CHECK(r.slips == 0 && r.underruns == 0);

	for (int sign = -1; sign <= 1; sign += 2) {
		r = simulate((struct sim){ .ppm = 300 * sign, .seconds = 3 * 3600, .target_ms = 250, .burst_ms = 200, .loss = 0.01 });
		report(sign > 0 ? "+300 ppm, bursts, loss" : "-300 ppm, bursts, loss", r);
		CHECK(r.underruns == 0 && r.resyncs == 0);
		CHECK(r.min_ms > 20 && r.max_ms < 500);
		CHECK(fabs(r.slips_last - 300 * hour) < 0.1 * 300 * hour);

		r = simulate((struct sim){ .ppm = 50 * sign, .seconds = 3 * 3600, .target_ms = 250 });
		report(sign > 0 ? "+50 ppm" : "-50 ppm", r);
		CHECK(r.underruns == 0 && r.resyncs == 0);
		CHECK(fabs(r.slips_last - 50 * hour) < 0.1 * 50 * hour);
	}
}

static void stall(void)
{
	struct res r = simulate((struct sim){ .seconds = 600, .target_ms = 250, .stall_at = 300, .stall_ms = 1000 });

	report("1 s stall", r);
	CHECK(r.underruns == 1 && r.rebuffers == 1);
	CHECK(r.max_ms < 300);
}

int main(void)
{
	setlogmask(LOG_MASK(LOG_EMERG));
	exact();
	loss();
	reorder();
	small_gap();
	jump();
	idle_ignores();
	drift();
	stall();
	CHECK_DONE();
}
