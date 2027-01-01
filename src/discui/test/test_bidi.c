#include "bidi.h"
#include "check.h"

#include <string.h>

#define LTR LV_BASE_DIR_LTR
#define RTL LV_BASE_DIR_RTL

static void expect(int line, const char *got, const char *want, const char *in)
{
	if (!strcmp(got, want))
		return;
	fprintf(stderr, "line %d: [%s]\n  got  ", line, in);
	for (const char *p = got; *p; p++)
		fprintf(stderr, "%02x", (unsigned char)*p);
	fprintf(stderr, "\n  want ");
	for (const char *p = want; *p; p++)
		fprintf(stderr, "%02x", (unsigned char)*p);
	fprintf(stderr, "\n");
	check_failed++;
}

static void visual(const char *in, lv_base_dir_t base, char *out)
{
	lv_bidi_process_paragraph(in, out, strlen(in), base, NULL, 0);
}

/* `want` is the string from left to right on the screen, letter by letter. */
static void order(int line, const char *in, lv_base_dir_t base, const char *want)
{
	char out[512];

	CHECK(lv_bidi_detect_base_dir(in) == base);
	visual(in, LV_BASE_DIR_AUTO, out);
	expect(line, out, want, in);
}

/* Hebrew letters one by one, so that an editor cannot reorder the expectations. */
#define A "\u05d0"
#define B "\u05d1"
#define G "\u05d2"
#define D "\u05d3"

static void test_hebrew(void)
{
	order(__LINE__, A B G, RTL, G B A);
	order(__LINE__, A B " 2001-2005", RTL, "2001-2005 " B A);
	order(__LINE__, A B " 12:34", RTL, "12:34 " B A);
	order(__LINE__, A B " 1/2", RTL, "1/2 " B A);
	order(__LINE__, A B " 50%", RTL, "50% " B A);
	order(__LINE__, A B " 3.5", RTL, "3.5 " B A);
	order(__LINE__, "#1 " A B, RTL, B A " #1");
	order(__LINE__, "01 " A B ".flac", RTL, "flac." B A " 01");
	order(__LINE__, A B " \"" G D "\"", RTL, "\"" D G "\" " B A);
	order(__LINE__, A B " (" G D ")", RTL, "(" D G ") " B A);
	order(__LINE__, A B " (Live)", RTL, "(Live) " B A);
	order(__LINE__, A B "!", RTL, "!" B A);
	order(__LINE__, A B " feat. John Smith", RTL, "feat. John Smith " B A);
	order(__LINE__, A " · " B, RTL, B " · " A);
	order(__LINE__, A " – " B, RTL, B " – " A);
	order(__LINE__, A " — " B, RTL, B " — " A);
	order(__LINE__, "Live at " A B " 2019", LTR, "Live at 2019 " B A);
	order(__LINE__, "Rock " A B " 2001-2005", LTR, "Rock 2001-2005 " B A);
	order(__LINE__, "Band – " A " – " B, LTR, "Band – " B " – " A);
	/* A vowel mark has no width and is drawn over the letter that follows it. */
	order(__LINE__, A "\u05b8" B, RTL, B "\u05b8" A);
}

static void test_plain(void)
{
	order(__LINE__, "", LTR, "");
	order(__LINE__, "Song (Live) 2001-2005", LTR, "Song (Live) 2001-2005");
	order(__LINE__, "0:00 / 3:20", LTR, "0:00 / 3:20");
	order(__LINE__, "Ёлка «Снег» 日本語", LTR, "Ёлка «Снег» 日本語");
	order(__LINE__, "a\u200eb", LTR, "a\u200bb");
}

static void test_isolates(void)
{
	char a[64], b[64], line[256];

	CHECK(!strcmp(bidi_iso(a, sizeof(a), "Plain"), "Plain"));
	bidi_iso(a, sizeof(a), A B);
	CHECK(!strcmp(a, "\u2068" A B "\u2069"));
	snprintf(line, sizeof(line), "Added 3 to \"%s\", 2 not found", a);
	order(__LINE__, line, LTR, "Added 3 to \"\u200b" B A "\u200b\", 2 not found");
	snprintf(line, sizeof(line), "\"%s\" already exists", a);
	order(__LINE__, line, LTR, "\"\u200b" B A "\u200b\" already exists");
	snprintf(line, sizeof(line), "%s · %d", a, 1999);
	order(__LINE__, line, RTL, "1999 · \u200b" B A "\u200b");
	snprintf(line, sizeof(line), "%s — %s", a, bidi_iso(b, sizeof(b), G "!"));
	order(__LINE__, line, RTL, "\u200b!" G "\u200b — \u200b" B A "\u200b");
	snprintf(line, sizeof(line), "%s · %s", a, bidi_iso(b, sizeof(b), "Album"));
	order(__LINE__, line, LTR, "\u200b" B A "\u200b · Album");

	bidi_iso(a, 12, A B G D);
	CHECK(!strcmp(a, "\u2068" A B "\u2069"));
	bidi_plain(line, sizeof(line), "x \u2068" A B "\u2069 \ufefb");
	CHECK(!strcmp(line, "x " A B " \u0644\u0627"));
}

static void shaped(int line, const char *in, const char *want)
{
	char once[512], twice[512], back[512];

	lv_text_ap_proc(in, once);
	expect(line, once, want, in);
	CHECK(strlen(once) <= lv_text_ap_strlen(in));
	strcpy(twice, once);
	lv_text_ap_proc(twice, twice);
	expect(line, twice, once, in);
	bidi_unshape(back, sizeof(back), once);
	if (!strstr(in, "\u0644\u064e\u0627"))
		expect(line, back, in, in);
}

static void test_arabic(void)
{
	order(__LINE__, "\u0623 \u0661\u0662\u0663", RTL, "\u0661\u0662\u0663 \u0623");
	order(__LINE__, "\u0633 \u06f1\u06f3\u06f5\u06f2", RTL, "\u06f1\u06f3\u06f5\u06f2 \u0633");
	order(__LINE__, "\u0623 1999", RTL, "1999 \u0623");
	/* A zero-width non-joiner does not split a word, also in a left-to-right line. */
	order(__LINE__, "Song \u0645\u06cc\u200c\u062e\u0648", LTR, "Song \u0648\u062e\u200c\u06cc\u0645");

	shaped(__LINE__, "\u0660\u0661\u0662\u0663\u0664\u0665\u0666\u0667\u0668\u0669", "\u0660\u0661\u0662\u0663\u0664\u0665\u0666\u0667\u0668\u0669");
	shaped(__LINE__, "\u06f0\u06f1\u06f2\u06f3\u06f4\u06f5\u06f6\u06f7\u06f8\u06f9", "\u06f0\u06f1\u06f2\u06f3\u06f4\u06f5\u06f6\u06f7\u06f8\u06f9");
	/* salam, without and with vowel marks */
	shaped(__LINE__, "\u0633\u0644\u0627\u0645", "\ufeb3\ufefc\ufee1");
	shaped(__LINE__, "\u0633\u064e\u0644\u064e\u0627\u0645\u064c", "\ufeb3\u064e\ufefc\u064e\ufee1\u064c");
	shaped(__LINE__, "\u0644\u0627\u064b", "\ufefb\u064b");
	shaped(__LINE__, "\u0644\u0622 \u0644\u0623 \u0644\u0625", "\ufef5 \ufef7 \ufef9");
	/* beh: isolated, initial, medial, final */
	shaped(__LINE__, "\u0628", "\ufe8f");
	shaped(__LINE__, "\u0628\u0628\u0628", "\ufe91\ufe92\ufe90");
	/* Persian gaf, peh, yeh and a non-joiner */
	shaped(__LINE__, "\u06af\u067e\u06cc", "\ufb94\ufb59\ufbfd");
	shaped(__LINE__, "\u0645\u06cc\u200c\u062e", "\ufee3\ufbfd\u200c\ufea5");
	/* Urdu tteh, noon ghunna, yeh barree */
	shaped(__LINE__, "\u0679\u0648\u0679\u0627", "\ufb68\ufeee\ufb68\ufe8e");
	shaped(__LINE__, "\u0645\u06ba \u0645\u06d2", "\ufee3\ufb9f \ufee3\ufbaf");
	shaped(__LINE__, "Plain Ёлка " A B, "Plain Ёлка " A B);
}

static void test_contract(void)
{
	static const char *const in[] = { "Live at " A B " 2019", A B " (Live) 12:34 ", "Song \u0623 \u0661\u0662", "Plain", "\u2068" A "\u2069 x\u061c" };
	char out[256], longer[4096] = "";
	uint16_t pos[256];

	for (size_t t = 0; t < sizeof(in) / sizeof(in[0]); t++) {
		for (int rtl = 0; rtl < 2; rtl++) {
			size_t len = strlen(in[t]), n = 0;
			bool seen[256] = { false };

			for (const char *p = in[t]; *p; p++)
				n += (*p & 0xc0) != 0x80;
			memset(out, 'x', sizeof(out));
			lv_bidi_process_paragraph(in[t], out, len, rtl ? RTL : LTR, pos, n);
			CHECK(strlen(out) == len);
			for (size_t i = 0; i < n; i++) {
				size_t from = pos[i] & 0x7fff;
				CHECK(from < n && !seen[from]);
				if (from < n)
					seen[from] = true;
			}
			CHECK(!strstr(out, "\u2068") && !strstr(out, "\u2069") && !strstr(out, "\u061c"));
			lv_bidi_process_paragraph(in[t], NULL, len, rtl ? RTL : LTR, pos, n);
		}
	}
	lv_bidi_process_paragraph(A B " x", out, strlen(A B " x"), RTL, pos, 4);
	CHECK(pos[0] == 3 && pos[1] == (2 | 0x8000) && pos[2] == (1 | 0x8000) && pos[3] == (0 | 0x8000));

	/* The space at the end of a wrapped line stays at its right edge. */
	visual(A B " ", RTL, out);
	CHECK(!strcmp(out, B A " "));

	/* A cut or broken character ends the text. */
	memset(out, 'x', sizeof(out));
	lv_bidi_process_paragraph(A B, out, 3, RTL, NULL, 0);
	CHECK(!strcmp(out, A) && !out[3]);
	lv_bidi_process_paragraph(A "\xff" B, out, 5, RTL, NULL, 0);
	CHECK(!strcmp(out, A));
	lv_text_ap_proc("ab\xff" "cd", out);
	CHECK(!strcmp(out, "ab"));

	for (int i = 0; i < 400; i++)
		strcat(longer, i % 7 ? "\u0628" : " ");
	lv_text_ap_proc(longer, longer + 1500);
	char *big = malloc(strlen(longer) + 1);
	visual(longer, RTL, big);
	CHECK(strlen(big) == strlen(longer));
	free(big);
}

int main(void)
{
	test_hebrew();
	test_plain();
	test_isolates();
	test_arabic();
	test_contract();
	CHECK_DONE();
}
