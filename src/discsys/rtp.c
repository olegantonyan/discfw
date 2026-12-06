#include "discsys.h"

#include <disc/conn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#define LINK_POLL_S 2
#define CALL_MS 500

void rtp_fields(struct kvbuf *b)
{
	kv_str(b, "rtpstate", sys.rtp.state);
	kv_str(b, "rtpname", sys.rtp.name);
	kv_str(b, "rtppeer", sys.rtp.peer);
	kv_str(b, "rtpaddr", sys.rtp.addr);
	kv_int(b, "rtprate", sys.rtp.rate);
	kv_int(b, "rtpbits", sys.rtp.bits);
	kv_str(b, "rtpout", sys.rtp.out);
	kv_str(b, "rtpssid", sys.rtp.ssid);
	kv_str(b, "rtpip", sys.rtp.ip);
}

static void announce(void)
{
	struct kvbuf b;

	kv_init(&b);
	kv_raw(&b, "!rtp");
	rtp_fields(&b);
	ev_kv(&b);
}

static bool streaming(const struct rtp *r)
{
	return !strcmp(r->state, "playing") || !strcmp(r->state, "buffering");
}

static void update(const struct rtp *r)
{
	bool was = streaming(&sys.rtp);

	if (!memcmp(r, &sys.rtp, sizeof(*r)))
		return;
	if (strcmp(r->state, sys.rtp.state) || strcmp(r->peer, sys.rtp.peer))
		logmsg(LOG_INFO, "rtp: %s%s%s", r->state, r->peer[0] ? " from " : "", r->peer);
	sys.rtp = *r;
	announce();
	if (was != streaming(r))
		power_on_play_state();
}

static void set_state(struct rtp *r, const char *state)
{
	snprintf(r->state, sizeof(r->state), "%s", state);
	if (!strcmp(state, "idle")) {
		r->peer[0] = r->addr[0] = 0;
		r->rate = r->bits = 0;
	}
}

static gboolean link_poll(gpointer data)
{
	struct rtp r = sys.rtp;

	(void)data;
	wifi_link(r.ssid, sizeof(r.ssid), r.ip, sizeof(r.ip));
	update(&r);
	return G_SOURCE_CONTINUE;
}

static void report(const char *line)
{
	struct rtp r = sys.rtp;
	char v[16];

	kv_get(line, "state", v, sizeof(v));
	set_state(&r, v[0] ? v : "idle");
	kv_get(line, "name", r.name, sizeof(r.name));
	kv_get(line, "peer", r.peer, sizeof(r.peer));
	kv_get(line, "addr", r.addr, sizeof(r.addr));
	kv_get(line, "out", r.out, sizeof(r.out));
	r.rate = kv_get_int(line, "rate", 0);
	r.bits = kv_get_int(line, "bits", 0);
	update(&r);
}

static void fake_hold(bool on)
{
	struct rtp r = sys.rtp;

	if (on && streaming(&r))
		set_state(&r, "held");
	else if (!on && !strcmp(r.state, "held"))
		set_state(&r, "playing");
	update(&r);
}

static void send_hold(bool on)
{
	char reply[64];

	if (!disc_request(DISCRTP_SOCK, on ? "hold\n" : "resume\n", reply, sizeof(reply), CALL_MS))
		return;
	if (sys.fake_hw)
		fake_hold(on);
	else
		logmsg(LOG_WARNING, "rtp: discrtp not reachable");
}

void rtp_action(const char *a)
{
	bool held = !strcmp(sys.rtp.state, "held");

	if (!strcmp(a, "play_pause") && (held || streaming(&sys.rtp))) {
		logmsg(LOG_INFO, "rtp: %s", held ? "resume" : "hold");
		send_hold(!held);
	} else if (!strcmp(a, "pause") || !strcmp(a, "stop")) {
		if (streaming(&sys.rtp))
			send_hold(true);
	} else {
		ev_toast("Control playback on the PC");
	}
}

bool rtp_playing(void)
{
	return streaming(&sys.rtp);
}

static void fake_start(const char *line)
{
	struct rtp r = sys.rtp;
	char peer[64] = "", rate[16] = "";

	kv_word(line, 3, peer, sizeof(peer));
	kv_word(line, 4, rate, sizeof(rate));
	set_state(&r, "playing");
	snprintf(r.peer, sizeof(r.peer), "%s", peer[0] ? peer : "Fake PC");
	snprintf(r.addr, sizeof(r.addr), "192.0.2.10");
	r.rate = rate[0] ? atoi(rate) : 48000;
	r.bits = 24;
	update(&r);
}

static void fake_stop(void)
{
	struct rtp r = sys.rtp;

	set_state(&r, "idle");
	update(&r);
}

static int stats(struct kvbuf *out, char *err, size_t errlen)
{
	char reply[1024];

	if (disc_request(DISCRTP_SOCK, "status\n", reply, sizeof(reply), CALL_MS) || strncmp(reply, "ok", 2)) {
		snprintf(err, errlen, "discrtp not reachable");
		return -1;
	}
	reply[strcspn(reply, "\n")] = 0;
	kv_append(out, "=");
	kv_append(out, reply + 2);
	kv_append(out, "\n");
	return 0;
}

int rtp_command(const char *verb, const char *line, struct kvbuf *out, char *err, size_t errlen)
{
	char what[16] = "";
	struct kvbuf b;

	if (sys.mode != MODE_RTP) {
		snprintf(err, errlen, "not in RTP mode");
		return -1;
	}
	if (!strcmp(verb, "report")) {
		report(line);
		return 0;
	}
	if (!verb[0] || !strcmp(verb, "status")) {
		kv_init(&b);
		kv_raw(&b, "=");
		rtp_fields(&b);
		kv_end(&b);
		kv_append(out, b.s);
		kv_free(&b);
		return 0;
	}
	if (!strcmp(verb, "stats"))
		return stats(out, err, errlen);
	if (!strcmp(verb, "hold") || !strcmp(verb, "resume")) {
		send_hold(verb[0] == 'h');
		return 0;
	}
	kv_word(line, 2, what, sizeof(what));
	if (sys.fake_hw && !strcmp(verb, "fake") && !strcmp(what, "start")) {
		fake_start(line);
		return 0;
	}
	if (sys.fake_hw && !strcmp(verb, "fake") && !strcmp(what, "stop")) {
		fake_stop();
		return 0;
	}
	snprintf(err, errlen, "usage: rtp [status|stats|hold|resume]%s", sys.fake_hw ? " | fake start [PEER] [RATE]|stop" : "");
	return -1;
}

void rtp_init(void)
{
	if (sys.mode != MODE_RTP)
		return;
	set_state(&sys.rtp, "idle");
	if (sys.fake_hw)
		snprintf(sys.rtp.name, sizeof(sys.rtp.name), "Snowsky Disc FAKE");
	link_poll(NULL);
	g_timeout_add_seconds(LINK_POLL_S, link_poll, NULL);
}
