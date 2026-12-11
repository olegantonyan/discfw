#include "../../common/test/check.h"
#include "../power.h"
#include "../usbhost.h"

#include <alsa/asoundlib.h>
#include <disc/kv.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOT "test/usbhost-root"
#define CONTROL "/sys/bus/i2c/devices/2-0022/control/"
#define ROLE "/sys/class/usb_role/13500000.otg_new-role-switch/role"
#define DEVICES "/sys/bus/usb/devices/"
#define TICK_MS 250

static int vbus, boost_offs;
static long long now = 1000;

int power_vbus(bool fresh)
{
	(void)fresh;
	return vbus;
}

void power_boost_off(void)
{
	boost_offs++;
	vbus = 0;
}

int vol_att_cdb(int pct)
{
	return (100 - pct) * 100;
}

static void mkdirs(const char *path)
{
	char p[256];

	snprintf(p, sizeof(p), "%s", path);
	for (char *s = p + 1; *s; s++)
		if (*s == '/') {
			*s = 0;
			mkdir(p, 0755);
			*s = '/';
		}
	mkdir(p, 0755);
}

static void put(const char *rel, const char *text)
{
	char path[256], dir[256];
	FILE *f;

	snprintf(path, sizeof(path), ROOT "%s", rel);
	snprintf(dir, sizeof(dir), "%s", path);
	*strrchr(dir, '/') = 0;
	mkdirs(dir);
	f = fopen(path, "w");
	fputs(text, f);
	fclose(f);
}

static void del(const char *rel)
{
	char cmd[300];

	snprintf(cmd, sizeof(cmd), "rm -rf " ROOT "%s", rel);
	CHECK(system(cmd) == 0);
}

static void get(const char *rel, char *out, size_t len)
{
	char path[256];
	FILE *f;

	snprintf(path, sizeof(path), ROOT "%s", rel);
	out[0] = 0;
	if ((f = fopen(path, "r"))) {
		if (!fgets(out, len, f))
			out[0] = 0;
		fclose(f);
	}
	out[strcspn(out, "\n")] = 0;
}

static void typec(const char *state, const char *data_role)
{
	put(CONTROL "typec_state", state);
	put(CONTROL "data_role", data_role);
}

static void device(const char *name, bool bound)
{
	char rel[128];

	snprintf(rel, sizeof(rel), DEVICES "%s/idVendor", name);
	put(rel, "05e3\n");
	snprintf(rel, sizeof(rel), DEVICES "%s:1.0/bInterfaceClass", name);
	put(rel, "09\n");
	if (bound) {
		snprintf(rel, sizeof(rel), DEVICES "%s:1.0/driver/bind", name);
		put(rel, "");
	}
}

static void unplug_devices(void)
{
	del(DEVICES "1-1*");
	del("/proc/asound/card7");
}

static void run(int ms)
{
	for (int t = 0; t < ms; t += TICK_MS) {
		now += TICK_MS;
		usbhost_tick(now);
	}
}

static const char *field(const char *key)
{
	static char out[64];
	struct kvbuf b;

	kv_init(&b);
	usbhost_status(&b);
	kv_end(&b);
	if (!kv_get(b.s, key, out, sizeof(out)))
		out[0] = 0;
	kv_free(&b);
	return out;
}

static const char *role(void)
{
	static char out[16];

	get(ROLE, out, sizeof(out));
	return out;
}

static void fresh(const char *mode)
{
	CHECK(system("rm -rf " ROOT) == 0);
	put("/run/discfw.mode", mode);
	put(ROLE, "device");
	put(DEVICES "usb1/idVendor", "1d6b\n");
	put(DEVICES "1-0:1.0/driver/bind", "");
	typec("2 Unattached", "UFP");
	vbus = 0;
	boost_offs = 0;
	usbhost_init(now);
}

static void unplug(void)
{
	unplug_devices();
	typec("2 Unattached", "UFP");
	run(TICK_MS);
}

static void test_pd_hub_powers_player(void)
{
	fresh("player");
	typec("4 AttachedSink", "DFP");
	vbus = 1;
	run(1000);
	CHECK(!strcmp(role(), "host"));
	CHECK(!strcmp(field("state"), "host"));
	CHECK(!strcmp(field("port"), "sink"));
	device("1-1", true);
	device("1-1.4", true);
	run(15000);
	CHECK(!strcmp(field("state"), "host"));
	CHECK(!strcmp(role(), "host"));
	unplug();
	CHECK(!strcmp(field("state"), "off"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 0);
}

static void test_charger_or_pc_without_data_role(void)
{
	fresh("player");
	typec("4 AttachedSink", "UFP");
	vbus = 1;
	run(15000);
	CHECK(!strcmp(field("state"), "off"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 0);
}

static void test_pd_hub_without_devices_is_refused_without_boost_change(void)
{
	fresh("player");
	typec("4 AttachedSink", "DFP");
	vbus = 1;
	run(12000);
	CHECK(!strcmp(field("state"), "unsupported"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 0);
	unplug();
	CHECK(!strcmp(field("state"), "off"));
}

static void test_pd_hub_outside_player_mode(void)
{
	fresh("storage");
	typec("4 AttachedSink", "DFP");
	vbus = 1;
	run(1000);
	CHECK(!strcmp(field("state"), "unsupported"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 0);
	unplug();
}

static void test_plain_hub_stays_powered(void)
{
	fresh("player");
	typec("6 AttachedSource", "DFP");
	vbus = VBUS_OTG;
	run(500);
	CHECK(!strcmp(role(), "host"));
	CHECK(!strcmp(field("port"), "source"));
	device("1-1", true);
	run(15000);
	CHECK(!strcmp(field("state"), "host"));
	CHECK(boost_offs == 0);
	device("1-1.1", true);
	device("1-1.2", true);
	del(DEVICES "1-1.2");
	del(DEVICES "1-1.2:1.0");
	run(3000);
	CHECK(!strcmp(field("state"), "host"));
	unplug();
	CHECK(!strcmp(field("state"), "off"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 1);
}

static void test_device_without_driver_is_refused(void)
{
	fresh("player");
	typec("6 AttachedSource", "DFP");
	vbus = VBUS_OTG;
	run(500);
	device("1-1", false);
	run(1500);
	CHECK(!strcmp(field("state"), "host"));
	run(1000);
	CHECK(!strcmp(field("state"), "unsupported"));
	CHECK(!strcmp(role(), "device"));
	CHECK(boost_offs == 1);
	run(5000);
	CHECK(!strcmp(field("state"), "unsupported"));
	unplug();
	CHECK(!strcmp(field("state"), "off"));
	CHECK(boost_offs == 1);
}

static void test_nothing_enumerates(void)
{
	fresh("player");
	typec("6 AttachedSource", "DFP");
	vbus = VBUS_OTG;
	run(9000);
	CHECK(!strcmp(field("state"), "host"));
	run(3000);
	CHECK(!strcmp(field("state"), "unsupported"));
	CHECK(boost_offs == 1);
	unplug();
}

static void test_dac_behind_hub(void)
{
	fresh("player");
	typec("6 AttachedSource", "DFP");
	vbus = VBUS_OTG;
	run(500);
	device("1-1", true);
	run(3000);
	put("/proc/asound/card7/usbid", "2972:0055\n");
	put("/proc/asound/card7/pcm0p", "");
	put("/proc/asound/card7/id", "KA5\n");
	put("/sys/class/sound/card7/id", "KA5\n");
	run(1000);
	CHECK(!strcmp(field("state"), "ready"));
	CHECK(!strcmp(field("id"), "2972:0055"));
	{
		char id[16];

		get("/sys/class/sound/card7/id", id, sizeof(id));
		CHECK(!strcmp(id, "DiscUSB"));
	}
	del("/proc/asound/card7");
	run(TICK_MS);
	CHECK(!strcmp(field("state"), "host"));
	run(15000);
	CHECK(!strcmp(field("state"), "host"));
	unplug();
	CHECK(boost_offs == 1);
}

static void test_port_role_change(void)
{
	fresh("player");
	typec("6 AttachedSource", "DFP");
	vbus = VBUS_OTG;
	run(500);
	device("1-1", true);
	run(1000);
	CHECK(!strcmp(field("port"), "source"));
	typec("4 AttachedSink", "DFP");
	run(TICK_MS);
	CHECK(!strcmp(field("state"), "off"));
	CHECK(boost_offs == 1);
	vbus = 1;
	run(1000);
	CHECK(!strcmp(field("state"), "host"));
	CHECK(!strcmp(field("port"), "sink"));
	CHECK(!strcmp(role(), "host"));
	unplug();
	CHECK(boost_offs == 1);
}

static void test_restart_keeps_session(void)
{
	fresh("player");
	typec("4 AttachedSink", "DFP");
	vbus = 1;
	run(1000);
	device("1-1", true);
	usbhost_init(now);
	CHECK(!strcmp(field("state"), "host"));
	CHECK(!strcmp(field("port"), "sink"));
	run(15000);
	CHECK(!strcmp(field("state"), "host"));
	CHECK(!strcmp(role(), "host"));
	unplug();
	CHECK(!strcmp(role(), "device"));
}

static void alsa_quiet(const char *file, int line, const char *function, int err, const char *fmt, ...)
{
	(void)file;
	(void)line;
	(void)function;
	(void)err;
	(void)fmt;
}

int main(void)
{
	snd_lib_error_set_handler(alsa_quiet);
	setenv("DISC_RUN_DIR", ROOT "/run", 1);
	setenv("DISC_DATA_DIR", ROOT "/data", 1);
	setenv("ALSA_CONFIG_PATH", "/dev/null", 1);
	test_pd_hub_powers_player();
	test_charger_or_pc_without_data_role();
	test_pd_hub_without_devices_is_refused_without_boost_change();
	test_pd_hub_outside_player_mode();
	test_plain_hub_stays_powered();
	test_device_without_driver_is_refused();
	test_nothing_enumerates();
	test_dac_behind_hub();
	test_port_role_change();
	test_restart_keeps_session();
	CHECK(system("rm -rf " ROOT) == 0);
	CHECK_DONE();
}
