#include "jbuf.h"
#include "proto.h"

#include <stdlib.h>
#include <string.h>

#define MIN_RING_MS 2000
#define SETTLE_S 3
#define EMA_S 10
#define TP_S 60
#define TI_S 600
#define DEADBAND_MS 10
#define RESYNC_PCT 60
#define OFFSET_MAX_PPB 400000
#define SLIP_MAX_PPB 500000
#define PPB 1000000000LL

static size_t ms_frames(unsigned rate, unsigned ms)
{
	return (size_t)rate * ms / 1000;
}

unsigned jb_ms(const struct jbuf *j, size_t frames)
{
	return j->rate ? (unsigned)(frames * 1000 / j->rate) : 0;
}

int jb_start(struct jbuf *j, unsigned rate, unsigned target_ms)
{
	size_t ring_ms = 4 * target_ms > MIN_RING_MS ? 4 * target_ms : MIN_RING_MS, cap = ms_frames(rate, ring_ms);

	if (cap > j->alloc) {
		int32_t *r = realloc(j->ring, cap * 2 * sizeof(int32_t));
		if (!r)
			return -1;
		j->ring = r;
		j->alloc = cap;
	}
	int32_t *ring = j->ring;
	size_t alloc = j->alloc;
	struct jbuf keep = { .packets = j->packets, .lost = j->lost, .late = j->late, .rebases = j->rebases, .underruns = j->underruns,
			     .rebuffers = j->rebuffers, .overflows = j->overflows, .late_dropped = j->late_dropped,
			     .dropped = j->dropped, .repeated = j->repeated, .resyncs = j->resyncs };
	*j = keep;
	j->ring = ring;
	j->alloc = alloc;
	j->cap = cap;
	j->rate = rate;
	j->target = ms_frames(rate, target_ms);
	j->state = JB_BUFFERING;
	return 0;
}

void jb_stop(struct jbuf *j)
{
	j->state = JB_IDLE;
	j->fill = j->debt = 0;
	j->have_seq = j->timeline = false;
	j->settle = 0;
}

void jb_free(struct jbuf *j)
{
	free(j->ring);
	memset(j, 0, sizeof(*j));
}

static void copy_in(struct jbuf *j, const uint8_t *l24, size_t frames)
{
	while (frames) {
		size_t tail = (j->head + j->fill) % j->cap, n = frames < j->cap - tail ? frames : j->cap - tail;
		if (l24) {
			l24_to_s32(l24, j->ring + tail * 2, n * 2);
			l24 += n * L24_STEREO;
		} else {
			memset(j->ring + tail * 2, 0, n * 2 * sizeof(int32_t));
		}
		j->fill += n;
		frames -= n;
	}
}

static void copy_out(struct jbuf *j, int32_t *out, size_t frames)
{
	while (frames) {
		size_t n = frames < j->cap - j->head ? frames : j->cap - j->head;
		memcpy(out, j->ring + j->head * 2, n * 2 * sizeof(int32_t));
		out += n * 2;
		j->head = (j->head + n) % j->cap;
		j->fill -= n;
		frames -= n;
	}
}

static void discard(struct jbuf *j, size_t frames)
{
	frames = frames < j->fill ? frames : j->fill;
	j->head = (j->head + frames) % j->cap;
	j->fill -= frames;
}

static void push(struct jbuf *j, const uint8_t *l24, size_t frames)
{
	size_t late = j->debt < frames ? j->debt : frames;

	j->debt -= late;
	j->late_dropped += late;
	frames -= late;
	if (l24)
		l24 += late * L24_STEREO;
	if (j->fill + frames > j->cap) {
		j->overflows++;
		return;
	}
	copy_in(j, l24, frames);
}

void jb_packet(struct jbuf *j, uint16_t seq, uint32_t ts, const uint8_t *l24, size_t frames)
{
	if (j->state == JB_IDLE || !frames)
		return;
	if (!j->have_seq) {
		j->have_seq = true;
		j->next_seq = seq;
	}
	int16_t ahead = (int16_t)(seq - j->next_seq);
	if (ahead < 0) {
		j->late++;
		return;
	}
	j->lost += ahead;
	j->next_seq = seq + 1;
	j->packets++;
	if (j->timeline) {
		int32_t gap = (int32_t)(ts - j->write_ts);
		if (gap > 0 && (size_t)gap <= j->target) {
			push(j, NULL, gap);
		} else if (gap) {
			j->rebases++;
			j->debt = 0;
		}
	}
	j->timeline = true;
	push(j, l24, frames);
	j->write_ts = ts + frames;
}

void jb_take(struct jbuf *j, int32_t *out, size_t frames, size_t delay)
{
	j->delay = delay;
	if (j->state == JB_BUFFERING && j->fill + delay >= j->target && j->fill >= frames) {
		j->state = JB_RUNNING;
		j->debt = 0;
		j->shortfall = false;
		jb_trim(j);
	}
	if (j->state != JB_RUNNING) {
		memset(out, 0, frames * 2 * sizeof(int32_t));
		return;
	}
	j->slip_acc += (int64_t)j->slip_ppb * (int64_t)frames;
	int slip = j->slip_acc >= PPB ? 1 : j->slip_acc <= -PPB ? -1 : 0;
	j->slip_acc -= slip * PPB;
	size_t want = frames + slip, got = j->fill < want ? j->fill : want;
	copy_out(j, out, got);
	if (slip < 0 && got == want) {
		out[want * 2] = out[want * 2 - 2];
		out[want * 2 + 1] = out[want * 2 - 1];
		got = frames;
		j->repeated++;
	} else if (slip > 0 && got == want) {
		j->dropped++;
	}
	got = got < frames ? got : frames;
	memset(out + got * 2, 0, (frames - got) * 2 * sizeof(int32_t));
	if (got < frames) {
		j->debt += frames - got;
		j->underruns += !j->shortfall;
		j->shortfall = true;
		if (j->debt > j->target) {
			j->state = JB_BUFFERING;
			j->debt = 0;
			j->rebuffers++;
			j->settle = 0;
		}
	} else {
		j->shortfall = false;
	}
	if (j->fill + delay > j->peak)
		j->peak = j->fill + delay;
	j->peak_seen = true;
}

void jb_trim(struct jbuf *j)
{
	if (j->fill + j->delay > j->target)
		discard(j, j->fill + j->delay - j->target);
}

static int64_t clamp(int64_t v, int64_t lim)
{
	return v > lim ? lim : v < -lim ? -lim : v;
}

void jb_drift(struct jbuf *j)
{
	bool running = j->state == JB_RUNNING && j->peak_seen;
	int64_t peak = running ? (int64_t)j->peak : 0, error, band, p;

	j->peak = 0;
	j->peak_seen = false;
	j->settle = running ? j->settle + 1 : 0;
	if (j->settle <= SETTLE_S) {
		j->level_x16 = peak * 16;
		return;
	}
	j->level_x16 += (peak * 16 - j->level_x16) / EMA_S;
	error = j->level_x16 / 16 - (int64_t)j->target;
	if (error > (int64_t)j->target * RESYNC_PCT / 100) {
		jb_trim(j);
		j->resyncs++;
		j->settle = 0;
		return;
	}
	band = (int64_t)ms_frames(j->rate, DEADBAND_MS);
	error = error > band ? error - band : error < -band ? error + band : 0;
	p = error * PPB / ((int64_t)TP_S * j->rate);
	j->offset_ppb = clamp(j->offset_ppb + p / TI_S, OFFSET_MAX_PPB);
	j->slip_ppb = (int32_t)clamp(j->offset_ppb + p, SLIP_MAX_PPB);
}
