#include "check.h"
#include <disc/release.h>

#include <string.h>
#include <unistd.h>

static struct disc_build build(const char *line, const char *base)
{
	struct disc_build b = { 0 };

	release_parse(line, &b);
	snprintf(b.base, sizeof(b.base), "%s", base);
	return b;
}

int main(void)
{
	char path[] = "/tmp/test_release_XXXXXX", label[96];
	struct disc_build b, stable, nightly, offer;
	int fd = mkstemp(path);
	FILE *f = fdopen(fd, "w");

	fputs("discfw 2026-12-07T21:14:03Z 583c056-dirty\nbuildroot 2026.02.3\nversion 1.0.1\n", f);
	fclose(f);
	CHECK(release_read(path, &b));
	CHECK(!strcmp(b.built, "2026-12-07T21:14:03Z"));
	CHECK(!strcmp(b.commit, "583c056"));
	CHECK(!b.version[0]);
	CHECK(!strcmp(b.base, "1.0.1"));
	release_label(&b, label, sizeof(label));
	CHECK(!strcmp(label, "2026-12-07 21:14 UTC · 583c056"));
	unlink(path);
	CHECK(!release_read(path, &b));
	CHECK(!release_parse("buildroot 2026.02.3", &b));

	stable = build("discfw 2026-12-08T10:00:00Z abc1234 1.0.0", "1.0.0");
	release_label(&stable, label, sizeof(label));
	CHECK(!strcmp(label, "1.0.0 · abc1234"));

	CHECK(semver_valid("1.0.0") && semver_valid("v1.2.3") && semver_valid("1.0.0-rc.1+b5"));
	CHECK(!semver_valid("1.0") && !semver_valid("") && !semver_valid("1.0.0-") && !semver_valid("1.0.0x"));
	CHECK(semver_cmp("1.0.1", "1.0.0") > 0);
	CHECK(semver_cmp("v1.0.0", "1.0.0") == 0);
	CHECK(semver_cmp("1.10.0", "1.9.9") > 0);
	CHECK(semver_cmp("1.0.0", "1.0.0-dev") > 0);
	CHECK(semver_cmp("1.0.0-rc.2", "1.0.0-rc.10") < 0);
	CHECK(semver_cmp("1.0.0-alpha", "1.0.0-alpha.1") < 0);
	CHECK(semver_cmp("1.0.0-1", "1.0.0-alpha") < 0);
	CHECK(semver_cmp("1.0.0+a", "1.0.0+b") == 0);

	nightly = build("discfw 2026-12-07T21:14:03Z 583c056", "1.0.1");
	offer = build("discfw 2026-12-10T10:00:00Z def5678 1.0.1", "");
	CHECK(ota_is_newer("stable", &nightly, &offer));
	offer = build("discfw 2026-12-10T10:00:00Z def5678 1.0.0", "");
	CHECK(!ota_is_newer("stable", &nightly, &offer));
	CHECK(!ota_is_newer("stable", &stable, &offer));
	offer = build("discfw 2026-12-10T10:00:00Z def5678 v1.0.2", "");
	CHECK(ota_is_newer("stable", &stable, &offer));
	offer = build("discfw 2026-12-10T10:00:00Z def5678", "");
	CHECK(!ota_is_newer("stable", &stable, &offer));
	b = build("discfw 2026-12-07T21:14:03Z 583c056", "");
	offer = build("discfw 2026-12-10T10:00:00Z def5678 0.0.1", "");
	CHECK(ota_is_newer("stable", &b, &offer));

	offer = build("discfw 2026-12-09T08:47:32Z abc1234", "1.0.1");
	CHECK(ota_is_newer("nightly", &nightly, &offer));
	CHECK(!ota_is_newer("nightly", &stable, &offer));
	offer = build("discfw 2026-12-09T08:47:32Z 3333333", "1.0.1");
	CHECK(ota_is_newer("nightly", &stable, &offer));
	offer = build("discfw 2026-12-07T21:14:03Z 583c056", "1.0.1");
	CHECK(!ota_is_newer("nightly", &nightly, &offer));
	offer = build("discfw 2026-12-07T09:00:00Z 1111111", "1.0.1");
	CHECK(!ota_is_newer("nightly", &nightly, &offer));
	offer = build("discfw 2026-12-07T22:00:00Z 2222222", "1.0.1");
	CHECK(ota_is_newer("nightly", &nightly, &offer));
	offer = build("discfw 2026-12-09T08:47:32Z 583c056", "1.0.1");
	CHECK(!ota_is_newer("nightly", &nightly, &offer));
	CHECK_DONE();
}
