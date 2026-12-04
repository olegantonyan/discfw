#pragma once
#include <stddef.h>

struct mdns_svc {
	unsigned rate;
	unsigned short port;
};

void rate_text(char *out, size_t len, unsigned rate);
void mdns_name(char *out, size_t len, const char *base, unsigned rate);
int mdns_start(const char *base, const struct mdns_svc *s, int n);
void mdns_stop(void);
