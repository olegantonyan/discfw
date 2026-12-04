#pragma once
#include "proto.h"

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define SESS_MAX 8
#define SESS_PORTS 6
#define SESS_RESEND_MS 300
#define SESS_TRIES 5
#define SESS_EXPIRE_MS 20000

struct sess {
	bool used, data_in, ck_seen, adopted;
	int port, ctrl_tries, data_tries;
	unsigned gen;
	struct sockaddr_in ctrl_to, data_to;
	char name[AM_NAME_MAX];
	uint32_t ctrl_init, data_init, ssrc;
	int64_t resend_at, seen_ms, rtp_ms;
};

typedef void (*sess_send_fn)(void *ctx, int port, bool ctrl, const struct sockaddr_in *to, const uint8_t *p, size_t n);

struct sessions {
	struct sess s[SESS_MAX];
	unsigned gen;
	uint32_t our_ssrc[SESS_PORTS];
	char our_name[SESS_PORTS][AM_NAME_MAX];
	sess_send_fn send;
	void *ctx;
};

void sess_init(struct sessions *t, sess_send_fn send, void *ctx);
void sess_amidi(struct sessions *t, int port, bool ctrl, const struct sockaddr_in *from, const uint8_t *p, size_t n, int64_t now);
struct sess *sess_rtp(struct sessions *t, int port, const struct sockaddr_in *from, uint32_t ssrc, int64_t now);
struct sess *sess_by_gen(struct sessions *t, unsigned gen);
void sess_tick(struct sessions *t, int64_t now);
int sess_count(const struct sessions *t);
