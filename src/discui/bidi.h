#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <lvgl/lvgl.h>

#define ISO_MAX 520

/* Replace the weak LVGL functions of the same name; LVGL keeps the prototypes in private headers. */
lv_base_dir_t lv_bidi_detect_base_dir(const char *txt);
void lv_bidi_process_paragraph(const char *in, char *out, uint32_t len, lv_base_dir_t base, uint16_t *pos, uint16_t n_pos);
size_t lv_text_ap_strlen(const char *txt);
void lv_text_ap_proc(const char *txt, char *out);

bool bidi_is_rtl(const char *s);
const char *bidi_iso(char *buf, size_t len, const char *s);
size_t bidi_unshape(char *out, size_t len, const char *s);
void bidi_plain(char *out, size_t len, const char *s);
