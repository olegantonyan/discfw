#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AM_IN 0xffff494eu
#define AM_NO 0xffff4e4fu
#define AM_OK 0xffff4f4bu
#define AM_CK 0xffff434bu
#define AM_BY 0xffff4259u
#define AM_RS 0xffff5253u
#define AM_HDR_LEN 16
#define AM_CK_LEN 36
#define AM_NAME_MAX 64

#define RTP_HDR_LEN 12
#define L24_STEREO 6

struct am_msg {
	uint32_t cmd, protocol, initiator, ssrc;
	char name[AM_NAME_MAX];
	uint8_t count;
	uint64_t ts[3];
};

struct rtp_pkt {
	uint8_t pt;
	bool marker;
	uint16_t seq;
	uint32_t ts, ssrc;
	const uint8_t *payload;
	size_t len;
};

bool am_is(const uint8_t *p, size_t n);
bool am_parse(const uint8_t *p, size_t n, struct am_msg *m);
size_t am_build(const struct am_msg *m, uint8_t *out, size_t len);
uint64_t am_now(void);

bool rtp_parse(const uint8_t *p, size_t n, struct rtp_pkt *r);
void l24_to_s32(const uint8_t *in, int32_t *out, size_t samples);
