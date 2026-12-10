#include "md.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s)
{
	char *e;

	while (isspace((unsigned char)*s))
		s++;
	e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = 0;
	return s;
}

static char *untick(const char *s)
{
	char *out = malloc(strlen(s) + 1), *w = out;

	for (; *s; s++)
		if (*s != '`')
			*w++ = *s;
	*w = 0;
	return out;
}

static void append(struct md_block *b, const char *more)
{
	char *t = untick(more);
	size_t a = strlen(b->text);

	b->text = realloc(b->text, a + strlen(t) + 2);
	b->text[a] = ' ';
	strcpy(b->text + a + 1, t);
	free(t);
}

int md_read(FILE *f, struct md_block **out)
{
	struct md_block *v = NULL;
	char *line = NULL, *s;
	size_t cap = 0;
	int n = 0, level;
	bool joins = false, item;

	while (getline(&line, &cap, f) > 0) {
		bool indented = line[0] == ' ' || line[0] == '\t';

		line[strcspn(line, "\r\n")] = 0;
		s = trim(line);
		if (!*s) {
			joins = false;
			continue;
		}
		level = strspn(s, "#");
		item = (*s == '-' || *s == '*' || *s == '+') && s[1] == ' ';
		if (level && level <= 6 && (s[level] == ' ' || !s[level])) {
			s = trim(s + level);
		} else if (!item && (joins || (indented && n && v[n - 1].kind == MD_ITEM))) {
			append(&v[n - 1], s);
			continue;
		} else {
			level = 0;
			if (item)
				s = trim(s + 2);
		}
		v = realloc(v, (n + 1) * sizeof(*v));
		v[n++] = (struct md_block){ level ? MD_HEADING : item ? MD_ITEM : MD_PARA, level, untick(s) };
		joins = !level;
	}
	free(line);
	*out = v;
	return n;
}

void md_free(struct md_block *v, int n)
{
	for (int i = 0; i < n; i++)
		free(v[i].text);
	free(v);
}
