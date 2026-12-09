#pragma once
#include <stdbool.h>
#include <stddef.h>

struct disc_build {
	char built[32];
	char commit[24];
	char version[24];
	char base[24];
};

bool release_parse(const char *line, struct disc_build *b);
bool release_read(const char *path, struct disc_build *b);
void release_label(const struct disc_build *b, char *out, size_t len);
bool semver_valid(const char *v);
int semver_cmp(const char *a, const char *b);
bool ota_is_newer(const char *channel, const struct disc_build *installed, const struct disc_build *offered);
