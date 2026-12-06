#include "mdns.h"

#include <avahi-client/client.h>
#include <avahi-client/publish.h>
#include <avahi-common/alternative.h>
#include <avahi-common/error.h>
#include <avahi-common/malloc.h>
#include <avahi-common/thread-watch.h>
#include <stdio.h>
#include <syslog.h>

#define SERVICE "_pipewire-audio._udp"
#define MAX_SVC 8

static AvahiThreadedPoll *tpoll;
static AvahiClient *client;
static AvahiEntryGroup *group;
static struct mdns_svc svc[MAX_SVC];
static int nsvc;
static char base[64];

void rate_text(char *out, size_t len, unsigned rate)
{
	if (rate % 1000)
		snprintf(out, len, "%u.%u kHz", rate / 1000, rate % 1000 / 100);
	else
		snprintf(out, len, "%u kHz", rate / 1000);
}

void mdns_name(char *out, size_t len, const char *b, unsigned rate)
{
	char r[16];

	rate_text(r, sizeof(r), rate);
	snprintf(out, len, "%s %s", b, r);
}

static void rename_base(void)
{
	char *n = avahi_alternative_service_name(base);

	syslog(LOG_WARNING, "mDNS name collision, renaming '%s' to '%s'", base, n);
	snprintf(base, sizeof(base), "%s", n);
	avahi_free(n);
}

static void publish(AvahiClient *c);

static void group_cb(AvahiEntryGroup *g, AvahiEntryGroupState st, void *u)
{
	(void)u;
	if (st == AVAHI_ENTRY_GROUP_ESTABLISHED) {
		syslog(LOG_INFO, "published %d services as '%s'", nsvc, base);
	} else if (st == AVAHI_ENTRY_GROUP_COLLISION) {
		rename_base();
		publish(avahi_entry_group_get_client(g));
	} else if (st == AVAHI_ENTRY_GROUP_FAILURE) {
		syslog(LOG_ERR, "mDNS: %s", avahi_strerror(avahi_client_errno(avahi_entry_group_get_client(g))));
	}
}

static void publish(AvahiClient *c)
{
	char name[96], v[16];
	int err = 0;

	if (!group && !(group = avahi_entry_group_new(c, group_cb, NULL))) {
		syslog(LOG_ERR, "mDNS group: %s", avahi_strerror(avahi_client_errno(c)));
		return;
	}
	avahi_entry_group_reset(group);
	for (int i = 0; i < nsvc && !err; i++) {
		AvahiStringList *txt = NULL;
		mdns_name(name, sizeof(name), base, svc[i].rate);
		snprintf(v, sizeof(v), "%u", svc[i].rate);
		txt = avahi_string_list_add_pair(txt, "subtype", "audio");
		txt = avahi_string_list_add_pair(txt, "format", "S24BE");
		txt = avahi_string_list_add_pair(txt, "rate", v);
		txt = avahi_string_list_add_pair(txt, "channels", "2");
		err = avahi_entry_group_add_service_strlst(group, AVAHI_IF_UNSPEC, AVAHI_PROTO_INET, 0, name, SERVICE, NULL, NULL,
							   svc[i].port, txt);
		avahi_string_list_free(txt);
	}
	if (err == AVAHI_ERR_COLLISION) {
		rename_base();
		publish(c);
		return;
	}
	if (err || (err = avahi_entry_group_commit(group)) < 0)
		syslog(LOG_ERR, "mDNS publish: %s", avahi_strerror(err));
}

static void client_cb(AvahiClient *c, AvahiClientState st, void *u)
{
	int err;

	(void)u;
	switch (st) {
	case AVAHI_CLIENT_S_RUNNING:
		publish(c);
		break;
	case AVAHI_CLIENT_S_COLLISION:
	case AVAHI_CLIENT_S_REGISTERING:
		if (group)
			avahi_entry_group_reset(group);
		break;
	case AVAHI_CLIENT_CONNECTING:
		syslog(LOG_INFO, "waiting for avahi-daemon");
		break;
	case AVAHI_CLIENT_FAILURE:
		if (avahi_client_errno(c) != AVAHI_ERR_DISCONNECTED) {
			syslog(LOG_ERR, "mDNS: %s", avahi_strerror(avahi_client_errno(c)));
			break;
		}
		syslog(LOG_WARNING, "avahi-daemon went away, reconnecting");
		avahi_client_free(c);
		group = NULL;
		if (!(client = avahi_client_new(avahi_threaded_poll_get(tpoll), AVAHI_CLIENT_NO_FAIL, client_cb, NULL, &err)))
			syslog(LOG_ERR, "mDNS client: %s", avahi_strerror(err));
		break;
	}
}

int mdns_start(const char *b, const struct mdns_svc *s, int n)
{
	int err;

	snprintf(base, sizeof(base), "%s", b);
	nsvc = n < MAX_SVC ? n : MAX_SVC;
	for (int i = 0; i < nsvc; i++)
		svc[i] = s[i];
	if (!(tpoll = avahi_threaded_poll_new()))
		return -1;
	avahi_threaded_poll_lock(tpoll);
	client = avahi_client_new(avahi_threaded_poll_get(tpoll), AVAHI_CLIENT_NO_FAIL, client_cb, NULL, &err);
	avahi_threaded_poll_unlock(tpoll);
	if (!client) {
		syslog(LOG_ERR, "mDNS client: %s", avahi_strerror(err));
		avahi_threaded_poll_free(tpoll);
		tpoll = NULL;
		return -1;
	}
	return avahi_threaded_poll_start(tpoll);
}

void mdns_stop(void)
{
	if (!tpoll)
		return;
	avahi_threaded_poll_stop(tpoll);
	if (client)
		avahi_client_free(client);
	client = NULL;
	group = NULL;
	avahi_threaded_poll_free(tpoll);
	tpoll = NULL;
}
