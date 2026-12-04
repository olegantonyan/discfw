#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum jb_state { JB_IDLE, JB_BUFFERING, JB_RUNNING };

struct jbuf {
	int32_t *ring;
	size_t alloc, cap, head, fill, target, debt, delay, peak;
	unsigned rate, settle;
	enum jb_state state;
	bool have_seq, timeline, shortfall, peak_seen;
	uint16_t next_seq;
	uint32_t write_ts;
	int64_t level_x16, offset_ppb, slip_acc;
	int32_t slip_ppb;
	uint64_t packets, lost, late, rebases, underruns, rebuffers, overflows, late_dropped, dropped, repeated, resyncs;
};

int jb_start(struct jbuf *j, unsigned rate, unsigned target_ms);
void jb_stop(struct jbuf *j);
void jb_free(struct jbuf *j);
void jb_packet(struct jbuf *j, uint16_t seq, uint32_t ts, const uint8_t *l24, size_t frames);
void jb_take(struct jbuf *j, int32_t *out, size_t frames, size_t delay);
void jb_trim(struct jbuf *j);
void jb_drift(struct jbuf *j);
unsigned jb_ms(const struct jbuf *j, size_t frames);
