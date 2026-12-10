#include "ui.h"
#include "disctrack.h"

#include <stdlib.h>
#include <string.h>

#define DISC_R 105
#define HUB_R 44
#define DISC_CY 140
#define LASER_D 8
#define TICK_MS 100
#define GUESS_BLOCKS 200
#define TEST_PCT 70
#define WRITE_PCT 25

enum bstate { B_PENDING, B_TRIED, B_SAME_DIM, B_WRITTEN_DIM, B_SAME, B_WRITTEN, B_COUNT };

static struct {
	lv_obj_t *root, *disc, *pct, *title, *laser;
	lv_draw_buf_t *buf;
	lv_timer_t *timer;
	struct disctrack t;
	int x, y, pct_shown;
	uint8_t *state;
	lv_color_t base, pal[B_COUNT];
	uint32_t test_tick;
	int test_elapsed;
} v;

static void set_palette(void)
{
	v.base = lv_color_hex(0x1c1c1c);
	v.pal[B_PENDING] = lv_color_hex(0x2e2e2e);
	v.pal[B_TRIED] = lv_color_hex(0x444444);
	v.pal[B_SAME_DIM] = lv_color_hex(0x6a6a6a);
	v.pal[B_WRITTEN_DIM] = lv_color_mix(app.accent, v.base, LV_OPA_50);
	v.pal[B_SAME] = lv_color_hex(0xa8a8a8);
	v.pal[B_WRITTEN] = app.accent;
}

static void paint_px(int x, int y)
{
	size_t i = (size_t)y * (size_t)v.t.size + (size_t)x;
	uint8_t *px = v.buf->data + (size_t)y * v.buf->header.stride + (size_t)x * 4;
	lv_color_t c = lv_color_mix(v.base, lv_color_black(), v.t.body[i]);

	if (v.t.idx[i] != TRACK_NONE)
		c = lv_color_mix(v.pal[v.state[v.t.idx[i]]], c, v.t.cov[i]);
	px[0] = c.blue;
	px[1] = c.green;
	px[2] = c.red;
	px[3] = 0xff;
}

static void paint_all(void)
{
	for (int y = 0; y < v.t.size; y++)
		for (int x = 0; x < v.t.size; x++)
			paint_px(x, y);
	lv_obj_invalidate(v.disc);
}

static void paint_block(int b)
{
	struct disctrack_box bx = v.t.box[b];
	lv_area_t a;

	if (bx.x1 < 0)
		return;
	for (int y = bx.y0; y <= bx.y1; y++)
		for (int x = bx.x0; x <= bx.x1; x++)
			if (v.t.idx[(size_t)y * (size_t)v.t.size + (size_t)x] == b)
				paint_px(x, y);
	lv_obj_get_coords(v.disc, &a);
	lv_area_set(&a, a.x1 + bx.x0, a.y1 + bx.y0, a.x1 + bx.x1, a.y1 + bx.y1);
	lv_obj_invalidate_area(v.disc, &a);
}

static bool build(int n)
{
	free(v.state);
	disctrack_free(&v.t);
	v.state = calloc((size_t)n, 1);
	if (!v.state || !disctrack_init(&v.t, n, DISC_R, HUB_R))
		return false;
	if (!v.buf || (int)v.buf->header.w != v.t.size) {
		if (v.buf)
			lv_draw_buf_destroy(v.buf);
		v.buf = lv_draw_buf_create((uint32_t)v.t.size, (uint32_t)v.t.size, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
		if (!v.buf)
			return false;
		lv_canvas_set_draw_buf(v.disc, v.buf);
		v.x = (SCR_W - v.t.size) / 2;
		v.y = DISC_CY - v.t.size / 2;
		lv_obj_set_pos(v.disc, v.x, v.y);
		lv_obj_update_layout(v.disc);
	}
	paint_all();
	return true;
}

static int block_state(const char *phase, int b, int mapped, int tried, int done)
{
	char c = b < mapped ? app.sys.ota.map[b] : '.';

	if (!strcmp(phase, "test"))
		return b < tried ? B_TRIED : B_PENDING;
	if (!strcmp(phase, "write"))
		return c == 'w' ? B_WRITTEN_DIM : c == 'u' ? B_SAME_DIM : B_TRIED;
	if (!strcmp(phase, "check")) {
		if (c == 'w')
			return b < done ? B_WRITTEN : B_WRITTEN_DIM;
		return b < done ? B_SAME : B_SAME_DIM;
	}
	if (!strcmp(phase, "restart"))
		return c == 'w' ? B_WRITTEN : c == 'u' ? B_SAME : B_PENDING;
	return B_PENDING;
}

static void render(void)
{
	const char *phase = app.sys.ota.phase, *title = "Installing update";
	int n = app.sys.ota.blocks > 0 ? app.sys.ota.blocks : GUESS_BLOCKS, done = app.sys.ota.done, tried = 0, pct = -1;
	int mapped = (int)strlen(app.sys.ota.map);
	float pos = -1;

	if (n != v.t.n && !build(n))
		return;
	if (!strcmp(phase, "test")) {
		int dur = app.sys.ota.dur, el = v.test_elapsed + (int)lv_tick_elaps(v.test_tick);
		float f = dur > 0 ? (float)LV_MIN(el, dur) / (float)dur : 0;

		title = "Trying the new version";
		tried = (int)(f * (float)n);
		pos = (float)tried;
		pct = (int)(f * TEST_PCT);
	} else if (!strcmp(phase, "write")) {
		pos = (float)done;
		pct = TEST_PCT + done * WRITE_PCT / n;
	} else if (!strcmp(phase, "check")) {
		title = "Checking the update";
		pos = (float)done;
		pct = TEST_PCT + WRITE_PCT + done * (100 - TEST_PCT - WRITE_PCT) / n;
	} else if (!strcmp(phase, "restart")) {
		title = "Restarting";
	}
	for (int b = 0; b < n; b++) {
		int s = block_state(phase, b, mapped, tried, done);

		if (s != v.state[b]) {
			v.state[b] = (uint8_t)s;
			paint_block(b);
		}
	}
	if (strcmp(lv_label_get_text(v.title), title))
		lv_label_set_text(v.title, title);
	pct = pct < 0 ? -1 : LV_CLAMP(0, pct, 100);
	lv_obj_set_hidden(v.pct, pct < 0);
	if (pct >= 0 && pct != v.pct_shown)
		lv_label_set_text_fmt(v.pct, "%d %%", pct);
	v.pct_shown = pct;
	lv_obj_set_hidden(v.laser, pos < 0 || pos >= (float)n);
	if (pos >= 0 && pos < (float)n) {
		float x, y;

		disctrack_point(&v.t, pos, &x, &y);
		lv_obj_set_pos(v.laser, v.x + (int)(x + 0.5f) - LASER_D / 2, v.y + (int)(y + 0.5f) - LASER_D / 2);
	}
}

static void on_tick(lv_timer_t *t)
{
	(void)t;
	if (!strcmp(app.sys.ota.phase, "test"))
		render();
}

static void close_view(void)
{
	if (!v.root)
		return;
	lv_timer_delete(v.timer);
	lv_obj_delete(v.root);
	if (v.buf)
		lv_draw_buf_destroy(v.buf);
	disctrack_free(&v.t);
	free(v.state);
	memset(&v, 0, sizeof(v));
}

static void open_view(void)
{
	lv_obj_t *text, *warn;

	set_palette();
	v.pct_shown = -1;
	v.root = ui_fullscreen_overlay();
	v.disc = lv_canvas_create(v.root);
	v.laser = lv_obj_create(v.root);
	lv_obj_remove_style_all(v.laser);
	lv_obj_set_size(v.laser, LASER_D, LASER_D);
	lv_obj_set_style_radius(v.laser, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(v.laser, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(v.laser, LV_OPA_COVER, 0);
	v.pct = ui_label(v.root, app.font.l, "");
	lv_obj_align(v.pct, LV_ALIGN_TOP_MID, 0, DISC_CY - lv_font_get_line_height(app.font.l) / 2);
	text = lv_obj_create(v.root);
	lv_obj_remove_style_all(text);
	lv_obj_set_size(text, 300, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(text, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(text, 6, 0);
	lv_obj_align(text, LV_ALIGN_TOP_MID, 0, DISC_CY + DISC_R + 14);
	v.title = ui_label(text, app.font.l, "");
	lv_obj_set_width(v.title, LV_PCT(100));
	lv_obj_set_style_text_align(v.title, LV_TEXT_ALIGN_CENTER, 0);
	warn = ui_label(text, app.font.s, "Don't turn off the player");
	lv_obj_set_style_text_color(warn, lv_color_hex(0x9a9a9a), 0);
	v.timer = lv_timer_create(on_tick, TICK_MS, NULL);
}

void ota_overlay_update(void)
{
	if (strcmp(app.sys.ota.state, "installing")) {
		close_view();
		return;
	}
	if (!v.root)
		open_view();
	v.test_elapsed = app.sys.ota.dur - app.sys.ota.left;
	v.test_tick = lv_tick_get();
	render();
	lv_obj_move_foreground(v.root);
}
