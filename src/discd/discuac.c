#include <disc/conn.h>
#include <disc/settings.h>

#include <alsa/asoundlib.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define SRATE_FILE "/sys/kernel/config/usb_gadget/dac/functions/uac2.usb0/c_srate"
#define CHUNK 4096
#define RING_FRAMES (384000 + CHUNK)
#define CAP_PERIOD 512
#define CAP_AVAIL_MIN 256
#define PLAY_PERIOD_US 10000
#define PLAY_BUFFER_US 60000
#define TARGET_MS 40
#define MARGIN_MS 10
#define SETTLE_MS 100
#define HALF_TAPS 16
#define PHASES 256
#define MAX_PPM 500
#define IDLE_MS 150
#define FIRST_WINDOW_MS 300
#define WINDOW_MS 1000
#define LOG_EVERY_MS 60000
#define HOST_RATE_MS 20

#define rate_elem(v)                                                          \
	do {                                                                  \
		snd_ctl_elem_value_alloca(v);                                 \
		snd_ctl_elem_value_set_interface(*(v), SND_CTL_ELEM_IFACE_PCM); \
		snd_ctl_elem_value_set_name(*(v), "Capture Rate");            \
	} while (0)

static const unsigned rates[] = { 32000, 44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000 };

static snd_pcm_t *cap, *play;
static snd_ctl_t *rate_ctl;
static volatile sig_atomic_t quit;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv;
static int32_t ring[RING_FRAMES * 2];
static size_t head, tail;
static long long last_data;
static unsigned stream_id, measured;
static long overruns;

static int32_t buf[(CHUNK + 1) * 2];
static unsigned rate, cur_stream;
static bool spdif, fresh;
static double level, credit;
static snd_pcm_sframes_t settle_left, excess;
static double settle_sum;
static int settle_count;
static float taps[PHASES + 1][HALF_TAPS * 2];
static int32_t history[HALF_TAPS * 2 * 2], src[(CHUNK + HALF_TAPS * 2) * 2];
static long long last_log, retry_at;
static long dropped, repeated, underruns, overrun_count, lowest_ms = -1;

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static unsigned snap(double hz)
{
	for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		if (hz > rates[i] * 0.97 && hz < rates[i] * 1.03)
			return rates[i];
	return 0;
}

static void report(unsigned r)
{
	char cmd[32];

	snprintf(cmd, sizeof(cmd), "uac rate=%u\n", r);
	disc_request(DISCSYS_SOCK, cmd, NULL, 0, 1000);
}

static int find_card(void)
{
	int card = -1;
	char *name;

	while (snd_card_next(&card) == 0 && card >= 0) {
		if (snd_card_get_name(card, &name) < 0)
			continue;
		bool hit = strstr(name, "UAC2") != NULL;
		free(name);
		if (hit)
			return card;
	}
	return -1;
}

static snd_ctl_t *open_rate_ctl(int card)
{
	snd_ctl_elem_value_t *v;
	snd_ctl_t *ctl;
	char dev[16];

	snprintf(dev, sizeof(dev), "hw:%d", card);
	if (snd_ctl_open(&ctl, dev, SND_CTL_READONLY) < 0)
		return NULL;
	rate_elem(&v);
	if (snd_ctl_elem_read(ctl, v) < 0) {
		snd_ctl_close(ctl);
		return NULL;
	}
	return ctl;
}

static unsigned host_rate(void)
{
	snd_ctl_elem_value_t *v;

	if (!rate_ctl)
		return 0;
	rate_elem(&v);
	return snd_ctl_elem_read(rate_ctl, v) == 0 ? snap(snd_ctl_elem_value_get_integer(v, 0)) : 0;
}

static unsigned kernel_rate(void)
{
	FILE *f = fopen(SRATE_FILE, "r");
	unsigned r = 0;

	if (f) {
		if (fscanf(f, "%u", &r) != 1)
			r = 0;
		fclose(f);
	}
	return snap(r);
}

static snd_pcm_t *open_capture(int card)
{
	char dev[16];
	snd_pcm_t *p;
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	snd_pcm_uframes_t period = CAP_PERIOD, size = 0;
	unsigned r = 0;
	int dir = 0, err;

	snprintf(dev, sizeof(dev), "hw:%d,0", card);
	if ((err = snd_pcm_open(&p, dev, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK)) < 0) {
		syslog(LOG_ERR, "open %s: %s", dev, snd_strerror(err));
		return NULL;
	}
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_hw_params_any(p, hw);
	if ((err = snd_pcm_hw_params_set_access(p, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
	    (err = snd_pcm_hw_params_set_format(p, hw, SND_PCM_FORMAT_S32_LE)) < 0 ||
	    (err = snd_pcm_hw_params_set_channels(p, hw, 2)) < 0 || (err = snd_pcm_hw_params_set_rate_first(p, hw, &r, &dir)) < 0 ||
	    (err = snd_pcm_hw_params_set_period_size_near(p, hw, &period, &dir)) < 0 ||
	    (err = snd_pcm_hw_params_set_buffer_size_last(p, hw, &size)) < 0 || (err = snd_pcm_hw_params(p, hw)) < 0) {
		syslog(LOG_ERR, "capture params: %s", snd_strerror(err));
		snd_pcm_close(p);
		return NULL;
	}
	snd_pcm_sw_params_alloca(&sw);
	snd_pcm_sw_params_current(p, sw);
	snd_pcm_sw_params_set_avail_min(p, sw, CAP_AVAIL_MIN);
	snd_pcm_sw_params(p, sw);
	snd_pcm_start(p);
	syslog(LOG_INFO, "capture %s: %u Hz, period %lu, buffer %lu", dev, r, period, size);
	return p;
}

static void measure(unsigned m, bool first)
{
	static unsigned pending;

	if (!m)
		return;
	if (first || m == pending || m == measured) {
		measured = m;
		pending = 0;
	} else {
		pending = m;
	}
}

static void *capture_loop(void *arg)
{
	static int32_t tmp[CHUNK * 2];
	long long win_start = 0, t;
	long win_frames = 0;
	bool active = false, first = true;

	(void)arg;
	while (!quit) {
		snd_pcm_sframes_t n;

		snd_pcm_wait(cap, active ? 10 : 50);
		n = snd_pcm_readi(cap, tmp, CHUNK);
		t = now_ms();
		if (n == -EAGAIN) {
			n = 0;
		} else if (n < 0) {
			pthread_mutex_lock(&mu);
			overruns++;
			pthread_mutex_unlock(&mu);
			if (snd_pcm_prepare(cap) < 0 || snd_pcm_start(cap) < 0) {
				syslog(LOG_ERR, "capture: %s", snd_strerror((int)n));
				quit = 1;
			}
			continue;
		}
		pthread_mutex_lock(&mu);
		if (!n) {
			if (active && t - last_data > IDLE_MS)
				active = false;
			pthread_mutex_unlock(&mu);
			continue;
		}
		if (!active) {
			active = first = true;
			stream_id++;
			measured = 0;
			win_start = t;
			win_frames = 0;
		} else {
			win_frames += n;
			if (t - win_start >= (first ? FIRST_WINDOW_MS : WINDOW_MS)) {
				measure(snap(win_frames * 1000.0 / (t - win_start)), first);
				first = false;
				win_start = t;
				win_frames = 0;
			}
		}
		for (snd_pcm_sframes_t i = 0; i < n; i++, head++) {
			ring[head % RING_FRAMES * 2] = tmp[i * 2];
			ring[head % RING_FRAMES * 2 + 1] = tmp[i * 2 + 1];
		}
		if (head - tail > RING_FRAMES)
			tail = head - RING_FRAMES;
		last_data = t;
		pthread_cond_signal(&cv);
		pthread_mutex_unlock(&mu);
	}
	pthread_mutex_lock(&mu);
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&mu);
	return NULL;
}

static snd_pcm_t *open_play(unsigned r)
{
	const char *dev = !spdif ? "disc" : r == 352800 ? "disc_spdif176" : r == 384000 ? "disc_spdif192" : "disc_spdif24";
	unsigned period = PLAY_PERIOD_US, buffer = PLAY_BUFFER_US;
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
	    (err = snd_pcm_hw_params_set_channels(p, hw, 2)) < 0 || (err = snd_pcm_hw_params_set_rate(p, hw, r, 0)) < 0 ||
	    (err = snd_pcm_hw_params_set_period_time_near(p, hw, &period, &dir)) < 0 ||
	    (err = snd_pcm_hw_params_set_buffer_time_near(p, hw, &buffer, &dir)) < 0 || (err = snd_pcm_hw_params(p, hw)) < 0) {
		syslog(LOG_ERR, "%s at %u Hz: %s", dev, r, snd_strerror(err));
		snd_pcm_close(p);
		return NULL;
	}
	snd_pcm_hw_params_get_buffer_size(hw, &size);
	snd_pcm_sw_params_alloca(&sw);
	snd_pcm_sw_params_current(p, sw);
	snd_pcm_sw_params_set_start_threshold(p, sw, r * TARGET_MS / 1000 < size ? r * TARGET_MS / 1000 : size);
	snd_pcm_sw_params(p, sw);
	return p;
}

static void log_stats(long long t)
{
	if (dropped || repeated || underruns || overrun_count)
		syslog(LOG_INFO, "%ld frames dropped, %ld repeated, %ld underruns, %ld overruns, lowest delay %ld ms", dropped, repeated, underruns, overrun_count, lowest_ms);
	dropped = repeated = underruns = overrun_count = 0;
	lowest_ms = -1;
	last_log = t;
}

static void stop(void)
{
	if (!play)
		return;
	snd_pcm_close(play);
	play = NULL;
	syslog(LOG_INFO, "stream stopped");
	log_stats(now_ms());
	report(0);
}

static void start(unsigned r, long long t)
{
	stop();
	settings_load(SETTINGS_PATH);
	spdif = set_get_bool("audio.spdif");
	rate = r;
	fresh = true;
	if (!(play = open_play(r))) {
		retry_at = t + 1000;
		return;
	}
	syslog(LOG_INFO, "stream at %u Hz to %s", r, spdif ? "S/PDIF" : "the DAC");
	report(r);
}

static void make_taps(void)
{
	for (int p = 0; p <= PHASES; p++) {
		double c[HALF_TAPS * 2], sum = 0;

		for (int j = 0; j < HALF_TAPS * 2; j++) {
			double x = j - HALF_TAPS + 1 - (double)p / PHASES;
			c[j] = (x ? sin(M_PI * x) / (M_PI * x) : 1) * (0.5 + 0.5 * cos(M_PI * x / HALF_TAPS));
			sum += c[j];
		}
		for (int j = 0; j < HALF_TAPS * 2; j++)
			taps[p][j] = c[j] / sum;
	}
}

static int32_t clip(double v)
{
	return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)lrint(v);
}

static snd_pcm_sframes_t resample(snd_pcm_sframes_t in, snd_pcm_sframes_t out)
{
	memcpy(src, history, sizeof(history));
	memcpy(src + HALF_TAPS * 4, buf, in * 2 * sizeof(buf[0]));
	memcpy(history, src + in * 2, sizeof(history));
	if (in == out) {
		memcpy(buf, src + HALF_TAPS * 2, in * 2 * sizeof(buf[0]));
		return out;
	}
	for (snd_pcm_sframes_t i = 0; i < out; i++) {
		double pos = (double)i * in / out, f = (pos - (long)pos) * PHASES, l = 0, r = 0;
		const int32_t *x = src + ((long)pos + 1) * 2;
		int p = f;

		f -= p;
		for (int j = 0; j < HALF_TAPS * 2; j++) {
			double t = taps[p][j] + f * (taps[p + 1][j] - taps[p][j]);
			l += t * x[j * 2];
			r += t * x[j * 2 + 1];
		}
		buf[i * 2] = clip(l);
		buf[i * 2 + 1] = clip(r);
	}
	return out;
}

static void prime(void)
{
	static const int32_t silence[256 * 2];
	snd_pcm_sframes_t w;

	fresh = false;
	level = credit = 0;
	settle_left = rate * SETTLE_MS / 1000;
	settle_sum = settle_count = excess = 0;
	memset(history, 0, sizeof(history));
	for (snd_pcm_sframes_t left = rate * TARGET_MS / 1000; left > 0; left -= w)
		if ((w = snd_pcm_writei(play, silence, left < 256 ? left : 256)) < 0)
			break;
	pthread_mutex_lock(&mu);
	tail = head;
	pthread_mutex_unlock(&mu);
}

static snd_pcm_sframes_t settle(snd_pcm_sframes_t n, size_t queued)
{
	snd_pcm_sframes_t delay = 0;

	memset(buf, 0, n * 2 * sizeof(buf[0]));
	if (snd_pcm_state(play) != SND_PCM_STATE_RUNNING || snd_pcm_delay(play, &delay) < 0)
		return n;
	settle_left -= n;
	if (settle_left < (snd_pcm_sframes_t)(rate * SETTLE_MS / 2000)) {
		settle_sum += (double)queued + delay + n;
		settle_count++;
	}
	if (settle_left <= 0) {
		level = rate * TARGET_MS / 1000.0;
		excess = settle_sum / settle_count - level;
	}
	return n;
}

static snd_pcm_sframes_t adjust(snd_pcm_sframes_t n, size_t queued)
{
	snd_pcm_sframes_t delay = 0;
	double target = rate * TARGET_MS / 1000.0, margin = rate * MARGIN_MS / 1000.0, now;
	int step = 0;

	if (snd_pcm_state(play) != SND_PCM_STATE_RUNNING || snd_pcm_delay(play, &delay) < 0)
		return resample(n, n);
	if (lowest_ms < 0 || delay * 1000.0 / rate < lowest_ms)
		lowest_ms = delay * 1000.0 / rate;
	now = (double)queued + delay + n;
	level = level ? level + (now - level) / 32 : now;
	credit += n * MAX_PPM / 1e6;
	if (credit >= 1 && n > HALF_TAPS) {
		if (level > target + margin) {
			step = -1;
			dropped++;
		} else if (level < target - margin) {
			step = 1;
			repeated++;
		}
		credit -= step ? 1 : 0;
	}
	if (credit > 2)
		credit = 2;
	return resample(n, n + step);
}

static void write_frames(snd_pcm_sframes_t n)
{
	int32_t *p = buf;

	while (n > 0 && play) {
		snd_pcm_sframes_t w = snd_pcm_writei(play, p, n);
		if (w == -EAGAIN || w == -EINTR)
			continue;
		if (w < 0) {
			underruns++;
			syslog(LOG_WARNING, "playback: %s, reopening", snd_strerror((int)w));
			snd_pcm_close(play);
			play = open_play(rate);
			fresh = true;
			return;
		}
		p += w * 2;
		n -= w;
	}
}

static void on_signal(int sig)
{
	(void)sig;
	quit = 1;
}

int main(void)
{
	pthread_condattr_t ca;
	pthread_t th;
	int card;
	long long host_rate_at = 0;
	unsigned hosts = 0;

	openlog("discuac", LOG_PERROR, LOG_DAEMON);
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	pthread_condattr_init(&ca);
	pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
	pthread_cond_init(&cv, &ca);
	make_taps();
	report(0);
	while ((card = find_card()) < 0 && !quit)
		sleep(1);
	if (quit || !(cap = open_capture(card)) || pthread_create(&th, NULL, capture_loop, NULL)) {
		sleep(2);
		return 1;
	}
	rate_ctl = open_rate_ctl(card);
	while (!quit) {
		struct timespec ts;
		snd_pcm_sframes_t n = 0;
		unsigned id, m;
		size_t queued;
		long long t, last;

		clock_gettime(CLOCK_MONOTONIC, &ts);
		ts.tv_nsec += 50000000;
		if (ts.tv_nsec >= 1000000000) {
			ts.tv_sec++;
			ts.tv_nsec -= 1000000000;
		}
		pthread_mutex_lock(&mu);
		if (head == tail && !quit)
			pthread_cond_timedwait(&cv, &mu, &ts);
		while (tail < head && n < CHUNK) {
			buf[n * 2] = ring[tail % RING_FRAMES * 2];
			buf[n * 2 + 1] = ring[tail % RING_FRAMES * 2 + 1];
			tail++;
			n++;
		}
		queued = head - tail;
		id = stream_id;
		m = measured;
		last = last_data;
		overrun_count += overruns;
		overruns = 0;
		pthread_mutex_unlock(&mu);
		t = now_ms();
		if (t - last_log >= LOG_EVERY_MS)
			log_stats(t);
		if (!n) {
			if (play && t - last > IDLE_MS)
				stop();
			continue;
		}
		if (t - host_rate_at >= HOST_RATE_MS) {
			hosts = host_rate();
			host_rate_at = t;
		}
		if (rate_ctl) {
			m = hosts;
			if (!m && !play)
				continue;
		}
		if (!play || id != cur_stream) {
			unsigned r = m ? m : kernel_rate();
			if (t < retry_at)
				continue;
			cur_stream = id;
			start(r ? r : 44100, t);
		} else if (m && m != rate) {
			syslog(LOG_INFO, "stream is %u Hz, not %u", m, rate);
			start(m, t);
		}
		if (!play)
			continue;
		if (fresh) {
			prime();
			continue;
		}
		if (excess > 0) {
			snd_pcm_sframes_t cut = excess < n ? excess : n;
			excess -= cut;
			n -= cut;
			memmove(buf, buf + cut * 2, n * 2 * sizeof(buf[0]));
			if (!n)
				continue;
		}
		write_frames(settle_left > 0 ? settle(n, queued) : adjust(n, queued));
	}
	stop();
	if (rate_ctl)
		snd_ctl_close(rate_ctl);
	pthread_join(th, NULL);
	snd_pcm_close(cap);
	return 0;
}
