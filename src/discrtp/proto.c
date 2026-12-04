#include "proto.h"

#include <string.h>
#include <time.h>

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint8_t *wr32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
	return p + 4;
}

bool am_is(const uint8_t *p, size_t n)
{
	return n >= 4 && p[0] == 0xff && p[1] == 0xff;
}

bool am_parse(const uint8_t *p, size_t n, struct am_msg *m)
{
	memset(m, 0, sizeof(*m));
	if (!am_is(p, n))
		return false;
	m->cmd = rd32(p);
	if (m->cmd == AM_CK) {
		if (n < AM_CK_LEN)
			return false;
		m->ssrc = rd32(p + 4);
		m->count = p[8];
		for (int i = 0; i < 3; i++)
			m->ts[i] = (uint64_t)rd32(p + 12 + 8 * i) << 32 | rd32(p + 16 + 8 * i);
		return true;
	}
	if (m->cmd != AM_IN && m->cmd != AM_OK && m->cmd != AM_NO && m->cmd != AM_BY)
		return false;
	if (n < AM_HDR_LEN)
		return false;
	m->protocol = rd32(p + 4);
	m->initiator = rd32(p + 8);
	m->ssrc = rd32(p + 12);
	size_t name = n - AM_HDR_LEN < sizeof(m->name) - 1 ? n - AM_HDR_LEN : sizeof(m->name) - 1;
	memcpy(m->name, p + AM_HDR_LEN, name);
	m->name[name] = 0;
	return true;
}

size_t am_build(const struct am_msg *m, uint8_t *out, size_t len)
{
	uint8_t *p = out;

	if (m->cmd == AM_CK) {
		if (len < AM_CK_LEN)
			return 0;
		p = wr32(wr32(p, m->cmd), m->ssrc);
		*p++ = m->count;
		*p++ = 0;
		*p++ = 0;
		*p++ = 0;
		for (int i = 0; i < 3; i++)
			p = wr32(wr32(p, m->ts[i] >> 32), (uint32_t)m->ts[i]);
		return AM_CK_LEN;
	}
	size_t name = strlen(m->name) + 1;
	if (m->cmd == AM_BY)
		name = 0;
	if (len < AM_HDR_LEN + name)
		return 0;
	p = wr32(wr32(wr32(wr32(p, m->cmd), m->protocol), m->initiator), m->ssrc);
	memcpy(p, m->name, name);
	return AM_HDR_LEN + name;
}

uint64_t am_now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec) / 10000;
}

bool rtp_parse(const uint8_t *p, size_t n, struct rtp_pkt *r)
{
	size_t hdr, pad = 0;

	if (n < RTP_HDR_LEN || p[0] >> 6 != 2)
		return false;
	hdr = RTP_HDR_LEN + 4 * (p[0] & 0x0f);
	if (p[0] & 0x10) {
		if (n < hdr + 4)
			return false;
		hdr += 4 + 4 * ((size_t)p[hdr + 2] << 8 | p[hdr + 3]);
	}
	if (p[0] & 0x20)
		pad = p[n - 1];
	if (n < hdr + pad)
		return false;
	r->marker = p[1] & 0x80;
	r->pt = p[1] & 0x7f;
	r->seq = (uint16_t)(p[2] << 8 | p[3]);
	r->ts = rd32(p + 4);
	r->ssrc = rd32(p + 8);
	r->payload = p + hdr;
	r->len = n - hdr - pad;
	return true;
}

void l24_to_s32(const uint8_t *in, int32_t *out, size_t samples)
{
	for (size_t i = 0; i < samples; i++, in += 3)
		out[i] = (int32_t)((uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8);
}
