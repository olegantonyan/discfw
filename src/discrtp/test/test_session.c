#include "../../common/test/check.h"
#include "../session.h"

#include <arpa/inet.h>
#include <string.h>
#include <syslog.h>

struct sent {
	int port;
	bool ctrl;
	struct sockaddr_in to;
	uint8_t p[128];
	size_t n;
};

static struct sent log_[64];
static int nsent;

static void capture(void *ctx, int port, bool ctrl, const struct sockaddr_in *to, const uint8_t *p, size_t n)
{
	(void)ctx;
	if (nsent < 64) {
		log_[nsent] = (struct sent){ .port = port, .ctrl = ctrl, .to = *to, .n = n };
		memcpy(log_[nsent].p, p, n < 128 ? n : 128);
	}
	nsent++;
}

static struct sockaddr_in addr(const char *ip, int port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };

	inet_pton(AF_INET, ip, &a.sin_addr);
	return a;
}

static size_t am(uint32_t cmd, uint32_t initiator, uint32_t ssrc, const char *name, uint8_t *out)
{
	struct am_msg m = { .cmd = cmd, .protocol = 2, .initiator = initiator, .ssrc = ssrc };

	snprintf(m.name, sizeof(m.name), "%s", name);
	return am_build(&m, out, 128);
}

static size_t ck(uint32_t ssrc, uint8_t count, uint8_t *out)
{
	struct am_msg m = { .cmd = AM_CK, .ssrc = ssrc, .count = count, .ts = { 1234 } };

	return am_build(&m, out, 128);
}

static struct sessions t;

static void setup(void)
{
	sess_init(&t, capture, NULL);
	t.our_ssrc[1] = 0x5eed;
	snprintf(t.our_name[1], sizeof(t.our_name[1]), "Disc 48 kHz");
	nsent = 0;
}

static void handshake(void)
{
	struct sockaddr_in pc_ctrl = addr("192.168.1.20", 40000), pc_data = addr("192.168.1.20", 40001);
	uint8_t b[128];
	struct am_msg m;
	struct sess *s;
	size_t n;

	setup();
	n = am(AM_IN, 0x1111, 0xabcd, "laptop", b);
	sess_amidi(&t, 1, true, &pc_ctrl, b, n, 1000);
	CHECK(nsent == 1 && log_[0].ctrl && log_[0].port == 1 && log_[0].to.sin_port == pc_ctrl.sin_port);
	CHECK(am_parse(log_[0].p, log_[0].n, &m) && m.cmd == AM_OK && m.initiator == 0x1111 && m.ssrc == 0x5eed && !strcmp(m.name, "Disc 48 kHz"));
	CHECK(sess_count(&t) == 1);

	sess_tick(&t, 1200);
	CHECK(nsent == 1);
	sess_tick(&t, 1300);
	CHECK(nsent == 2 && log_[1].ctrl);

	n = am(AM_IN, 0x2222, 0xabcd, "laptop", b);
	sess_amidi(&t, 1, false, &pc_data, b, n, 1350);
	CHECK(nsent == 3 && !log_[2].ctrl && log_[2].to.sin_port == pc_data.sin_port);
	CHECK(am_parse(log_[2].p, log_[2].n, &m) && m.cmd == AM_OK && m.initiator == 0x2222);

	sess_tick(&t, 1650);
	CHECK(nsent == 4 && !log_[3].ctrl);

	n = ck(0xabcd, 0, b);
	sess_amidi(&t, 1, false, &pc_data, b, n, 1700);
	CHECK(nsent == 5 && !log_[4].ctrl && log_[4].n == AM_CK_LEN);
	CHECK(am_parse(log_[4].p, log_[4].n, &m) && m.count == 1 && m.ssrc == 0x5eed && m.ts[0] == 1234 && m.ts[1] != 0);

	n = ck(0xabcd, 2, b);
	sess_amidi(&t, 1, false, &pc_data, b, n, 1750);
	CHECK(nsent == 5);
	for (int64_t now = 1800; now < 4000; now += 50)
		sess_tick(&t, now);
	CHECK(nsent == 5);

	s = sess_rtp(&t, 1, &pc_data, 0xabcd, 4000);
	CHECK(s && !s->adopted && !strcmp(s->name, "laptop"));
	unsigned gen = s->gen;
	CHECK(sess_by_gen(&t, gen) == s);

	n = am(AM_BY, 0x1111, 0xabcd, "", b);
	sess_amidi(&t, 1, true, &pc_ctrl, b, n, 4100);
	CHECK(!sess_by_gen(&t, gen) && sess_count(&t) == 0);
}

static void resend_limit(void)
{
	struct sockaddr_in pc = addr("10.0.0.2", 5000);
	uint8_t b[128];

	setup();
	sess_amidi(&t, 1, true, &pc, b, am(AM_IN, 1, 2, "pc", b), 0);
	for (int64_t now = 0; now < 5000; now += 50)
		sess_tick(&t, now);
	CHECK(nsent == 1 + SESS_TRIES);
}

static void unknown_data_in(void)
{
	struct sockaddr_in pc = addr("10.0.0.2", 5001);
	uint8_t b[128];
	struct am_msg m;

	setup();
	sess_amidi(&t, 1, false, &pc, b, am(AM_IN, 3, 4, "pc", b), 0);
	CHECK(nsent == 1 && am_parse(log_[0].p, log_[0].n, &m) && m.cmd == AM_NO);
	CHECK(sess_count(&t) == 0);
}

static void adopt_and_expire(void)
{
	struct sockaddr_in pc = addr("10.0.0.3", 6001);
	struct sess *s;

	setup();
	s = sess_rtp(&t, 0, &pc, 0x77, 100);
	CHECK(s && s->adopted && !strcmp(s->name, "10.0.0.3"));
	CHECK(sess_rtp(&t, 0, &pc, 0x77, 200) == s);
	sess_tick(&t, 100 + SESS_EXPIRE_MS);
	CHECK(sess_count(&t) == 1);
	sess_tick(&t, 201 + SESS_EXPIRE_MS);
	CHECK(sess_count(&t) == 0);
	CHECK(nsent == 0);
}

static void reconnect_and_peers(void)
{
	struct sockaddr_in a = addr("10.0.0.4", 7000), b2 = addr("10.0.0.5", 7000);
	uint8_t b[128];
	unsigned g1, g2, g3;

	setup();
	sess_amidi(&t, 1, true, &a, b, am(AM_IN, 1, 10, "pc", b), 0);
	g1 = sess_rtp(&t, 1, &a, 10, 10)->gen;
	sess_amidi(&t, 1, true, &a, b, am(AM_IN, 2, 10, "pc", b), 20);
	g2 = sess_rtp(&t, 1, &a, 10, 30)->gen;
	CHECK(g2 > g1 && sess_count(&t) == 1);
	sess_amidi(&t, 1, true, &b2, b, am(AM_IN, 3, 11, "pc", b), 40);
	g3 = sess_rtp(&t, 1, &b2, 11, 50)->gen;
	CHECK(g3 > g2 && sess_count(&t) == 2);
	CHECK(sess_rtp(&t, 1, &a, 11, 60)->adopted);
}

static void table_full(void)
{
	char ip[24];
	struct sockaddr_in a;

	setup();
	for (int i = 0; i < SESS_MAX + 2; i++) {
		snprintf(ip, sizeof(ip), "10.0.1.%d", i + 1);
		a = addr(ip, 9000);
		sess_rtp(&t, 0, &a, i, 1000 + i);
	}
	CHECK(sess_count(&t) == SESS_MAX);
	a = addr("10.0.1.1", 9000);
	CHECK(sess_rtp(&t, 0, &a, 0, 5000)->adopted);
}

int main(void)
{
	setlogmask(LOG_MASK(LOG_EMERG));
	handshake();
	resend_limit();
	unknown_data_in();
	adopt_and_expire();
	reconnect_and_peers();
	table_full();
	CHECK_DONE();
}
