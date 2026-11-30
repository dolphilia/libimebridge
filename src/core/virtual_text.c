#include "virtual_text.h"
#include "unicode.h"

#include <string.h>

ime_result ime_virtual_open(ime_context *context, ime_virtual_text *text)
{
    if (context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return IME_UNSUPPORTED;
    }
    *text = (ime_virtual_text){.context = context};
    ime_result result = ime_get_document(context, &text->document);
    if (result != IME_OK) {
        return result;
    }
    text->length = text->document.length;
    if (ime_has_preedit(context)) {
        if (context->preedit_revision != text->document.revision) {
            return IME_STALE;
        }
        text->preedit = context->preedit;
        text->has_preedit = true;
        text->length -= text->preedit.replacement.end - text->preedit.replacement.start;
        text->length += text->preedit.text.length;
    }
    return IME_OK;
}

ime_result ime_virtual_read(const ime_virtual_text *text, ime_range range, char *out)
{
    if (range.start > range.end || range.end > text->length || range.end - range.start > SIZE_MAX ||
        (range.start != range.end && out == NULL)) {
        return IME_INVALID_ARGUMENT;
    }
    if (range.start == range.end) {
        return IME_OK;
    }
    if (!text->has_preedit) {
        return ime_read_document(text->context, text->document.revision, range, out);
    }

    const ime_range replacement = text->preedit.replacement;
    const uint64_t mark_end = replacement.start + text->preedit.text.length;
    if (range.start < replacement.start) {
        const uint64_t end = range.end < replacement.start ? range.end : replacement.start;
        const ime_result result = ime_read_document(text->context, text->document.revision,
            (ime_range){range.start, end}, out);
        if (result != IME_OK || end == range.end) {
            return result;
        }
        out += end - range.start;
        range.start = end;
    }
    if (range.start < mark_end) {
        const uint64_t end = range.end < mark_end ? range.end : mark_end;
        const size_t count = (size_t)(end - range.start);
        memcpy(out, text->preedit.text.text + (range.start - replacement.start), count);
        if (end == range.end) {
            return IME_OK;
        }
        out += count;
        range.start = end;
    }
    return ime_read_document(text->context, text->document.revision,
        (ime_range){replacement.end + (range.start - mark_end),
            replacement.end + (range.end - mark_end)}, out);
}

typedef struct {
    char bytes[1024];
    uint64_t byte;
    size_t cursor;
    size_t available;
} text_reader;

static ime_result next_scalar(const ime_virtual_text *text, text_reader *reader, uint32_t *scalar)
{
    if (reader->byte == text->length) {
        return IME_INVALID_ARGUMENT;
    }
    if (reader->available - reader->cursor < 4 &&
        text->length - reader->byte > reader->available - reader->cursor) {
        const uint64_t remaining = text->length - reader->byte;
        reader->available = remaining < sizeof(reader->bytes) ? (size_t)remaining : sizeof(reader->bytes);
        const ime_result result = ime_virtual_read(text,
            (ime_range){reader->byte, reader->byte + reader->available}, reader->bytes);
        if (result != IME_OK) {
            return result;
        }
        reader->cursor = 0;
    }
    size_t width;
    if (!ime_utf8_decode(reader->bytes + reader->cursor, reader->available - reader->cursor,
        scalar, &width)) {
        return IME_INVALID_TEXT;
    }
    reader->cursor += width;
    reader->byte += width;
    return IME_OK;
}

static ime_result virtual_offset(const ime_virtual_text *text, uint64_t requested,
    bool to_utf16, uint64_t *out)
{
    text_reader reader = {0};
    uint64_t units = 0;
    while ((to_utf16 ? reader.byte : units) < requested) {
        uint32_t scalar;
        const ime_result result = next_scalar(text, &reader, &scalar);
        if (result != IME_OK) {
            return result;
        }
        units += scalar >= 0x10000u ? 2u : 1u;
    }
    if ((to_utf16 ? reader.byte : units) != requested) {
        return IME_INVALID_TEXT;
    }
    *out = to_utf16 ? units : reader.byte;
    return IME_OK;
}

ime_result ime_virtual_utf8_to_utf16(const ime_virtual_text *text, uint64_t offset, uint64_t *out)
{
    return virtual_offset(text, offset, true, out);
}

ime_result ime_virtual_utf16_to_utf8(const ime_virtual_text *text, uint64_t offset, uint64_t *out)
{
    return virtual_offset(text, offset, false, out);
}

ime_result ime_virtual_read_utf16(const ime_virtual_text *text, uint64_t start, uint64_t end,
    uint16_t *out, size_t capacity, size_t *count)
{
    *count = 0;
    if (end < start) {
        return IME_INVALID_ARGUMENT;
    }
    text_reader reader = {0};
    uint64_t position = 0;
    while (reader.byte < text->length && position < end && (position < start || *count < capacity)) {
        uint32_t scalar;
        const ime_result result = next_scalar(text, &reader, &scalar);
        if (result != IME_OK) {
            return result;
        }
        uint16_t units[2];
        size_t width = 1;
        if (scalar < 0x10000u) {
            units[0] = (uint16_t)scalar;
        } else {
            scalar -= 0x10000u;
            units[0] = (uint16_t)(0xd800u + (scalar >> 10));
            units[1] = (uint16_t)(0xdc00u + (scalar & 0x3ffu));
            width = 2;
        }
        for (size_t i = 0; i < width && position < end; ++i, ++position) {
            if (position >= start && *count < capacity) {
                if (out != NULL) {
                    out[*count] = units[i];
                }
                ++*count;
            }
        }
    }
    if (position < start || (end != UINT64_MAX && position < end && *count < capacity)) {
        return IME_INVALID_ARGUMENT;
    }
    return IME_OK;
}
