#ifndef IME_VIRTUAL_TEXT_H
#define IME_VIRTUAL_TEXT_H

#include "ime_internal.h"

/* A borrowed view of one document revision. It is valid until the next edit or reset. */
typedef struct {
    ime_context *context;
    ime_document_info document;
    ime_preedit preedit;
    uint64_t length;
    bool has_preedit;
} ime_virtual_text;

ime_result ime_virtual_open(ime_context *context, ime_virtual_text *text);
ime_result ime_virtual_read(const ime_virtual_text *text, ime_range range, char *out);
ime_result ime_virtual_utf8_to_utf16(const ime_virtual_text *text, uint64_t offset, uint64_t *out);
ime_result ime_virtual_utf16_to_utf8(const ime_virtual_text *text, uint64_t offset, uint64_t *out);
/* Reads UTF-16 code units, including partial surrogate pairs at buffer boundaries.
   UINT64_MAX denotes end of text. A NULL buffer only measures the requested range. */
ime_result ime_virtual_read_utf16(const ime_virtual_text *text, uint64_t start, uint64_t end,
    uint16_t *out, size_t capacity, size_t *count);

#endif
