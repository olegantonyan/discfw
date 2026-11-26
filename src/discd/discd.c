/*
 * Volume of the two CS43131 (dual mono): one attenuation for both through their ALSA controls, kept across restarts.
 * Rate, mute and power belong to the codec driver. Protocol on DISCD_SOCK: "vol <n>|+|-", "status".
 */
#include "proto.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <syslog.h>
#include <unistd.h>

#define VOL_FILE "/run/discd.vol"
#define VOL_DEFAULT 0x50
#define VOL_STEP 4

static snd_ctl_t *ctl;
static int vol = VOL_DEFAULT;

static int ctl_volume(const char *name, int v)
{
	snd_ctl_elem_value_t *val;

	snd_ctl_elem_value_alloca(&val);
	snd_ctl_elem_value_set_interface(val, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_value_set_name(val, name);
	snd_ctl_elem_value_set_integer(val, 0, 255 - v);
	snd_ctl_elem_value_set_integer(val, 1, 255 - v);
	if (snd_ctl_elem_write(ctl, val) >= 0)
		return 0;
	syslog(LOG_ERR, "%s: write failed", name);
	return -1;
}

static int dac_volume(int v)
{
	if (v < 0)
		v = 0;
	if (v > 255)
		v = 255;
	if (ctl_volume("L Master Playback Volume", v) || ctl_volume("R Master Playback Volume", v))
		return -1;
	vol = v;
	FILE *f = fopen(VOL_FILE, "w");
	if (f) {
		fprintf(f, "%d\n", vol);
		fclose(f);
	}
	return 0;
}

static void handle(const char *line, FILE *out)
{
	char arg[32] = "";
	char cmd[16] = "";
	int r = -1;

	sscanf(line, "%15s %31s", cmd, arg);
	if (!strcmp(cmd, "vol"))
		r = dac_volume(!strcmp(arg, "+") ? vol - VOL_STEP : !strcmp(arg, "-") ? vol + VOL_STEP : (int)strtol(arg, NULL, 0));
	else if (!strcmp(cmd, "status"))
		r = 0;
	if (r)
		fprintf(out, "err %s\n", cmd);
	else
		fprintf(out, "ok vol=%d\n", vol);
}

static void serve(int lfd)
{
	struct timeval tv = { .tv_sec = 2 };
	char line[128];

	for (;;) {
		int cfd = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
		if (cfd < 0) {
			if (errno != EINTR)
				syslog(LOG_ERR, "accept: %m");
			continue;
		}
		setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		FILE *in = fdopen(cfd, "r");
		FILE *out = in ? fdopen(dup(cfd), "w") : NULL;
		if (!out) {
			in ? fclose(in) : close(cfd);
			continue;
		}
		while (fgets(line, sizeof(line), in)) {
			handle(line, out);
			fflush(out);
		}
		fclose(out);
		fclose(in);
	}
}

static int listen_sock(void)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

	strncpy(addr.sun_path, DISCD_SOCK, sizeof(addr.sun_path) - 1);
	unlink(DISCD_SOCK);
	if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, 8) < 0)
		return -1;
	chmod(DISCD_SOCK, 0666);
	return fd;
}

int main(void)
{
	FILE *f;
	int lfd;

	openlog("discd", LOG_PERROR, LOG_DAEMON);
	signal(SIGPIPE, SIG_IGN);
	if (snd_ctl_open(&ctl, "hw:0", 0) < 0) {
		syslog(LOG_ERR, "no sound card");
		sleep(5);
		return 1;
	}
	f = fopen(VOL_FILE, "r");
	if (f) {
		if (fscanf(f, "%d", &vol) != 1)
			vol = VOL_DEFAULT;
		fclose(f);
	}
	dac_volume(vol);
	lfd = listen_sock();
	if (lfd < 0) {
		syslog(LOG_ERR, "socket: %m");
		return 1;
	}
	syslog(LOG_INFO, "ready, vol %d", vol);
	serve(lfd);
	return 0;
}
