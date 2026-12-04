#include "out.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>

#define PERIOD_US 10000
#define BUFFER_US 40000

struct out {
	snd_pcm_t *pcm;
	FILE *f;
	unsigned rate;
	int ppm;
	struct timespec next;
};

static snd_pcm_t *open_alsa(const char *dev, unsigned rate)
{
	unsigned period = PERIOD_US, buffer = BUFFER_US;
	snd_pcm_uframes_t size = 0;
	snd_pcm_t *p;
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	int dir = 0, err;

	if ((err = snd_pcm_open(&p, dev, SND_PCM_STREAM_PLAYBACK, 0)) < 0) {
		syslog(LOG_ERR, "open %s: %s", dev, snd_strerror(err));
		return NULL;
	}
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(p, hw);
	if ((err = snd_pcm_hw_params_set_access(p, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
	    (err = snd_pcm_hw_params_set_format(p, hw, SND_PCM_FORMAT_S32_LE)) < 0 ||
	    (err = snd_pcm_hw_params_set_channels(p, hw, 2)) < 0 || (err = snd_pcm_hw_params_set_rate(p, hw, rate, 0)) < 0 ||
	    (err = snd_pcm_hw_params_set_period_time_near(p, hw, &period, &dir)) < 0 ||
	    (err = snd_pcm_hw_params_set_buffer_time_near(p, hw, &buffer, &dir)) < 0 || (err = snd_pcm_hw_params(p, hw)) < 0) {
		syslog(LOG_ERR, "%s at %u Hz: %s", dev, rate, snd_strerror(err));
		snd_pcm_close(p);
		return NULL;
	}
	snd_pcm_hw_params_get_buffer_size(hw, &size);
	snd_pcm_sw_params_alloca(&sw);
	snd_pcm_sw_params_current(p, sw);
	snd_pcm_sw_params_set_start_threshold(p, sw, size);
	snd_pcm_sw_params(p, sw);
	return p;
}

struct out *out_open(const char *spec, unsigned rate, int ppm)
{
	struct out *o = calloc(1, sizeof(*o));

	if (!o)
		return NULL;
	o->rate = rate;
	o->ppm = ppm;
	clock_gettime(CLOCK_MONOTONIC, &o->next);
	if (!strncmp(spec, "alsa:", 5) && !(o->pcm = open_alsa(spec + 5, rate)))
		goto fail;
	if (!strncmp(spec, "file:", 5) && !(o->f = fopen(spec + 5, "ab"))) {
		syslog(LOG_ERR, "%s: %m", spec + 5);
		goto fail;
	}
	return o;
fail:
	free(o);
	return NULL;
}

static void pace(struct out *o, size_t n)
{
	long long ns = (long long)n * 1000000000LL / o->rate;

	ns -= ns * o->ppm / 1000000;
	o->next.tv_nsec += ns % 1000000000LL;
	o->next.tv_sec += ns / 1000000000LL + o->next.tv_nsec / 1000000000L;
	o->next.tv_nsec %= 1000000000L;
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &o->next, NULL) == EINTR)
		;
}

int out_write(struct out *o, const int32_t *frames, size_t n)
{
	if (!o->pcm) {
		if (o->f && fwrite(frames, 2 * sizeof(int32_t), n, o->f) != n)
			return -1;
		pace(o, n);
		return 0;
	}
	while (n) {
		snd_pcm_sframes_t w = snd_pcm_writei(o->pcm, frames, n);
		if (w == -EAGAIN || w == -EINTR)
			continue;
		if (w < 0) {
			syslog(LOG_WARNING, "playback: %s, reopening", snd_strerror((int)w));
			return -1;
		}
		frames += w * 2;
		n -= w;
	}
	return 0;
}

size_t out_delay(struct out *o)
{
	snd_pcm_sframes_t d = 0;

	if (!o->pcm || snd_pcm_state(o->pcm) != SND_PCM_STATE_RUNNING || snd_pcm_delay(o->pcm, &d) < 0 || d < 0)
		return 0;
	return (size_t)d;
}

void out_close(struct out *o)
{
	if (!o)
		return;
	if (o->pcm)
		snd_pcm_close(o->pcm);
	if (o->f)
		fclose(o->f);
	free(o);
}
