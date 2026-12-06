#include "session.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>

void sess_init(struct sessions *t, sess_send_fn send, void *ctx)
{
	memset(t, 0, sizeof(*t));
	t->send = send;
	t->ctx = ctx;
}

static bool same_peer(const struct sess *s, int port, const struct sockaddr_in *from)
{
	return s->used && s->port == port && s->ctrl_to.sin_addr.s_addr == from->sin_addr.s_addr;
}

static struct sess *alloc(struct sessions *t)
{
	struct sess *old = &t->s[0];

	for (int i = 0; i < SESS_MAX; i++) {
		if (!t->s[i].used)
			return &t->s[i];
		if (t->s[i].seen_ms < old->seen_ms)
			old = &t->s[i];
	}
	return old;
}

static void reply(struct sessions *t, struct sess *s, bool ctrl, uint32_t cmd, const struct am_msg *in, const struct sockaddr_in *to)
{
	struct am_msg m = { .cmd = cmd, .protocol = in->protocol, .initiator = in->initiator, .ssrc = t->our_ssrc[s ? s->port : 0] };
	uint8_t buf[AM_HDR_LEN + AM_NAME_MAX];
	size_t n;

	snprintf(m.name, sizeof(m.name), "%s", t->our_name[s ? s->port : 0]);
	if ((n = am_build(&m, buf, sizeof(buf))))
		t->send(t->ctx, s ? s->port : 0, ctrl, to, buf, n);
}

static void send_ok(struct sessions *t, struct sess *s, bool ctrl)
{
	struct am_msg in = { .protocol = 2, .initiator = ctrl ? s->ctrl_init : s->data_init };

	reply(t, s, ctrl, AM_OK, &in, ctrl ? &s->ctrl_to : &s->data_to);
}

static void ctrl_in(struct sessions *t, int port, const struct sockaddr_in *from, const struct am_msg *m, int64_t now)
{
	struct sess *s = NULL;

	for (int i = 0; i < SESS_MAX && !s; i++)
		if (same_peer(&t->s[i], port, from) && !strcmp(t->s[i].name, m->name))
			s = &t->s[i];
	if (!s)
		s = alloc(t);
	*s = (struct sess){ .used = true, .port = port, .gen = ++t->gen, .ctrl_to = *from, .data_to = *from, .ctrl_init = m->initiator,
			    .ssrc = m->ssrc, .resend_at = now + SESS_RESEND_MS, .seen_ms = now };
	snprintf(s->name, sizeof(s->name), "%s", m->name);
	syslog(LOG_INFO, "session from %s (%s): ssrc %08x", s->name, inet_ntoa(from->sin_addr), s->ssrc);
	send_ok(t, s, true);
}

static struct sess *find_ssrc(struct sessions *t, int port, const struct sockaddr_in *from, uint32_t ssrc)
{
	for (int i = 0; i < SESS_MAX; i++)
		if (same_peer(&t->s[i], port, from) && t->s[i].ssrc == ssrc)
			return &t->s[i];
	return NULL;
}

static void data_in(struct sessions *t, int port, const struct sockaddr_in *from, const struct am_msg *m, int64_t now)
{
	struct sess *s = find_ssrc(t, port, from, m->ssrc);

	if (!s) {
		struct sess tmp = { .port = port };
		reply(t, &tmp, false, AM_NO, m, from);
		return;
	}
	s->data_init = m->initiator;
	s->data_to = *from;
	s->data_in = true;
	s->seen_ms = now;
	s->resend_at = now + SESS_RESEND_MS;
	send_ok(t, s, false);
}

static void clock_sync(struct sessions *t, int port, bool ctrl, const struct sockaddr_in *from, const struct am_msg *m, int64_t now)
{
	struct sess *s = find_ssrc(t, port, from, m->ssrc);
	struct am_msg r = *m;
	uint8_t buf[AM_CK_LEN];

	if (!s)
		return;
	s->ck_seen = true;
	s->seen_ms = now;
	if (m->count != 0)
		return;
	r.ssrc = t->our_ssrc[port];
	r.count = 1;
	r.ts[1] = am_now();
	r.ts[2] = 0;
	if (am_build(&r, buf, sizeof(buf)))
		t->send(t->ctx, port, ctrl, from, buf, AM_CK_LEN);
}

static void bye(struct sessions *t, int port, bool ctrl, const struct sockaddr_in *from, const struct am_msg *m)
{
	for (int i = 0; i < SESS_MAX; i++) {
		struct sess *s = &t->s[i];
		if (same_peer(s, port, from) && (ctrl ? s->ctrl_init : s->data_init) == m->initiator) {
			syslog(LOG_INFO, "session from %s ended", s->name);
			s->used = false;
		}
	}
}

void sess_amidi(struct sessions *t, int port, bool ctrl, const struct sockaddr_in *from, const uint8_t *p, size_t n, int64_t now)
{
	struct am_msg m;

	if (port < 0 || port >= SESS_PORTS || !am_parse(p, n, &m))
		return;
	if (m.cmd == AM_IN && ctrl)
		ctrl_in(t, port, from, &m, now);
	else if (m.cmd == AM_IN)
		data_in(t, port, from, &m, now);
	else if (m.cmd == AM_CK)
		clock_sync(t, port, ctrl, from, &m, now);
	else if (m.cmd == AM_BY)
		bye(t, port, ctrl, from, &m);
}

struct sess *sess_rtp(struct sessions *t, int port, const struct sockaddr_in *from, uint32_t ssrc, int64_t now)
{
	struct sess *s = find_ssrc(t, port, from, ssrc);

	if (!s) {
		s = alloc(t);
		*s = (struct sess){ .used = true, .adopted = true, .data_in = true, .ck_seen = true, .port = port, .gen = ++t->gen,
				    .ctrl_to = *from, .data_to = *from, .ssrc = ssrc };
		snprintf(s->name, sizeof(s->name), "%s", inet_ntoa(from->sin_addr));
		syslog(LOG_INFO, "adopted stream from %s: ssrc %08x", s->name, ssrc);
	}
	s->seen_ms = s->rtp_ms = now;
	return s;
}

struct sess *sess_by_gen(struct sessions *t, unsigned gen)
{
	for (int i = 0; i < SESS_MAX; i++)
		if (t->s[i].used && t->s[i].gen == gen)
			return &t->s[i];
	return NULL;
}

void sess_tick(struct sessions *t, int64_t now)
{
	for (int i = 0; i < SESS_MAX; i++) {
		struct sess *s = &t->s[i];
		if (!s->used)
			continue;
		if (now - s->seen_ms > SESS_EXPIRE_MS) {
			syslog(LOG_INFO, "session from %s timed out", s->name);
			s->used = false;
			continue;
		}
		if (s->rtp_ms || now < s->resend_at)
			continue;
		if (!s->data_in && s->ctrl_tries < SESS_TRIES) {
			s->ctrl_tries++;
			send_ok(t, s, true);
		} else if (s->data_in && !s->ck_seen && s->data_tries < SESS_TRIES) {
			s->data_tries++;
			send_ok(t, s, false);
		}
		s->resend_at = now + SESS_RESEND_MS;
	}
}

int sess_count(const struct sessions *t)
{
	int n = 0;

	for (int i = 0; i < SESS_MAX; i++)
		n += t->s[i].used;
	return n;
}
