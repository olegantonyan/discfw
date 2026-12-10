#include "check.h"
#include "md.h"

#include <string.h>

static const char doc[] = "# Changelog\n"
			  "Intro\n"
			  "line two.\n"
			  "\n"
			  "## [1.0.1] - nightly\r\n"
			  "\n"
			  "### Added\n"
			  "\n"
			  "- One `code` item\n"
			  "- Two, wrapped\n"
			  "  onto a second line\n"
			  "* Star\n"
			  "+ Plus\n"
			  "\n"
			  "### Fixed\n"
			  "\n"
			  "## [1.0.0] - 8.12.2026\n"
			  "#hashtag\n"
			  "-not an item\n"
			  "####### seven\n";

static const struct md_block want[] = {
	{ MD_HEADING, 1, "Changelog" },
	{ MD_PARA, 0, "Intro line two." },
	{ MD_HEADING, 2, "[1.0.1] - nightly" },
	{ MD_HEADING, 3, "Added" },
	{ MD_ITEM, 0, "One code item" },
	{ MD_ITEM, 0, "Two, wrapped onto a second line" },
	{ MD_ITEM, 0, "Star" },
	{ MD_ITEM, 0, "Plus" },
	{ MD_HEADING, 3, "Fixed" },
	{ MD_HEADING, 2, "[1.0.0] - 8.12.2026" },
	{ MD_PARA, 0, "#hashtag -not an item ####### seven" },
};

int main(void)
{
	int n_want = sizeof(want) / sizeof(want[0]), n;
	struct md_block *v;
	FILE *f;

	f = fmemopen((void *)doc, sizeof(doc) - 1, "r");
	n = md_read(f, &v);
	fclose(f);
	CHECK(n == n_want);
	for (int i = 0; i < n && i < n_want; i++) {
		CHECK(v[i].kind == want[i].kind && v[i].level == want[i].level && !strcmp(v[i].text, want[i].text));
		if (v[i].kind != want[i].kind || v[i].level != want[i].level || strcmp(v[i].text, want[i].text))
			fprintf(stderr, "block %d: %d %d '%s'\n", i, v[i].kind, v[i].level, v[i].text);
	}
	md_free(v, n);

	f = fmemopen((void *)"\n\n", 2, "r");
	n = md_read(f, &v);
	fclose(f);
	CHECK(n == 0 && !v);
	CHECK_DONE();
}
