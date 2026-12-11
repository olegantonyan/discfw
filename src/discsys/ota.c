#include "discsys.h"

#include <disc/paths.h>
#include <disc/release.h>
#include <disc/settings.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <syslog.h>
#include <unistd.h>

enum state { O_OFF, O_IDLE, O_CHECKING, O_CURRENT, O_AVAILABLE, O_DOWNLOADING, O_VERIFYING, O_READY, O_INSTALLING, O_ERROR };
static const char *const state_names[] = { "off",	  "idle",      "checking", "current",    "available",
					   "downloading", "verifying", "ready",	   "installing", "error" };

static struct {
	enum state st;
	char err[16], need[8], channel[16], sha[72];
	int pct;
	long size;
	bool notes;
	struct disc_build offer;
	char toast[160];
	GPid pid;
	int fd;
	guint out_src, gen;
	char buf[1024];
	size_t len;
} o = { .fd = -1 };

static struct {
	char step[128], blocks[2048];
	gint64 since;
	guint poll_src;
} inst;

static const char *release_file(void)
{
	const char *p = getenv("DISC_RELEASE");

	return p && *p ? p : "/etc/discfw-release";
}

static void install_fields(struct kvbuf *b)
{
	char phase[16] = "", pass[16] = "", map[2048] = "";
	long done = 0, secs = 0, left = 0, blocks = 0;

	if (o.st == O_INSTALLING) {
		sscanf(inst.step, "%15s", phase);
		blocks = kv_get_int(inst.step, "blocks", 0);
		secs = kv_get_int(inst.step, "secs", 0);
		left = MAX(0, secs * 1000 - (now_ms() - inst.since));
		if (sscanf(inst.blocks, "%15s %ld %2047s", pass, &done, map) == 3) {
			blocks = (long)strlen(map);
			if (!strcmp(phase, "write"))
				snprintf(phase, sizeof(phase), "%s", pass);
		}
	}
	kv_str(b, "otaphase", phase);
	kv_int(b, "otablocks", blocks);
	kv_int(b, "otadur", secs * 1000);
	kv_int(b, "otaleft", left);
	kv_int(b, "otadone", done);
	kv_str(b, "otamap", map);
}

void ota_fields(struct kvbuf *b)
{
	char label[96] = "";

	if (o.st == O_AVAILABLE || o.st == O_DOWNLOADING || o.st == O_VERIFYING || o.st == O_READY)
		release_label(&o.offer, label, sizeof(label));
	kv_str(b, "ota", state_names[o.st]);
	kv_str(b, "otalabel", label);
	kv_int(b, "otanotes", label[0] && o.notes);
	kv_int(b, "otasize", o.size);
	kv_int(b, "otapct", o.pct);
	kv_str(b, "otaerr", o.st == O_ERROR ? o.err : "");
	kv_str(b, "otaneed", o.need);
	install_fields(b);
}

static void announce(void)
{
	struct kvbuf b;

	kv_init(&b);
	kv_raw(&b, "!ota");
	ota_fields(&b);
	ev_kv(&b);
}

static void set_state(enum state st)
{
	bool was_installing = o.st == O_INSTALLING;

	o.st = st;
	if (was_installing && st != O_INSTALLING)
		screen_reschedule();
	announce();
}

static bool read_small(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");
	size_t n = 0;

	if (f) {
		n = fread(buf, 1, len - 1, f);
		fclose(f);
	}
	buf[n] = 0;
	buf[strcspn(buf, "\n")] = 0;
	return f != NULL;
}

static gboolean poll_install(gpointer data)
{
	char step[sizeof(inst.step)], blocks[sizeof(inst.blocks)];
	bool changed = false;

	(void)data;
	if (o.st != O_INSTALLING) {
		inst.poll_src = 0;
		return G_SOURCE_REMOVE;
	}
	if (read_small(disc_run_path("ota.installing"), step, sizeof(step)) && strcmp(step, inst.step)) {
		snprintf(inst.step, sizeof(inst.step), "%s", step);
		inst.since = now_ms();
		changed = true;
	}
	read_small(disc_run_path("ota.blocks"), blocks, sizeof(blocks));
	if (strcmp(blocks, inst.blocks)) {
		snprintf(inst.blocks, sizeof(inst.blocks), "%s", blocks);
		changed = true;
	}
	if (changed)
		announce();
	return G_SOURCE_CONTINUE;
}

static void fail(const char *kind)
{
	snprintf(o.err, sizeof(o.err), "%s", kind);
	set_state(O_ERROR);
}

bool ota_busy(void)
{
	return o.st == O_CHECKING || o.st == O_DOWNLOADING || o.st == O_VERIFYING || o.st == O_READY;
}

bool ota_installing(void)
{
	return o.st == O_INSTALLING;
}

static void on_release(const char *line)
{
	struct disc_build have;
	char ver[24] = "", sha[72] = "";

	memset(&o.offer, 0, sizeof(o.offer));
	kv_get(line, "built", o.offer.built, sizeof(o.offer.built));
	kv_get(line, "commit", o.offer.commit, sizeof(o.offer.commit));
	o.offer.commit[strcspn(o.offer.commit, "-")] = 0;
	kv_get(line, "version", ver, sizeof(ver));
	snprintf(o.offer.version, sizeof(o.offer.version), "%s", ver[0] == 'v' ? ver + 1 : ver);
	kv_get(line, "sha256", sha, sizeof(sha));
	snprintf(o.sha, sizeof(o.sha), "%s", sha);
	o.size = kv_get_int(line, "size", 0);
	o.notes = kv_get_int(line, "notes", 0);
	if (!release_read(release_file(), &have))
		logmsg(LOG_WARNING, "ota: cannot read %s", release_file());
	set_state(ota_is_newer(o.channel, &have, &o.offer) ? O_AVAILABLE : O_CURRENT);
}

static void on_ready(void)
{
	set_state(O_READY);
	logmsg(LOG_INFO, "ota: update armed, restarting to install it");
	if (!sys.fake_hw)
		power_off(true);
}

static void on_line(const char *line)
{
	char kind[16] = "";

	sys.wifi_used = now_ms();
	if (!strncmp(line, "release ", 8)) {
		on_release(line);
	} else if (!strncmp(line, "pct ", 4)) {
		o.pct = atoi(line + 4);
		set_state(O_DOWNLOADING);
	} else if (!strcmp(line, "verify")) {
		set_state(O_VERIFYING);
	} else if (!strcmp(line, "ready")) {
		on_ready();
	} else if (!strncmp(line, "error ", 6)) {
		kv_get(line, "kind", kind, sizeof(kind));
		kv_get(line, "need", o.need, sizeof(o.need));
		logmsg(LOG_WARNING, "ota: %s", line);
		fail(kind[0] ? kind : "net");
	}
}

static void drain(void)
{
	ssize_t n;
	char *nl;

	if (o.fd < 0)
		return;
	while ((n = read(o.fd, o.buf + o.len, sizeof(o.buf) - 1 - o.len)) > 0) {
		o.len += (size_t)n;
		o.buf[o.len] = 0;
		while ((nl = strchr(o.buf, '\n'))) {
			*nl = 0;
			on_line(o.buf);
			o.len -= (size_t)(nl + 1 - o.buf);
			memmove(o.buf, nl + 1, o.len + 1);
		}
		if (o.len == sizeof(o.buf) - 1)
			o.len = 0;
	}
}

static void close_out(void)
{
	if (o.out_src)
		g_source_remove(o.out_src);
	o.out_src = 0;
	if (o.fd >= 0)
		close(o.fd);
	o.fd = -1;
	o.len = 0;
}

static gboolean on_out(gint fd, GIOCondition cond, gpointer data)
{
	(void)fd;
	(void)data;
	drain();
	if (cond & (G_IO_HUP | G_IO_ERR)) {
		o.out_src = 0;
		close_out();
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static void on_exit_cb(GPid pid, gint status, gpointer data)
{
	g_spawn_close_pid(pid);
	if (GPOINTER_TO_UINT(data) != o.gen)
		return;
	o.pid = 0;
	drain();
	close_out();
	if (o.st == O_CHECKING || o.st == O_DOWNLOADING || o.st == O_VERIFYING) {
		logmsg(LOG_WARNING, "ota: helper ended without a result (status %d)", status);
		fail("net");
	}
}

static void child_setup(gpointer data)
{
	(void)data;
	setpgid(0, 0);
	prctl(PR_SET_PDEATHSIG, SIGTERM);
}

static bool spawn(const char *verb, const char *arg)
{
	char *argv[] = { (char *)disc_libexec_path("ota"), (char *)verb, o.channel, (char *)arg, NULL };
	char **env = g_get_environ();
	GError *e = NULL;
	gint out;
	bool ok;

	if (sys.fake_hw)
		env = g_environ_setenv(env, "DISC_FAKE_HW", "1", TRUE);
	ok = g_spawn_async_with_pipes(NULL, argv, env, G_SPAWN_DO_NOT_REAP_CHILD, child_setup, NULL, &o.pid, NULL, &out, NULL, &e);
	g_strfreev(env);
	if (!ok) {
		logmsg(LOG_ERR, "ota: %s", e->message);
		g_error_free(e);
		return false;
	}
	g_unix_set_fd_nonblocking(out, TRUE, NULL);
	o.fd = out;
	o.len = 0;
	o.out_src = g_unix_fd_add(out, G_IO_IN | G_IO_HUP | G_IO_ERR, on_out, NULL);
	g_child_watch_add(o.pid, on_exit_cb, GUINT_TO_POINTER(++o.gen));
	sys.wifi_used = now_ms();
	return true;
}

static void stop_job(void)
{
	if (o.pid > 0)
		kill(-o.pid, SIGTERM);
	o.pid = 0;
	o.gen++;
	close_out();
}

static bool online(void)
{
	char ssid[64], ip[20];

	wifi_link(ssid, sizeof(ssid), ip, sizeof(ip));
	return ip[0] != 0;
}

static bool on_trial_copy(void)
{
	char dev[64], mnt[64];
	bool loop = false;
	FILE *f = fopen("/proc/mounts", "r");

	while (f && fscanf(f, "%63s %63s %*[^\n]", dev, mnt) == 2)
		if (!strcmp(mnt, "/"))
			loop = !strncmp(dev, "/dev/loop", 9);
	if (f)
		fclose(f);
	return loop;
}

static const char *refusal(void)
{
	if (sys.mode != MODE_PLAYER)
		return "Updates install in Player mode";
	if (!online())
		return "No Wi-Fi connection";
	if (!sys.powered && !(sys.bat.valid && sys.bat.cap > 40))
		return "Charge above 40 % or connect USB";
	if (!sys.fake_hw && on_trial_copy())
		return "Restart the player first";
	return NULL;
}

static void check(void)
{
	snprintf(o.channel, sizeof(o.channel), "%s", set_get("ota.channel"));
	o.need[0] = 0;
	o.pct = 0;
	o.notes = false;
	if (!online()) {
		fail("nolink");
		return;
	}
	if (!spawn("fetch", NULL)) {
		fail("net");
		return;
	}
	set_state(O_CHECKING);
}

static const char *result_text(const char *kind, const char *label)
{
	static char text[160];

	if (!strcmp(kind, "ok"))
		snprintf(text, sizeof(text), "Updated to %s", label);
	else if (!strcmp(kind, "start"))
		snprintf(text, sizeof(text), "Update failed: the new version didn't start");
	else if (!strcmp(kind, "battery"))
		snprintf(text, sizeof(text), "Update stopped: battery low");
	else
		snprintf(text, sizeof(text), "Update failed: couldn't write it; use the flasher app");
	return text;
}

static void read_result(void)
{
	char line[200] = "", kind[16] = "", label[96] = "";
	const char *path = disc_data_path("ota.result");
	struct disc_build b = { 0 };
	FILE *f = fopen(path, "r");

	if (o.st == O_INSTALLING && access(disc_run_path("ota.installing"), F_OK))
		set_state(O_IDLE);
	if (!f)
		return;
	if (fgets(line, sizeof(line), f))
		line[strcspn(line, "\n")] = 0;
	fclose(f);
	unlink(path);
	if (sscanf(line, "%15s", kind) != 1)
		return;
	if (release_parse(line + strlen(kind) + (line[strlen(kind)] == ' '), &b))
		release_label(&b, label, sizeof(label));
	logmsg(LOG_INFO, "ota: result %s", line);
	snprintf(o.toast, sizeof(o.toast), "%s", result_text(kind, label));
	if (!strcmp(kind, "write"))
		fail("write");
	if (server_ui_connected()) {
		ev_toast(o.toast);
		o.toast[0] = 0;
	}
}

void ota_ui_hello(void)
{
	if (o.toast[0]) {
		ev_toast(o.toast);
		o.toast[0] = 0;
	}
}

void ota_channel_changed(void)
{
	if (o.st == O_OFF || o.st == O_INSTALLING)
		return;
	stop_job();
	o.size = o.pct = 0;
	o.notes = false;
	memset(&o.offer, 0, sizeof(o.offer));
	set_state(O_IDLE);
}

int ota_command(const char *verb, struct kvbuf *out, char *err, size_t errlen)
{
	const char *why;

	if (o.st == O_OFF) {
		snprintf(err, errlen, "updates are off in this build");
		return -1;
	}
	if (!strcmp(verb, "status") || !verb[0]) {
		kv_raw(out, "=");
		ota_fields(out);
		kv_end(out);
	} else if (!strcmp(verb, "check")) {
		if (ota_busy() || o.st == O_INSTALLING) {
			snprintf(err, errlen, "An update is in progress");
			return -1;
		}
		check();
	} else if (!strcmp(verb, "install")) {
		if (o.st != O_AVAILABLE || strcmp(o.channel, set_get("ota.channel"))) {
			snprintf(err, errlen, "Check for updates first");
			return -1;
		}
		if ((why = refusal())) {
			snprintf(err, errlen, "%s", why);
			return -1;
		}
		o.pct = 0;
		o.need[0] = 0;
		if (!spawn("download", o.sha)) {
			fail("net");
			return 0;
		}
		set_state(O_DOWNLOADING);
	} else if (!strcmp(verb, "cancel")) {
		if (o.st == O_DOWNLOADING || o.st == O_VERIFYING) {
			stop_job();
			o.pct = 0;
			set_state(O_AVAILABLE);
		} else if (o.st == O_CHECKING) {
			stop_job();
			set_state(O_IDLE);
		}
	} else if (!strcmp(verb, "result")) {
		read_result();
	} else {
		snprintf(err, errlen, "usage: ota [status|check|install|cancel|result]");
		return -1;
	}
	return 0;
}

void ota_init(void)
{
	if (access(disc_share_path("ota.conf"), F_OK)) {
		o.st = O_OFF;
		return;
	}
	o.st = access(disc_run_path("ota.installing"), F_OK) ? O_IDLE : O_INSTALLING;
	snprintf(o.channel, sizeof(o.channel), "%s", set_get("ota.channel"));
	read_result();
	if (o.st == O_INSTALLING) {
		poll_install(NULL);
		inst.poll_src = g_timeout_add(250, poll_install, NULL);
		screen_reschedule();
	}
}
