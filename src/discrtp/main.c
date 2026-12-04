#include "jbuf.h"
#include "mdns.h"
#include "out.h"
#include "proto.h"
#include "session.h"

#include <disc/conn.h>
#include <disc/kv.h>
#include <disc/settings.h>

#include <arpa/inet.h>
#include <errno.h>
#include <getopt.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define PORT_BASE 46100
#define RCVBUF (512 * 1024)
#define MAX_PACKET 65536
#define RTP_IDLE_MS 3000
#define TICK_MS 50
#define REPORT_MS 100
#define DRIFT_MS 1000
#define LOG_MS 60000
#define IFACE_MS 5000
#define DEFAULT_BUFFER_MS 250
#define MAX_CHUNK 1920

static const unsigned rates[SESS_PORTS] = { 44100, 48000, 88200, 96000, 176400, 192000 };

static struct {
	const char *out, *name, *iface;
	bool host, no_mdns, any_sender;
	int port_base, clock_ppm;
	unsigned buffer_ms;
} opt = { .iface = "wlan0", .port_base = PORT_BASE };

static volatile sig_atomic_t quit;
static int ctrl_fd[SESS_PORTS], data_fd[SESS_PORTS], nports;
static char base[64], mac[13], dev[160], out_name[8], discsys_sock[256], ctl_sock[256];
static unsigned target_ms;
static struct sessions sess;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static struct jbuf jb;
static struct {
	bool active, held;
	unsigned gen, rate;
	char peer[AM_NAME_MAX], addr[16];
	int64_t rx_ms, gap_ms;
	size_t low;
} cur;
static uint64_t denied, invalid;
static int nsess;

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void on_signal(int sig)
{
	(void)sig;
	quit = 1;
}

static void send_udp(void *ctx, int port, bool ctrl, const struct sockaddr_in *to, const uint8_t *p, size_t n)
{
	(void)ctx;
	if (sendto(ctrl ? ctrl_fd[port] : data_fd[port], p, n, MSG_NOSIGNAL, (const struct sockaddr *)to, sizeof(*to)) < 0)
		syslog(LOG_WARNING, "send to %s: %m", inet_ntoa(to->sin_addr));
}

static bool sender_ok(const struct sockaddr_in *from, int64_t now)
{
	static int64_t checked = -IFACE_MS;
	static uint32_t addr, mask;

	if (opt.any_sender)
		return true;
	if (now - checked >= IFACE_MS) {
		struct ifaddrs *ifs, *i;
		checked = now;
		addr = mask = 0;
		if (!getifaddrs(&ifs)) {
			for (i = ifs; i; i = i->ifa_next)
				if (i->ifa_addr && i->ifa_netmask && i->ifa_addr->sa_family == AF_INET && !strcmp(i->ifa_name, opt.iface)) {
					addr = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr;
					mask = ((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
				}
			freeifaddrs(ifs);
		}
	}
	return addr && (from->sin_addr.s_addr & mask) == (addr & mask);
}

static void stream_end(const char *why)
{
	syslog(LOG_INFO, "stream from %s %s", cur.peer, why);
	cur.active = cur.held = false;
	jb_stop(&jb);
	pthread_cond_signal(&cv);
}

static void on_rtp(int port, const struct sockaddr_in *from, const uint8_t *p, size_t n, int64_t now)
{
	struct rtp_pkt r;
	struct sess *s;

	if (!rtp_parse(p, n, &r) || r.pt < 96 || !r.len || r.len % L24_STEREO) {
		invalid++;
		return;
	}
	s = sess_rtp(&sess, port, from, r.ssrc, now);
	pthread_mutex_lock(&mu);
	if (!cur.active || s->gen > cur.gen) {
		if (cur.active)
			syslog(LOG_INFO, "%s takes over from %s", s->name, cur.peer);
		cur.active = true;
		cur.held = false;
		cur.gen = s->gen;
		cur.rate = rates[port];
		cur.rx_ms = cur.gap_ms = 0;
		cur.low = SIZE_MAX;
		snprintf(cur.peer, sizeof(cur.peer), "%s", s->name);
		snprintf(cur.addr, sizeof(cur.addr), "%s", inet_ntoa(from->sin_addr));
		if (jb_start(&jb, cur.rate, target_ms)) {
			syslog(LOG_ERR, "no memory for the buffer");
			cur.active = false;
		} else {
			syslog(LOG_INFO, "stream from %s (%s): %u Hz, buffer %u ms", cur.peer, cur.addr, cur.rate, target_ms);
		}
		pthread_cond_signal(&cv);
	}
	if (cur.active && s->gen == cur.gen) {
		if (cur.rx_ms && now - cur.rx_ms > cur.gap_ms)
			cur.gap_ms = now - cur.rx_ms;
		cur.rx_ms = now;
		if (!cur.held)
			jb_packet(&jb, r.seq, r.ts, r.payload, r.len / L24_STEREO);
	}
	pthread_mutex_unlock(&mu);
}

static void check_end(int64_t now)
{
	struct sess *s;

	pthread_mutex_lock(&mu);
	nsess = sess_count(&sess);
	if (cur.active) {
		s = sess_by_gen(&sess, cur.gen);
		if (!s)
			stream_end("ended");
		else if (now - s->rtp_ms > RTP_IDLE_MS)
			stream_end("stopped sending");
	}
	pthread_mutex_unlock(&mu);
}

static void *rx_loop(void *arg)
{
	static uint8_t buf[MAX_PACKET];
	struct pollfd pfd[2 * SESS_PORTS];
	int64_t tick = 0;

	(void)arg;
	for (int i = 0; i < nports; i++) {
		pfd[2 * i] = (struct pollfd){ .fd = ctrl_fd[i], .events = POLLIN };
		pfd[2 * i + 1] = (struct pollfd){ .fd = data_fd[i], .events = POLLIN };
	}
	while (!quit) {
		if (poll(pfd, 2 * nports, TICK_MS) < 0 && errno != EINTR)
			syslog(LOG_ERR, "poll: %m");
		for (int i = 0; i < 2 * nports; i++) {
			if (!(pfd[i].revents & POLLIN))
				continue;
			for (;;) {
				struct sockaddr_in from;
				socklen_t flen = sizeof(from);
				ssize_t n = recvfrom(pfd[i].fd, buf, sizeof(buf), MSG_DONTWAIT, (struct sockaddr *)&from, &flen);
				int64_t now = now_ms();
				bool ctrl = !(i & 1);
				if (n < 0)
					break;
				if (!sender_ok(&from, now)) {
					denied++;
					continue;
				}
				if (am_is(buf, n))
					sess_amidi(&sess, i / 2, ctrl, &from, buf, n, now);
				else if (!ctrl)
					on_rtp(i / 2, &from, buf, n, now);
			}
		}
		if (now_ms() - tick >= TICK_MS) {
			tick = now_ms();
			sess_tick(&sess, tick);
			check_end(tick);
		}
	}
	return NULL;
}

static void *audio_loop(void *arg)
{
	static int32_t buf[(MAX_CHUNK + 1) * 2];
	struct out *o = NULL;
	unsigned orate = 0;

	(void)arg;
	while (!quit) {
		size_t chunk, delay;
		unsigned rate;

		pthread_mutex_lock(&mu);
		while (!quit && (!cur.active || cur.held)) {
			if (o) {
				pthread_mutex_unlock(&mu);
				out_close(o);
				o = NULL;
				syslog(LOG_INFO, "output closed");
				pthread_mutex_lock(&mu);
				continue;
			}
			struct timespec ts;
			clock_gettime(CLOCK_MONOTONIC, &ts);
			ts.tv_nsec += 200000000;
			if (ts.tv_nsec >= 1000000000) {
				ts.tv_sec++;
				ts.tv_nsec -= 1000000000;
			}
			pthread_cond_timedwait(&cv, &mu, &ts);
		}
		rate = cur.rate;
		pthread_mutex_unlock(&mu);
		if (quit)
			break;
		if (!o || orate != rate) {
			out_close(o);
			orate = rate;
			if (!(o = out_open(dev, rate, opt.clock_ppm))) {
				sleep(1);
				continue;
			}
			syslog(LOG_INFO, "output %s at %u Hz", dev, rate);
			pthread_mutex_lock(&mu);
			jb_trim(&jb);
			pthread_mutex_unlock(&mu);
		}
		chunk = rate / 100 < MAX_CHUNK ? rate / 100 : MAX_CHUNK;
		delay = out_delay(o);
		pthread_mutex_lock(&mu);
		jb_take(&jb, buf, chunk, delay);
		if (jb.state == JB_RUNNING && jb.fill + delay < cur.low)
			cur.low = jb.fill + delay;
		pthread_mutex_unlock(&mu);
		if (out_write(o, buf, chunk) < 0) {
			out_close(o);
			o = NULL;
		}
	}
	out_close(o);
	return NULL;
}

static const char *state_name(void)
{
	return cur.held ? "held" : !cur.active ? "idle" : jb.state == JB_RUNNING ? "playing" : "buffering";
}

static void fields(struct kvbuf *b)
{
	kv_str(b, "state", state_name());
	kv_str(b, "name", base);
	kv_str(b, "peer", cur.active ? cur.peer : "");
	kv_str(b, "addr", cur.active ? cur.addr : "");
	kv_int(b, "rate", cur.active ? cur.rate : 0);
	kv_int(b, "bits", cur.active ? 24 : 0);
	kv_str(b, "out", out_name);
}

static void report(void)
{
	static char last[512];
	struct kvbuf b;

	kv_init(&b);
	kv_raw(&b, "rtp report");
	pthread_mutex_lock(&mu);
	fields(&b);
	pthread_mutex_unlock(&mu);
	kv_end(&b);
	if (strcmp(b.s, last) && !disc_request(discsys_sock, b.s, NULL, 0, 1000))
		snprintf(last, sizeof(last), "%s", b.s);
	kv_free(&b);
}

static void status(struct kvbuf *b)
{
	kv_raw(b, "ok");
	pthread_mutex_lock(&mu);
	fields(b);
	kv_int(b, "target_ms", target_ms);
	kv_int(b, "level_ms", jb_ms(&jb, jb.level_x16 / 16));
	kv_int(b, "fill_ms", jb_ms(&jb, jb.fill));
	kv_int(b, "delay_ms", jb_ms(&jb, jb.delay));
	kv_int(b, "slip_ppb", jb.slip_ppb);
	kv_int(b, "gap_ms", cur.active ? cur.gap_ms : 0);
	kv_int(b, "low_ms", cur.active && cur.low != SIZE_MAX ? jb_ms(&jb, cur.low) : 0);
	kv_int(b, "packets", jb.packets);
	kv_int(b, "lost", jb.lost);
	kv_int(b, "late", jb.late);
	kv_int(b, "rebases", jb.rebases);
	kv_int(b, "underruns", jb.underruns);
	kv_int(b, "rebuffers", jb.rebuffers);
	kv_int(b, "overflows", jb.overflows);
	kv_int(b, "late_dropped", jb.late_dropped);
	kv_int(b, "dropped", jb.dropped);
	kv_int(b, "repeated", jb.repeated);
	kv_int(b, "resyncs", jb.resyncs);
	kv_int(b, "sessions", nsess);
	kv_int(b, "denied", denied);
	kv_int(b, "invalid", invalid);
	pthread_mutex_unlock(&mu);
}

static void hold(bool on)
{
	pthread_mutex_lock(&mu);
	if (on && cur.active && !cur.held) {
		cur.held = true;
		jb_stop(&jb);
		syslog(LOG_INFO, "holding the stream from %s", cur.peer);
	} else if (!on && cur.held) {
		cur.held = false;
		if (jb_start(&jb, cur.rate, target_ms))
			cur.active = false;
		syslog(LOG_INFO, "resuming the stream from %s", cur.peer);
	}
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&mu);
}

static void serve(int lfd)
{
	struct timeval tv = { .tv_usec = 200000 };
	char line[256];
	struct kvbuf b;
	ssize_t n;
	int fd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);

	if (fd < 0)
		return;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	n = read(fd, line, sizeof(line) - 1);
	line[n > 0 ? n : 0] = 0;
	line[strcspn(line, "\r\n")] = 0;
	kv_init(&b);
	if (!strcmp(line, "status") || !line[0]) {
		status(&b);
	} else if (!strcmp(line, "hold") || !strcmp(line, "resume")) {
		hold(!strcmp(line, "hold"));
		kv_raw(&b, "ok");
	} else {
		kv_raw(&b, "err usage: status|hold|resume");
	}
	kv_end(&b);
	if (write(fd, b.s, b.len) < 0)
		syslog(LOG_WARNING, "control reply: %m");
	kv_free(&b);
	close(fd);
	report();
}

static void log_stats(void)
{
	static struct jbuf last;

	pthread_mutex_lock(&mu);
	if (cur.active && (jb.lost != last.lost || jb.late != last.late || jb.underruns != last.underruns ||
			   jb.dropped != last.dropped || jb.repeated != last.repeated || jb.rebases != last.rebases))
		syslog(LOG_INFO, "last minute: %llu packets, %llu lost, %llu late, %llu rebases, %llu underruns, %llu dropped, %llu repeated, level %u ms, slip %d ppb",
		       (unsigned long long)(jb.packets - last.packets), (unsigned long long)(jb.lost - last.lost),
		       (unsigned long long)(jb.late - last.late), (unsigned long long)(jb.rebases - last.rebases),
		       (unsigned long long)(jb.underruns - last.underruns), (unsigned long long)(jb.dropped - last.dropped),
		       (unsigned long long)(jb.repeated - last.repeated), jb_ms(&jb, jb.level_x16 / 16), jb.slip_ppb);
	last = jb;
	pthread_mutex_unlock(&mu);
}

static int udp_socket(int port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY) };
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0), on = 1, size = RCVBUF;

	if (fd < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &size, sizeof(size)) < 0)
		setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
		syslog(LOG_ERR, "bind UDP %d: %m", port);
		close(fd);
		return -1;
	}
	return fd;
}

static bool read_mac(void)
{
	char path[96], raw[32];
	FILE *f;
	int j = 0;

	snprintf(path, sizeof(path), "/sys/class/net/%s/address", opt.iface);
	if (!(f = fopen(path, "r")))
		return false;
	if (fgets(raw, sizeof(raw), f))
		for (int i = 0; raw[i] && j < 12; i++)
			if (raw[i] != ':' && raw[i] != '\n')
				mac[j++] = raw[i] >= 'a' && raw[i] <= 'f' ? raw[i] - 32 : raw[i];
	fclose(f);
	mac[j] = 0;
	return j == 12;
}

static uint32_t our_ssrc(int port)
{
	uint32_t h = 2166136261u;

	for (const char *p = mac; *p; p++)
		h = (h ^ (uint8_t)*p) * 16777619u;
	h = (h ^ (uint32_t)port) * 16777619u;
	return h ? h : 1;
}

static int spawn(pthread_t *t, void *(*fn)(void *), int prio)
{
	pthread_attr_t a;
	struct sched_param sp = { .sched_priority = prio };
	int r;

	pthread_attr_init(&a);
	pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
	pthread_attr_setschedpolicy(&a, SCHED_FIFO);
	pthread_attr_setschedparam(&a, &sp);
	r = pthread_create(t, &a, fn, NULL);
	pthread_attr_destroy(&a);
	return r ? pthread_create(t, NULL, fn, NULL) : 0;
}

static void usage(void)
{
	fprintf(stderr, "usage: discrtp [--host] [--out alsa:DEV|file:PATH|null] [--name NAME] [--iface IF] [--port-base N] [--buffer-ms N]\n"
			"               [--no-mdns] [--any-sender] [--clock-ppm N]\n");
	exit(2);
}

static void parse_args(int argc, char **argv)
{
	static const struct option lo[] = { { "host", no_argument, NULL, 'h' },	       { "out", required_argument, NULL, 'o' },
					    { "name", required_argument, NULL, 'n' },	       { "iface", required_argument, NULL, 'i' },
					    { "port-base", required_argument, NULL, 'p' },     { "buffer-ms", required_argument, NULL, 'b' },
					    { "no-mdns", no_argument, NULL, 'm' },	       { "any-sender", no_argument, NULL, 'a' },
					    { "clock-ppm", required_argument, NULL, 'c' },     { 0 } };
	int c;

	while ((c = getopt_long(argc, argv, "", lo, NULL)) != -1) {
		switch (c) {
		case 'h': opt.host = opt.any_sender = true; break;
		case 'o': opt.out = optarg; break;
		case 'n': opt.name = optarg; break;
		case 'i': opt.iface = optarg; break;
		case 'p': opt.port_base = atoi(optarg); break;
		case 'b': opt.buffer_ms = atoi(optarg); break;
		case 'm': opt.no_mdns = true; break;
		case 'a': opt.any_sender = true; break;
		case 'c': opt.clock_ppm = atoi(optarg); break;
		default: usage();
		}
	}
	if (optind < argc)
		usage();
}

static void configure(void)
{
	const char *r, *name;

	settings_load(SETTINGS_PATH);
	target_ms = opt.buffer_ms ? opt.buffer_ms : (unsigned)set_get_int("net.rtp_buffer_ms");
	if (!target_ms)
		target_ms = DEFAULT_BUFFER_MS;
	r = set_get("net.rtp_rates");
	nports = r && !strcmp(r, "all") ? 6 : r && !strcmp(r, "hires") ? 4 : 2;
	if (opt.out) {
		snprintf(dev, sizeof(dev), "%s", opt.out);
		snprintf(out_name, sizeof(out_name), "%.*s", (int)strcspn(opt.out, ":"), opt.out);
	} else {
		bool spdif = set_get_bool("audio.spdif");
		snprintf(dev, sizeof(dev), "%s", opt.host ? "null" : spdif ? "alsa:disc_spdif24" : "alsa:disc");
		snprintf(out_name, sizeof(out_name), "%s", opt.host ? "null" : spdif ? "spdif" : "dac");
	}
	for (int i = 0; i < 150 && !read_mac() && !opt.host && !quit; i++)
		usleep(200000);
	if (!mac[0])
		snprintf(mac, sizeof(mac), "000000000000");
	name = set_get("net.rtp_name");
	if (opt.name)
		snprintf(base, sizeof(base), "%s", opt.name);
	else if (name && name[0])
		snprintf(base, sizeof(base), "%s", name);
	else
		snprintf(base, sizeof(base), "Snowsky Disc %s", mac + 8);
	snprintf(discsys_sock, sizeof(discsys_sock), "%s", DISCSYS_SOCK);
	snprintf(ctl_sock, sizeof(ctl_sock), "%s", DISCRTP_SOCK);
}

int main(int argc, char **argv)
{
	struct mdns_svc svc[SESS_PORTS];
	pthread_condattr_t ca;
	pthread_t rx, audio;
	int64_t drift_at, log_at, report_at;
	int lfd;

	parse_args(argc, argv);
	openlog("discrtp", LOG_PERROR, LOG_DAEMON);
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGPIPE, SIG_IGN);
	pthread_condattr_init(&ca);
	pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
	pthread_cond_init(&cv, &ca);
	configure();
	sess_init(&sess, send_udp, NULL);
	for (int i = 0; i < nports; i++) {
		int port = opt.port_base + 2 * i;
		if ((ctrl_fd[i] = udp_socket(port)) < 0 || (data_fd[i] = udp_socket(port + 1)) < 0) {
			sleep(2);
			return 1;
		}
		sess.our_ssrc[i] = our_ssrc(port);
		mdns_name(sess.our_name[i], sizeof(sess.our_name[i]), base, rates[i]);
		svc[i] = (struct mdns_svc){ .rate = rates[i], .port = port };
	}
	if ((lfd = unix_listen(ctl_sock, 0666)) < 0) {
		syslog(LOG_ERR, "%s: %m", ctl_sock);
		sleep(2);
		return 1;
	}
	if (spawn(&rx, rx_loop, 30) || spawn(&audio, audio_loop, 40)) {
		syslog(LOG_ERR, "threads: %m");
		return 1;
	}
	if (!opt.no_mdns && mdns_start(base, svc, nports))
		syslog(LOG_ERR, "mDNS publishing failed, PCs will not find '%s'", base);
	syslog(LOG_INFO, "'%s' listening on UDP %d-%d, buffer %u ms, output %s", base, opt.port_base, opt.port_base + 2 * nports - 1,
	       target_ms, dev);
	drift_at = now_ms() + DRIFT_MS;
	log_at = now_ms() + LOG_MS;
	report_at = 0;
	while (!quit) {
		struct pollfd p = { .fd = lfd, .events = POLLIN };
		int64_t now;
		if (poll(&p, 1, REPORT_MS) > 0)
			serve(lfd);
		now = now_ms();
		if (now >= report_at) {
			report();
			report_at = now + REPORT_MS;
		}
		if (now >= drift_at) {
			pthread_mutex_lock(&mu);
			jb_drift(&jb);
			pthread_mutex_unlock(&mu);
			drift_at += DRIFT_MS;
		}
		if (now >= log_at) {
			log_stats();
			log_at = now + LOG_MS;
		}
	}
	pthread_mutex_lock(&mu);
	pthread_cond_broadcast(&cv);
	pthread_mutex_unlock(&mu);
	pthread_join(rx, NULL);
	pthread_join(audio, NULL);
	cur.active = cur.held = false;
	mdns_stop();
	report();
	unlink(ctl_sock);
	jb_free(&jb);
	syslog(LOG_INFO, "stopped");
	return 0;
}
