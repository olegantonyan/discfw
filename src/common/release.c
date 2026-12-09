#include <disc/release.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool release_parse(const char *line, struct disc_build *b)
{
	char built[32] = "", commit[24] = "", version[24] = "", *dirty;

	if (sscanf(line, "discfw %31s %23s %23s", built, commit, version) < 2)
		return false;
	if ((dirty = strstr(commit, "-dirty")))
		*dirty = 0;
	snprintf(b->built, sizeof(b->built), "%s", built);
	snprintf(b->commit, sizeof(b->commit), "%s", commit);
	snprintf(b->version, sizeof(b->version), "%s", version);
	return true;
}

bool release_read(const char *path, struct disc_build *b)
{
	char line[160];
	bool ok = false;
	FILE *f = fopen(path, "r");

	memset(b, 0, sizeof(*b));
	if (!f)
		return false;
	if (fgets(line, sizeof(line), f))
		ok = release_parse(line, b);
	while (fgets(line, sizeof(line), f))
		sscanf(line, "version %23s", b->base);
	fclose(f);
	return ok;
}

void release_label(const struct disc_build *b, char *out, size_t len)
{
	const char *sep = b->commit[0] ? " · " : "";

	if (b->version[0])
		snprintf(out, len, "%s%s%s", b->version, sep, b->commit);
	else if (strlen(b->built) >= 16 && b->built[10] == 'T')
		snprintf(out, len, "%.10s %.5s UTC%s%s", b->built, b->built + 11, sep, b->commit);
	else
		snprintf(out, len, "%s%s%s", b->built, sep, b->commit);
}

struct semver {
	long core[3];
	const char *pre;
	size_t pre_len;
};

static bool parse(const char *s, struct semver *v)
{
	char *end;

	if (*s == 'v')
		s++;
	for (int i = 0; i < 3; i++) {
		if (!isdigit((unsigned char)*s))
			return false;
		v->core[i] = strtol(s, &end, 10);
		s = end;
		if (i < 2 && *s++ != '.')
			return false;
	}
	v->pre = NULL;
	v->pre_len = 0;
	if (*s == '-') {
		v->pre = ++s;
		v->pre_len = strcspn(s, "+");
		if (!v->pre_len)
			return false;
		s += v->pre_len;
	}
	return *s == 0 || *s == '+';
}

bool semver_valid(const char *v)
{
	struct semver s;

	return v && parse(v, &s);
}

static bool numeric(const char *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (!isdigit((unsigned char)s[i]))
			return false;
	return n > 0;
}

static int cmp_ident(const char *a, size_t an, const char *b, size_t bn)
{
	bool na = numeric(a, an), nb = numeric(b, bn);
	int c;

	if (na && nb) {
		long x = strtol(a, NULL, 10), y = strtol(b, NULL, 10);
		return (x > y) - (x < y);
	}
	if (na != nb)
		return na ? -1 : 1;
	c = strncmp(a, b, an < bn ? an : bn);
	return c ? (c > 0) - (c < 0) : (an > bn) - (an < bn);
}

static int cmp_pre(const char *a, size_t an, const char *b, size_t bn)
{
	while (an && bn) {
		size_t la = strcspn(a, "."), lb = strcspn(b, ".");
		int c;

		if (la > an)
			la = an;
		if (lb > bn)
			lb = bn;
		if ((c = cmp_ident(a, la, b, lb)))
			return c;
		a += la;
		an -= la;
		b += lb;
		bn -= lb;
		if (an) {
			a++;
			an--;
		}
		if (bn) {
			b++;
			bn--;
		}
	}
	return (an > 0) - (bn > 0);
}

int semver_cmp(const char *a, const char *b)
{
	struct semver x, y;

	if (!parse(a, &x) || !parse(b, &y))
		return 0;
	for (int i = 0; i < 3; i++)
		if (x.core[i] != y.core[i])
			return x.core[i] > y.core[i] ? 1 : -1;
	if (!x.pre || !y.pre)
		return (!x.pre) - (!y.pre);
	return cmp_pre(x.pre, x.pre_len, y.pre, y.pre_len);
}

bool ota_is_newer(const char *channel, const struct disc_build *installed, const struct disc_build *offered)
{
	char have[40];

	if (!strcmp(channel, "nightly"))
		return offered->built[0] && offered->commit[0] && strcmp(offered->built, installed->built) > 0 &&
		       strcmp(offered->commit, installed->commit);
	if (!semver_valid(offered->version))
		return false;
	if (semver_valid(installed->version))
		snprintf(have, sizeof(have), "%s", installed->version);
	else
		snprintf(have, sizeof(have), "%s-dev", semver_valid(installed->base) ? installed->base : "0.0.0");
	return semver_cmp(offered->version, have) > 0;
}
