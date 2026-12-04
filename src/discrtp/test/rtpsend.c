#include "../proto.h"

#include <arpa/inet.h>
#include <getopt.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PKT 206

static struct {
	unsigned rate, seconds, tail_ms, burst_ms, ssrc;
	double ppm, loss;
	const char *name, *expect;
	bool no_by, no_handshake;
} opt = { .rate = 48000, .seconds = 5, .tail_ms = 1000, .name = "rtpsend" };

static uint32_t sample(uint32_t frame, int ch)
{
	return ((frame + 1) * 2654435761u + ch * 40503u) >> 8;
}

static double now_s(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void sleep_until(double t)
{
	struct timespec ts = { .tv_sec = (time_t)t, .tv_nsec = (long)((t - (time_t)t) * 1e9) };

	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL))
		;
}

static int udp(void)
{
	struct sockaddr_in a = { .sin_family = AF_INET };
	struct timeval tv = { .tv_usec = 500000 };
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
		perror("socket");
		exit(1);
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	return fd;
}

static void send_am(int fd, const struct sockaddr_in *to, const struct am_msg *m)
{
	uint8_t b[128];
	size_t n = am_build(m, b, sizeof(b));

	if (sendto(fd, b, n, 0, (const struct sockaddr *)to, sizeof(*to)) < 0)
		perror("sendto");
}

static bool wait_am(int fd, uint32_t cmd, struct am_msg *m)
{
	uint8_t b[256];

	for (int i = 0; i < 4; i++) {
		ssize_t n = recv(fd, b, sizeof(b), 0);
		if (n > 0 && am_parse(b, n, m) && m->cmd == cmd)
			return true;
	}
	return false;
}

static uint32_t handshake(int cfd, int dfd, const struct sockaddr_in *ctrl, const struct sockaddr_in *data)
{
	struct am_msg in = { .cmd = AM_IN, .protocol = 2, .initiator = 0x1000 + (rand() & 0xffff), .ssrc = opt.ssrc }, r;
	char who[AM_NAME_MAX];
	uint32_t peer;

	snprintf(in.name, sizeof(in.name), "%s", opt.name);
	send_am(cfd, ctrl, &in);
	if (!wait_am(cfd, AM_OK, &r) || r.initiator != in.initiator) {
		fprintf(stderr, "rtpsend: no ctrl OK\n");
		exit(1);
	}
	peer = r.ssrc;
	snprintf(who, sizeof(who), "%s", r.name);
	in.initiator++;
	send_am(dfd, data, &in);
	if (!wait_am(dfd, AM_OK, &r) || r.initiator != in.initiator || r.ssrc != peer) {
		fprintf(stderr, "rtpsend: no data OK\n");
		exit(1);
	}
	struct am_msg ck = { .cmd = AM_CK, .ssrc = opt.ssrc, .ts = { am_now() } };
	send_am(dfd, data, &ck);
	if (!wait_am(dfd, AM_CK, &r) || r.count != 1 || r.ssrc != peer || r.ts[0] != ck.ts[0] || !r.ts[1]) {
		fprintf(stderr, "rtpsend: bad CK reply\n");
		exit(1);
	}
	printf("handshake ok: '%s' ssrc %08x\n", who, peer);
	fflush(stdout);
	return in.initiator - 1;
}

static void bye(int fd, const struct sockaddr_in *to, uint32_t initiator)
{
	struct am_msg m = { .cmd = AM_BY, .protocol = 2, .initiator = initiator, .ssrc = opt.ssrc };

	send_am(fd, to, &m);
}

static void usage(void)
{
	fprintf(stderr, "usage: rtpsend HOST CTRLPORT [--rate R] [--seconds S] [--ppm P] [--loss PCT] [--burst MS] [--tail-ms MS]\n"
			"               [--name NAME] [--ssrc N] [--expect FILE] [--no-by] [--no-handshake]\n");
	exit(2);
}

int main(int argc, char **argv)
{
	static const struct option lo[] = { { "rate", 1, NULL, 'r' },	 { "seconds", 1, NULL, 's' },  { "ppm", 1, NULL, 'p' },
					    { "loss", 1, NULL, 'l' },	 { "burst", 1, NULL, 'b' },    { "tail-ms", 1, NULL, 't' },
					    { "name", 1, NULL, 'n' },	 { "ssrc", 1, NULL, 'S' },     { "expect", 1, NULL, 'e' },
					    { "no-by", 0, NULL, 'B' },	 { "no-handshake", 0, NULL, 'H' }, { 0 } };
	struct sockaddr_in ctrl = { .sin_family = AF_INET }, data;
	uint8_t pkt[RTP_HDR_LEN + PKT * L24_STEREO];
	uint32_t init = 0, ts0, total, frames;
	uint16_t seq0;
	FILE *ex = NULL;
	double t0, prate;
	int c, cfd, dfd;

	srand(time(NULL) ^ getpid());
	opt.ssrc = rand();
	while ((c = getopt_long(argc, argv, "", lo, NULL)) != -1) {
		switch (c) {
		case 'r': opt.rate = atoi(optarg); break;
		case 's': opt.seconds = atoi(optarg); break;
		case 'p': opt.ppm = atof(optarg); break;
		case 'l': opt.loss = atof(optarg); break;
		case 'b': opt.burst_ms = atoi(optarg); break;
		case 't': opt.tail_ms = atoi(optarg); break;
		case 'n': opt.name = optarg; break;
		case 'S': opt.ssrc = strtoul(optarg, NULL, 0); break;
		case 'e': opt.expect = optarg; break;
		case 'B': opt.no_by = true; break;
		case 'H': opt.no_handshake = true; break;
		default: usage();
		}
	}
	if (argc - optind != 2 || inet_pton(AF_INET, argv[optind], &ctrl.sin_addr) != 1)
		usage();
	ctrl.sin_port = htons(atoi(argv[optind + 1]));
	data = ctrl;
	data.sin_port = htons(ntohs(ctrl.sin_port) + 1);
	cfd = udp();
	dfd = udp();
	if (!opt.no_handshake)
		init = handshake(cfd, dfd, &ctrl, &data);
	if (opt.expect && !(ex = fopen(opt.expect, "wb"))) {
		perror(opt.expect);
		return 1;
	}
	frames = opt.seconds * opt.rate;
	total = frames + (uint32_t)((uint64_t)opt.tail_ms * opt.rate / 1000);
	seq0 = rand();
	ts0 = rand();
	prate = opt.rate * (1 + opt.ppm * 1e-6);
	t0 = now_s() + 0.05;
	for (uint32_t k = 0; k * PKT < total; k++) {
		double at = t0 + (double)k * PKT / prate;
		uint8_t *p = pkt + RTP_HDR_LEN;
		if (opt.burst_ms)
			at = t0 + ceil((at - t0) * 1000 / opt.burst_ms) * opt.burst_ms / 1000;
		sleep_until(at);
		pkt[0] = 0x80;
		pkt[1] = 127;
		pkt[2] = (uint16_t)(seq0 + k) >> 8;
		pkt[3] = (uint8_t)(seq0 + k);
		uint32_t ts = ts0 + k * PKT;
		pkt[4] = ts >> 24;
		pkt[5] = ts >> 16;
		pkt[6] = ts >> 8;
		pkt[7] = ts;
		pkt[8] = opt.ssrc >> 24;
		pkt[9] = opt.ssrc >> 16;
		pkt[10] = opt.ssrc >> 8;
		pkt[11] = opt.ssrc;
		for (uint32_t f = k * PKT; f < (k + 1) * PKT; f++)
			for (int ch = 0; ch < 2; ch++) {
				uint32_t v = f < frames ? sample(f, ch) : 0;
				*p++ = v >> 16;
				*p++ = v >> 8;
				*p++ = v;
				if (ex && f < frames) {
					int32_t s = (int32_t)(v << 8);
					fwrite(&s, sizeof(s), 1, ex);
				}
			}
		if (opt.loss && rand() % 10000 < opt.loss * 100)
			continue;
		if (sendto(dfd, pkt, sizeof(pkt), 0, (struct sockaddr *)&data, sizeof(data)) < 0)
			perror("sendto");
	}
	if (ex)
		fclose(ex);
	if (!opt.no_by && !opt.no_handshake) {
		bye(cfd, &ctrl, init);
		bye(dfd, &data, init + 1);
	}
	printf("sent %u frames at %u Hz\n", frames, opt.rate);
	return 0;
}
