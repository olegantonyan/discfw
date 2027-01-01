#include "bidi.h"

#include <disc/text.h>
#include <fribidi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FSI 0x2068
#define PDI 0x2069
#define ALM 0x061c
#define ZWSP 0x200b
#define CGJ 0x034f
#define LAM 0x0644
#define LAM_ALEF 0xfef5
#define SHAPED_FIRST 0xfb50
#define SHAPED_LAST 0xfefc
#define RTL_POS 0x8000
#define STACK_CHARS 256

static const uint16_t alefs[] = { 0x0622, 0x0623, 0x0625, 0x0627 };

/* Like LVGL, returns 0 at the end and for bytes that are not UTF-8. */
static uint32_t next_char(const char *s, uint32_t avail, uint32_t *i)
{
	const unsigned char *p = (const unsigned char *)s + *i;
	uint32_t cp;
	int n;

	if (*i >= avail || !p[0])
		return 0;
	n = p[0] < 0x80 ? 1 : p[0] < 0xc0 ? 0 : p[0] < 0xe0 ? 2 : p[0] < 0xf0 ? 3 : p[0] < 0xf8 ? 4 : 0;
	if (!n || avail - *i < (uint32_t)n)
		return 0;
	cp = n == 1 ? p[0] : p[0] & (0x7f >> n);
	for (int k = 1; k < n; k++) {
		if ((p[k] & 0xc0) != 0x80)
			return 0;
		cp = cp << 6 | (p[k] & 0x3f);
	}
	*i += n;
	return cp;
}

static uint32_t count_chars(const char *s, uint32_t avail, uint32_t *bytes)
{
	uint32_t n = 0;

	*bytes = 0;
	while (next_char(s, avail, bytes))
		n++;
	return n;
}

static bool is_control(uint32_t cp)
{
	return cp == ALM || cp == 0x200e || cp == 0x200f || (cp >= 0x202a && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069);
}

static bool is_rtl_char(uint32_t cp)
{
	return cp >= 0x0590 && FRIBIDI_IS_RTL(fribidi_get_bidi_type(cp)) && !is_control(cp);
}

static bool is_strong(uint32_t cp)
{
	return FRIBIDI_IS_STRONG(fribidi_get_bidi_type(cp)) && !is_control(cp);
}

static bool is_mark(uint32_t cp)
{
	return fribidi_get_bidi_type(cp) == FRIBIDI_TYPE_NSM;
}

lv_base_dir_t lv_bidi_detect_base_dir(const char *txt)
{
	uint32_t i = 0, cp, inside = 0;
	size_t len = strlen(txt);
	int depth = 0;

	while ((cp = next_char(txt, len, &i))) {
		if (cp >= 0x2066 && cp <= FSI) {
			depth++;
		} else if (cp == PDI) {
			if (depth)
				depth--;
		} else if (is_strong(cp)) {
			if (!depth)
				return is_rtl_char(cp) ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR;
			if (!inside)
				inside = cp;
		}
	}
	return inside && is_rtl_char(inside) ? LV_BASE_DIR_RTL : LV_BASE_DIR_LTR;
}

bool bidi_is_rtl(const char *s)
{
	return lv_bidi_detect_base_dir(s) == LV_BASE_DIR_RTL;
}

static bool needs_bidi(const char *s, uint32_t len)
{
	uint32_t i = 0, cp;

	while ((cp = next_char(s, len, &i)))
		if (cp >= 0x0590 && (is_control(cp) || is_rtl_char(cp) || fribidi_get_bidi_type(cp) == FRIBIDI_TYPE_AN))
			return true;
	return false;
}

static int char_size(uint32_t cp)
{
	return cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
}

static uint32_t drawn_char(uint32_t cp, FriBidiLevel level)
{
	FriBidiChar mirror;

	if (is_control(cp))
		return cp == ALM ? CGJ : ZWSP;
	if (FRIBIDI_LEVEL_IS_RTL(level) && fribidi_get_mirror_char(cp, &mirror) && char_size(mirror) == char_size(cp))
		return mirror;
	return cp;
}

static void plain_copy(const char *in, char *out, uint32_t len, uint16_t *pos, uint32_t n)
{
	if (out)
		memcpy(out, in, len);
	for (uint32_t i = 0; pos && i < n; i++)
		pos[i] = i;
}

static bool reorder(const char *in, char *out, uint32_t n, FriBidiParType base, uint16_t *pos)
{
	struct work {
		FriBidiStrIndex map;
		FriBidiChar cp;
		FriBidiCharType type;
		FriBidiBracketType bracket;
		FriBidiLevel level;
	};
	_Alignas(uint32_t) char small[STACK_CHARS * sizeof(struct work)];
	char *mem = n <= STACK_CHARS ? small : malloc(n * sizeof(struct work));
	FriBidiStrIndex *map = (FriBidiStrIndex *)mem;
	FriBidiChar *cp = (FriBidiChar *)(map + n);
	FriBidiCharType *type = (FriBidiCharType *)(cp + n);
	FriBidiBracketType *bracket = (FriBidiBracketType *)(type + n);
	FriBidiLevel *level = (FriBidiLevel *)(bracket + n);
	uint32_t i = 0, line = n;
	bool ok = false;

	if (!mem || !n)
		return false;
	for (uint32_t k = 0; k < n; k++) {
		cp[k] = next_char(in, UINT32_MAX, &i);
		map[k] = k;
	}
	/* LVGL leaves the spaces at the end of a line out of its width, so they must stay at the right edge. */
	while (!pos && line && (cp[line - 1] == ' ' || cp[line - 1] == '\n' || cp[line - 1] == '\r'))
		line--;
	fribidi_get_bidi_types(cp, n, type);
	fribidi_get_bracket_types(cp, n, type, bracket);
	if (!line || (fribidi_get_par_embedding_levels_ex(type, bracket, line, &base, level) &&
		      fribidi_reorder_line(0, type, line, 0, base, level, NULL, map))) {
		ok = true;
		for (uint32_t k = 0; k < n; k++) {
			FriBidiStrIndex from = map[k];
			FriBidiLevel l = k < line ? level[from] : 0;
			if (out)
				out += utf8_put(out, drawn_char(cp[from], l));
			if (pos)
				pos[k] = from | (FRIBIDI_LEVEL_IS_RTL(l) ? RTL_POS : 0);
		}
	}
	if (mem != small)
		free(mem);
	return ok;
}

void lv_bidi_process_paragraph(const char *in, char *out, uint32_t len, lv_base_dir_t base, uint16_t *pos, uint16_t n_pos)
{
	uint32_t bytes, n = count_chars(in, len, &bytes);

	(void)n_pos;
	if (out)
		memset(out + bytes, 0, len - bytes + 1);
	if (base == LV_BASE_DIR_AUTO)
		base = lv_bidi_detect_base_dir(in);
	if ((base != LV_BASE_DIR_RTL && !needs_bidi(in, bytes)) ||
	    !reorder(in, out, n, base == LV_BASE_DIR_RTL ? FRIBIDI_PAR_RTL : FRIBIDI_PAR_LTR, pos))
		plain_copy(in, out, bytes, pos, n);
}

static void shape(FriBidiChar *cp, int n)
{
	_Alignas(uint32_t) char small[STACK_CHARS * 6];
	char *mem = n <= STACK_CHARS ? small : malloc(n * 6);
	FriBidiCharType *type = (FriBidiCharType *)mem;
	FriBidiArabicProp *prop = (FriBidiArabicProp *)(type + n);
	FriBidiLevel *level = (FriBidiLevel *)(prop + n);

	if (!mem)
		return;
	memset(level, 1, n);
	fribidi_get_bidi_types(cp, n, type);
	fribidi_get_joining_types(cp, n, prop);
	fribidi_join_arabic(type, n, level, prop);
	fribidi_shape(FRIBIDI_FLAGS_ARABIC, level, n, prop, cp);
	if (mem != small)
		free(mem);
}

static bool is_arabic(uint32_t cp)
{
	return cp >= 0x0620 && cp <= 0x077f;
}

static bool is_alef(uint32_t cp)
{
	for (size_t i = 0; i < sizeof(alefs) / sizeof(alefs[0]); i++)
		if (cp == alefs[i])
			return true;
	return false;
}

/* FriBidi joins lam and alef only side by side: put the marks of the lam after the alef. */
static void join_lam_alef(FriBidiChar *cp, int n)
{
	for (int i = 0; i < n; i++) {
		int k = i + 1;
		if (cp[i] != LAM)
			continue;
		while (k < n && is_mark(cp[k]))
			k++;
		if (k == i + 1 || k == n || !is_alef(cp[k]))
			continue;
		FriBidiChar alef = cp[k];
		memmove(cp + i + 2, cp + i + 1, (k - i - 1) * sizeof(*cp));
		cp[i + 1] = alef;
		i = k;
	}
}

/* An upper bound: shaping turns 2 bytes into 3 at most. */
size_t lv_text_ap_strlen(const char *txt)
{
	size_t len = strlen(txt);
	uint32_t i = 0, cp;

	while ((cp = next_char(txt, len, &i)))
		if (is_arabic(cp))
			return len + len / 2;
	return len;
}

void lv_text_ap_proc(const char *txt, char *out)
{
	FriBidiChar small[STACK_CHARS], *cp;
	uint32_t i = 0, bytes, n = count_chars(txt, strlen(txt), &bytes);
	bool arabic = false;

	cp = n <= STACK_CHARS ? small : malloc(n * sizeof(*cp));
	for (uint32_t k = 0; cp && k < n; k++) {
		cp[k] = next_char(txt, bytes, &i);
		arabic |= is_arabic(cp[k]);
	}
	if (!arabic) {
		memmove(out, txt, bytes);
		out[bytes] = 0;
	} else {
		join_lam_alef(cp, n);
		shape(cp, n);
		for (uint32_t k = 0; k < n; k++)
			if (cp[k] != FRIBIDI_CHAR_FILL)
				out += utf8_put(out, cp[k]);
		*out = 0;
	}
	if (cp != small)
		free(cp);
}

static const uint16_t *unshape_map(void)
{
	static uint16_t map[SHAPED_LAST - SHAPED_FIRST + 1];
	static const FriBidiArabicProp forms[] = { 0, FRIBIDI_MASK_JOINS_RIGHT, FRIBIDI_MASK_JOINS_LEFT,
						   FRIBIDI_MASK_JOINS_RIGHT | FRIBIDI_MASK_JOINS_LEFT };
	static bool ready;
	FriBidiLevel level = 1;

	for (uint32_t c = 0x0621; !ready && c <= 0x06d3; c++) {
		for (size_t f = 0; f < sizeof(forms) / sizeof(forms[0]); f++) {
			FriBidiArabicProp prop = forms[f] | FRIBIDI_MASK_ARAB_SHAPES;
			FriBidiChar cp = c;
			fribidi_shape(FRIBIDI_FLAG_SHAPE_ARAB_PRES, &level, 1, &prop, &cp);
			if (cp >= SHAPED_FIRST && cp <= SHAPED_LAST && !map[cp - SHAPED_FIRST])
				map[cp - SHAPED_FIRST] = c;
		}
	}
	ready = true;
	return map;
}

size_t bidi_unshape(char *out, size_t len, const char *s)
{
	const uint16_t *map = unshape_map();
	uint32_t i = 0, cp, avail = strlen(s);
	size_t o = 0;

	while ((cp = next_char(s, avail, &i)) && o + 5 < len) {
		if (cp >= LAM_ALEF && cp <= SHAPED_LAST) {
			o += utf8_put(out + o, LAM);
			cp = alefs[(cp - LAM_ALEF) / 2];
		} else if (cp >= SHAPED_FIRST && cp < LAM_ALEF && map[cp - SHAPED_FIRST]) {
			cp = map[cp - SHAPED_FIRST];
		}
		o += utf8_put(out + o, cp);
	}
	if (len)
		out[o] = 0;
	return o;
}

const char *bidi_iso(char *buf, size_t len, const char *s)
{
	size_t n = strlen(s);

	if (!needs_bidi(s, n) || len < 7)
		return s;
	if (n > len - 7)
		for (n = len - 7; n && ((unsigned char)s[n] & 0xc0) == 0x80;)
			n--;
	snprintf(buf, len, "\u2068%.*s\u2069", (int)n, s);
	return buf;
}

void bidi_plain(char *out, size_t len, const char *s)
{
	char *w = out;

	bidi_unshape(out, len, s);
	for (const char *r = out; *r;) {
		if (!strncmp(r, "\u2068", 3) || !strncmp(r, "\u2069", 3))
			r += 3;
		else
			*w++ = *r++;
	}
	*w = 0;
}
