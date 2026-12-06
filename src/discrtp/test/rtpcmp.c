#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SEARCH 48000

static int32_t *load(const char *path, size_t *frames)
{
	FILE *f = fopen(path, "rb");
	int32_t *d;
	long n;

	if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
		perror(path);
		exit(2);
	}
	*frames = n / 8;
	if (!(d = malloc(*frames * 8 + 8)) || fread(d, 8, *frames, f) != *frames) {
		perror(path);
		exit(2);
	}
	fclose(f);
	return d;
}

int main(int argc, char **argv)
{
	size_t ne, na, a = 0, e, matched = 0;
	int32_t *ex, *ac;

	if (argc != 3) {
		fprintf(stderr, "usage: rtpcmp EXPECTED ACTUAL (S32_LE stereo)\n");
		return 2;
	}
	ex = load(argv[1], &ne);
	ac = load(argv[2], &na);
	while (a < na && !ac[a * 2] && !ac[a * 2 + 1])
		a++;
	for (e = 0; e < ne && e < SEARCH; e++)
		if (a < na && !memcmp(ex + e * 2, ac + a * 2, 8))
			break;
	if (a >= na || e >= ne || e >= SEARCH) {
		printf("rtpcmp: no expected audio in %s\n", argv[2]);
		free(ex);
		free(ac);
		return 1;
	}
	size_t head = e;
	while (e < ne && a < na && !memcmp(ex + e * 2, ac + a * 2, 8)) {
		matched++;
		e++;
		a++;
	}
	printf("rtpcmp: %zu of %zu frames bit-exact, %zu skipped at the start\n", matched, ne, head);
	free(ex);
	free(ac);
	return matched + head == ne ? 0 : 1;
}
