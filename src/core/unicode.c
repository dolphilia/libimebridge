#include "unicode.h"

bool ime_utf8_is_continuation(unsigned char value)
{
    return (value & 0xc0u) == 0x80u;
}

bool ime_utf8_decode(const char *text, size_t available, uint32_t *codepoint, size_t *width)
{
    if (available == 0) {
        return false;
    }
    const unsigned char *bytes = (const unsigned char *)text;
    uint32_t scalar = bytes[0];
    uint32_t minimum;
    size_t count;

    if (scalar < 0x80u) {
        count = 1;
        minimum = 0;
    } else if (scalar >= 0xc2u && scalar <= 0xdfu) {
        count = 2;
        minimum = 0x80u;
        scalar &= 0x1fu;
    } else if (scalar >= 0xe0u && scalar <= 0xefu) {
        count = 3;
        minimum = 0x800u;
        scalar &= 0x0fu;
    } else if (scalar >= 0xf0u && scalar <= 0xf4u) {
        count = 4;
        minimum = 0x10000u;
        scalar &= 0x07u;
    } else {
        return false;
    }

    if (count > available) {
        return false;
    }
    for (size_t index = 1; index < count; ++index) {
        if (!ime_utf8_is_continuation(bytes[index])) {
            return false;
        }
        scalar = (scalar << 6) | (bytes[index] & 0x3fu);
    }
    if (scalar < minimum || scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu)) {
        return false;
    }
    *codepoint = scalar;
    *width = count;
    return true;
}

bool ime_utf8_validate(ime_string text)
{
    if (text.length != 0 && text.text == NULL) {
        return false;
    }
    for (size_t offset = 0; offset < text.length;) {
        uint32_t codepoint;
        size_t width;
        if (!ime_utf8_decode(text.text + offset, text.length - offset, &codepoint, &width)) {
            return false;
        }
        offset += width;
    }
    return true;
}

static bool convert_offset(ime_string text, size_t offset, bool to_utf16, size_t *out)
{
    size_t bytes = 0;
    size_t units = 0;
    if (out == NULL || (text.length != 0 && text.text == NULL)) {
        return false;
    }

    while ((to_utf16 ? bytes : units) < offset) {
        uint32_t codepoint;
        size_t width;
        if (bytes == text.length ||
            !ime_utf8_decode(text.text + bytes, text.length - bytes, &codepoint, &width)) {
            return false;
        }
        bytes += width;
        units += codepoint >= 0x10000u ? 2u : 1u;
    }
    if ((to_utf16 ? bytes : units) != offset) {
        return false;
    }
    *out = to_utf16 ? units : bytes;
    return true;
}

bool ime_utf8_to_utf16_offset(ime_string text, size_t offset, size_t *out)
{
    return convert_offset(text, offset, true, out);
}

bool ime_utf16_to_utf8_offset(ime_string text, size_t offset, size_t *out)
{
    return convert_offset(text, offset, false, out);
}

size_t ime_utf8_encode(uint32_t codepoint, char out[4])
{
    if (codepoint < 0x80u) {
        out[0] = (char)codepoint;
        return 1;
    }
    if (codepoint < 0x800u) {
        out[0] = (char)(0xc0u | (codepoint >> 6));
        out[1] = (char)(0x80u | (codepoint & 0x3fu));
        return 2;
    }
    if (codepoint >= 0xd800u && codepoint <= 0xdfffu) {
        return 0;
    }
    if (codepoint < 0x10000u) {
        out[0] = (char)(0xe0u | (codepoint >> 12));
        out[1] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        out[2] = (char)(0x80u | (codepoint & 0x3fu));
        return 3;
    }
    if (codepoint <= 0x10ffffu) {
        out[0] = (char)(0xf0u | (codepoint >> 18));
        out[1] = (char)(0x80u | ((codepoint >> 12) & 0x3fu));
        out[2] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        out[3] = (char)(0x80u | (codepoint & 0x3fu));
        return 4;
    }
    return 0;
}
