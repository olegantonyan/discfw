#pragma once
#include <stdio.h>

enum md_kind { MD_HEADING, MD_ITEM, MD_PARA };

struct md_block {
	enum md_kind kind;
	int level;
	char *text;
};

int md_read(FILE *f, struct md_block **out);
void md_free(struct md_block *v, int n);
