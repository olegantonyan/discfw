#include "md.h"
#include "ui.h"

#include <disc/paths.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct credit {
	char *title, *sub, *details;
};

struct credits {
	lv_obj_t *scr, *list;
	struct credit *v;
	int n;
};

static const char *file_of(const char *which)
{
	return disc_share_path(!strcmp(which, "blobs") ? "blobs.tsv" : "packages.tsv");
}

static char *field(char **s)
{
	char *f = *s, *tab;

	if (!f)
		return strdup("");
	tab = strchr(f, '\t');
	*s = tab ? tab + 1 : NULL;
	if (tab)
		*tab = 0;
	return strdup(f);
}

static void unescape(char *s)
{
	char *w = s;

	for (; *s; s++)
		if (s[0] == '\\' && s[1] == 'n') {
			*w++ = '\n';
			s++;
		} else {
			*w++ = *s;
		}
	*w = 0;
}

static void load(struct credits *c, const char *path)
{
	FILE *f = fopen(path, "r");
	char *line = NULL;
	size_t cap = 0;
	ssize_t len;

	while (f && (len = getline(&line, &cap, f)) > 0) {
		char *s = line;
		struct credit *e;

		line[strcspn(line, "\r\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		c->v = realloc(c->v, (c->n + 1) * sizeof(*c->v));
		e = &c->v[c->n++];
		e->title = field(&s);
		e->sub = field(&s);
		e->details = field(&s);
		unescape(e->details);
	}
	free(line);
	if (f)
		fclose(f);
}

static void unload(struct credits *c)
{
	for (int i = 0; i < c->n; i++) {
		free(c->v[i].title);
		free(c->v[i].sub);
		free(c->v[i].details);
	}
	free(c->v);
}

int about_entries(const char *which)
{
	struct credits c = { 0 };

	load(&c, file_of(which));
	unload(&c);
	return c.n;
}

static int count(void *ctx)
{
	return ((struct credits *)ctx)->n;
}

static void row(void *ctx, int idx, struct vrow *r)
{
	struct credit *e = &((struct credits *)ctx)->v[idx];

	snprintf(r->text, sizeof(r->text), "%s", e->title);
	snprintf(r->sub, sizeof(r->sub), "%s", e->sub);
	if (e->details[0])
		r->icon = LV_SYMBOL_RIGHT;
}

static void click(void *ctx, int idx)
{
	struct credit *e = &((struct credits *)ctx)->v[idx];

	if (e->details[0])
		ui_info(e->title, e->details);
}

static const struct vlist_ops ops = { .count = count, .row = row, .click = click };

static void on_delete(lv_event_t *e)
{
	struct credits *c = lv_event_get_user_data(e);

	unload(c);
	free(c);
}

static lv_obj_t *create(void *arg)
{
	struct credits *c = calloc(1, sizeof(*c));
	const char *which = arg;

	load(c, file_of(which));
	c->scr = ui_screen(!strcmp(which, "blobs") ? "Stock firmware" : "Open source", NULL);
	c->list = vlist_create(c->scr, &ops, c);
	lv_obj_set_size(c->list, SCR_W, SCR_H - CONTENT_Y);
	lv_obj_set_pos(c->list, 0, CONTENT_Y);
	vlist_set_empty(c->list, "List not found");
	vlist_reload(c->list);
	lv_obj_add_event_cb(c->scr, on_delete, LV_EVENT_DELETE, c);
	return c->scr;
}

const struct screen_ops scr_credits = { .name = "credits", .create = create };

static lv_obj_t *wrapped(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
	lv_obj_t *l = ui_label(parent, font, text);

	lv_obj_set_width(l, LV_PCT(100));
	lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_style_text_color(l, color, 0);
	return l;
}

static void bullet(lv_obj_t *box, const char *text)
{
	lv_obj_t *row = lv_obj_create(box);

	lv_obj_remove_style_all(row);
	lv_obj_set_clickable(row, false);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(row, 6, 0);
	ui_label(row, app.font.s, "•");
	lv_obj_set_flex_grow(wrapped(row, app.font.s, lv_color_white(), text), 1);
}

static lv_obj_t *changelog_create(void *arg)
{
	bool offered = arg && !strcmp(arg, "update");
	lv_obj_t *scr = ui_screen(offered ? "What's new" : "Changelog", NULL), *box = ui_text_box(scr), *l;
	FILE *f = fopen(offered ? disc_run_path("ota.changelog.md") : disc_share_path("CHANGELOG.md"), "r");
	struct md_block *v = NULL;
	int n = 0;

	if (f) {
		n = md_read(f, &v);
		fclose(f);
	}
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(box, 6, 0);
	for (int i = 0; i < n; i++)
		switch (v[i].kind) {
		case MD_HEADING:
			if (v[i].level <= 2) {
				l = wrapped(box, app.font.l, lv_color_white(), v[i].text);
				lv_obj_set_style_pad_top(l, i ? 18 : 0, 0);
			} else {
				lv_obj_set_style_pad_top(wrapped(box, app.font.s, app.accent, v[i].text), 4, 0);
			}
			break;
		case MD_ITEM:
			bullet(box, v[i].text);
			break;
		case MD_PARA:
			wrapped(box, app.font.s, lv_color_white(), v[i].text);
			break;
		}
	if (!n)
		wrapped(box, app.font.s, lv_color_hex(0x8a8a8a), "Changelog not found");
	md_free(v, n);
	return scr;
}

const struct screen_ops scr_changelog = { .name = "changelog", .create = changelog_create };

void about_qr(void)
{
	lv_obj_t *root = ui_modal(NULL, NULL), *qr, *l;

	qr = lv_qrcode_create(root);
	lv_qrcode_set_size(qr, 180);
	lv_qrcode_set_dark_color(qr, lv_color_black());
	lv_qrcode_set_light_color(qr, lv_color_white());
	lv_qrcode_set_quiet_zone(qr, true);
	lv_qrcode_update(qr, "https://" DISCFW_REPO, strlen("https://" DISCFW_REPO));
	lv_obj_align(qr, LV_ALIGN_CENTER, 0, -18);
	l = ui_label(root, app.font.s, DISCFW_REPO);
	lv_obj_align(l, LV_ALIGN_CENTER, 0, 96);
}
