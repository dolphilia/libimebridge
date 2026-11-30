#ifndef IME_UNICODE_H
#define IME_UNICODE_H

#include <ime/ime_types.h>

#include <stdbool.h>

bool ime_utf8_is_continuation(unsigned char value);
bool ime_utf8_decode(const char *text, size_t available, uint32_t *codepoint, size_t *width);
bool ime_utf8_validate(ime_string text);
bool ime_utf8_to_utf16_offset(ime_string text, size_t offset, size_t *out);
bool ime_utf16_to_utf8_offset(ime_string text, size_t offset, size_t *out);
/* Writes one scalar value and returns its byte length, or zero for an invalid value. */
size_t ime_utf8_encode(uint32_t codepoint, char out[4]);

#endif
