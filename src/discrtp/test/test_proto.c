#include "../../common/test/check.h"
#include "../proto.h"

#include <string.h>
#include <syslog.h>

static void in_layout(void)
{
	static const uint8_t in[] = { 0xff, 0xff, 'I', 'N', 0, 0, 0, 2, 0x11, 0x22, 0x33, 0x44, 0xaa, 0xbb, 0xcc, 0xdd, 'p', 'c', 0 };
	struct am_msg m;
	uint8_t out[64];
	size_t n;

	CHECK(am_is(in, sizeof(in)));
	CHECK(am_parse(in, sizeof(in), &m));
	CHECK(m.cmd == AM_IN && m.protocol == 2 && m.initiator == 0x11223344 && m.ssrc == 0xaabbccdd && !strcmp(m.name, "pc"));
	m.cmd = AM_OK;
	m.ssrc = 0x01020304;
	snprintf(m.name, sizeof(m.name), "Disc 48 kHz");
	n = am_build(&m, out, sizeof(out));
	CHECK(n == 16 + 12);
	CHECK(!memcmp(out, "\xff\xffOK\0\0\0\2\x11\x22\x33\x44\x01\x02\x03\x04" "Disc 48 kHz", 28));
	CHECK(out[27] == 0);
	CHECK(!am_parse(in, 12, &m));
}

static void unterminated_name(void)
{
	uint8_t in[16 + 80];
	struct am_msg m;

	memcpy(in, "\xff\xffIN\0\0\0\2\0\0\0\1\0\0\0\2", 16);
	memset(in + 16, 'x', 80);
	CHECK(am_parse(in, sizeof(in), &m));
	CHECK(strlen(m.name) == AM_NAME_MAX - 1);
}

static void by_layout(void)
{
	struct am_msg m = { .cmd = AM_BY, .protocol = 2, .initiator = 7, .ssrc = 9 };
	uint8_t out[32];

	snprintf(m.name, sizeof(m.name), "ignored");
	CHECK(am_build(&m, out, sizeof(out)) == 16);
	CHECK(!memcmp(out, "\xff\xff" "BY\0\0\0\2\0\0\0\7\0\0\0\x09", 16));
}

static void ck_layout(void)
{
	uint8_t in[36] = { 0xff, 0xff, 'C', 'K', 0xde, 0xad, 0xbe, 0xef, 0 };
	struct am_msg m, bad;
	uint8_t out[36];

	in[12] = 0x01;
	in[19] = 0x02;
	CHECK(am_parse(in, sizeof(in), &m));
	CHECK(m.cmd == AM_CK && m.ssrc == 0xdeadbeef && m.count == 0 && m.ts[0] == ((uint64_t)0x01000000 << 32 | 0x02));
	CHECK(!am_parse(in, 35, &bad));
	m.count = 1;
	m.ssrc = 5;
	m.ts[1] = 0x0000000100000002ull;
	CHECK(am_build(&m, out, sizeof(out)) == 36);
	CHECK(out[8] == 1 && out[9] == 0 && out[7] == 5);
	CHECK(!memcmp(out + 12, in + 12, 8));
	CHECK(!memcmp(out + 20, "\0\0\0\1\0\0\0\2", 8));
	CHECK(!memcmp(out + 28, "\0\0\0\0\0\0\0\0", 8));
}

static void unknown_cmd(void)
{
	static const uint8_t rs[] = { 0xff, 0xff, 'R', 'S', 0, 0, 0, 1, 0, 0, 0, 2 };
	struct am_msg m;

	CHECK(!am_parse(rs, sizeof(rs), &m));
	CHECK(!am_is((const uint8_t *)"\x80\x7f", 2));
}

static void rtp_header(void)
{
	uint8_t p[12 + 8 + 4 + 12 + 6 + 2] = { 0x80, 0x7f, 0x12, 0x34, 0xaa, 0xbb, 0xcc, 0xdd, 1, 2, 3, 4 };
	struct rtp_pkt r;

	CHECK(rtp_parse(p, 18, &r));
	CHECK(r.pt == 127 && !r.marker && r.seq == 0x1234 && r.ts == 0xaabbccdd && r.ssrc == 0x01020304 && r.len == 6 && r.payload == p + 12);
	p[0] = 0x80 | 0x02 | 0x10 | 0x20;
	p[1] = 0xe0;
	memset(p + 12, 0, 8);
	p[20] = 0xbe;
	p[21] = 0xde;
	p[22] = 0;
	p[23] = 3;
	p[sizeof(p) - 1] = 2;
	CHECK(rtp_parse(p, sizeof(p), &r));
	CHECK(r.marker && r.pt == 96 && r.payload == p + 12 + 8 + 4 + 12 && r.len == 6);
	p[0] = 0x40;
	CHECK(!rtp_parse(p, sizeof(p), &r));
	CHECK(!rtp_parse(p, 11, &r));
}

static void l24(void)
{
	static const uint8_t in[] = { 0x7f, 0xff, 0xff, 0x80, 0x00, 0x00, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff };
	int32_t out[4];

	l24_to_s32(in, out, 4);
	CHECK(out[0] == 0x7fffff00 && out[1] == (int32_t)0x80000000 && out[2] == 0x100 && out[3] == -256);
}

int main(void)
{
	setlogmask(LOG_MASK(LOG_EMERG));
	in_layout();
	unterminated_name();
	by_layout();
	ck_layout();
	unknown_cmd();
	rtp_header();
	l24();
	CHECK_DONE();
}
