#import <ime/ime_macos.h>

#include "../../core/ime_internal.h"
#include "../../core/unicode.h"
#include "../../core/virtual_text.h"

#include <math.h>

@interface IMEBridgeSurfaceView : NSObject
@property(nonatomic, weak) NSView *root;
@end

@implementation IMEBridgeSurfaceView
@end

@interface IMEBridgeInputClient ()
- (instancetype)initWithContext:(ime_context *)context root:(NSView *)root view:(NSView *)view;
- (void)detach;
- (void)discard;
@end

static NSRange missing_range(void)
{
    return NSMakeRange(NSNotFound, 0);
}

static ime_range selection_range(ime_selection selection)
{
    if (selection.anchor <= selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

static bool native_to_virtual(const ime_virtual_text *text, NSRange native, ime_range *out)
{
    return native.location != NSNotFound && native.length <= NSUIntegerMax - native.location &&
        ime_virtual_utf16_to_utf8(text, native.location, &out->start) == IME_OK &&
        ime_virtual_utf16_to_utf8(text, NSMaxRange(native), &out->end) == IME_OK;
}

static bool virtual_to_native(const ime_virtual_text *text, ime_range range, NSRange *out)
{
    uint64_t start, end;
    if (range.start > range.end ||
        ime_virtual_utf8_to_utf16(text, range.start, &start) != IME_OK ||
        ime_virtual_utf8_to_utf16(text, range.end, &end) != IME_OK || end >= NSNotFound) {
        return false;
    }
    *out = NSMakeRange((NSUInteger)start, (NSUInteger)(end - start));
    return true;
}

static bool query_range(const ime_virtual_text *text, NSRange proposed, ime_range *out)
{
    if (proposed.location == NSNotFound) {
        return false;
    }
    const uint64_t start = proposed.location;
    const uint64_t end = proposed.length > UINT64_MAX - start ? UINT64_MAX : start + proposed.length;
    ime_result start_result = ime_virtual_utf16_to_utf8(text, start, &out->start);
    if (start_result == IME_INVALID_TEXT && start > 0) {
        start_result = ime_virtual_utf16_to_utf8(text, start - 1, &out->start);
    }
    if (start_result != IME_OK) {
        return false;
    }
    ime_result end_result = ime_virtual_utf16_to_utf8(text, end, &out->end);
    if (end_result == IME_INVALID_TEXT && end < UINT64_MAX) {
        end_result = ime_virtual_utf16_to_utf8(text, end + 1, &out->end);
    }
    if (end_result == IME_INVALID_ARGUMENT) {
        out->end = text->length;
        return true;
    }
    return end_result == IME_OK;
}

static NSData *utf8_data(id value)
{
    if ([value isKindOfClass:NSAttributedString.class]) {
        value = [(NSAttributedString *)value string];
    }
    if (![value isKindOfClass:NSString.class]) {
        return nil;
    }
    return [(NSString *)value dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:NO];
}

static ime_result apply_native_edits(ime_context *context, const ime_virtual_text *text,
    const ime_edit *edits, size_t count)
{
    const ime_transaction transaction = {text->document.revision, edits, count};
    return ime_apply(context, context->generation, &transaction);
}

@implementation IMEBridgeInputClient {
    ime_context *_context;
    __weak NSView *_root;
    __weak NSView *_view;
    NSTextInputContext *_textInputContext;
}

- (instancetype)initWithContext:(ime_context *)context root:(NSView *)root view:(NSView *)view
{
    self = [super init];
    if (self) {
        _context = context;
        _root = root;
        _view = view;
        _textInputContext = [[NSTextInputContext alloc] initWithClient:self];
        if (_textInputContext == nil) {
            return nil;
        }
    }
    return self;
}

- (NSTextInputContext *)textInputContext
{
    return _textInputContext;
}

- (ime_context *)activeContext
{
    if (!NSThread.isMainThread) {
        return NULL;
    }
    NSView *view = _view;
    NSView *root = _root;
    NSWindow *window = view.window;
    if (window == nil || window != root.window || (view != root && ![view isDescendantOf:root]) ||
        !window.isKeyWindow || window.firstResponder != view || !ime_is_focused(_context) ||
        _context->surface->runtime->callback_depth != 0) {
        return NULL;
    }
    return _context;
}

- (void)detach
{
    _context = NULL;
    [_textInputContext discardMarkedText];
    _textInputContext = nil;
}

- (void)discard
{
    [_textInputContext discardMarkedText];
}

- (BOOL)handleEvent:(NSEvent *)event
{
    if (event == nil || [self activeContext] == NULL ||
        (event.window != nil && event.window != _view.window)) {
        return NO;
    }
    return [_textInputContext handleEvent:event];
}

- (BOOL)hasMarkedText
{
    ime_context *context = [self activeContext];
    return context != NULL && ime_has_preedit(context);
}

- (NSRange)markedRange
{
    ime_context *context = [self activeContext];
    ime_virtual_text text;
    NSRange range = missing_range();
    if (context != NULL && ime_has_preedit(context) && ime_virtual_open(context, &text) == IME_OK) {
        const uint64_t start = text.preedit.replacement.start;
        virtual_to_native(&text, (ime_range){start, start + text.preedit.text.length}, &range);
    }
    return range;
}

- (NSRange)selectedRange
{
    ime_context *context = [self activeContext];
    ime_virtual_text text;
    NSRange range = missing_range();
    if (context == NULL || ime_virtual_open(context, &text) != IME_OK) {
        return range;
    }
    ime_range selection = selection_range(text.document.selection);
    if (text.preedit.text.length != 0) {
        selection = selection_range(text.preedit.selection);
        selection.start += text.preedit.replacement.start;
        selection.end += text.preedit.replacement.start;
    }
    virtual_to_native(&text, selection, &range);
    return range;
}

- (void)setMarkedText:(id)value selectedRange:(NSRange)selected replacementRange:(NSRange)replace
{
    ime_context *context = [self activeContext];
    NSData *inserted = utf8_data(value);
    ime_virtual_text text;
    if (context == NULL || inserted == nil || ime_virtual_open(context, &text) != IME_OK) {
        return;
    }
    const ime_string incoming = {inserted.bytes, inserted.length};
    ime_selection selection = {0, 0};
    const bool visible = selected.location != NSNotFound;
    if (visible) {
        size_t start, end;
        if (selected.length > NSUIntegerMax - selected.location ||
            !ime_utf16_to_utf8_offset(incoming, selected.location, &start) ||
            !ime_utf16_to_utf8_offset(incoming, NSMaxRange(selected), &end)) {
            return;
        }
        selection = (ime_selection){start, end};
    }

    ime_range target = selection_range(text.document.selection);
    NSData *marked = inserted;
    if (text.preedit.text.length != 0) {
        target = text.preedit.replacement;
        if (replace.location != NSNotFound) {
            size_t start, end;
            ime_string old = text.preedit.text;
            if (replace.length > NSUIntegerMax - replace.location ||
                !ime_utf16_to_utf8_offset(old, replace.location, &start) ||
                !ime_utf16_to_utf8_offset(old, NSMaxRange(replace), &end) ||
                incoming.length > SIZE_MAX - (old.length - (end - start))) {
                return;
            }
            NSMutableData *partial = [NSMutableData dataWithBytes:old.text length:old.length];
            [partial replaceBytesInRange:NSMakeRange(start, end - start)
                               withBytes:incoming.text length:incoming.length];
            marked = partial;
            selection.anchor += start;
            selection.cursor += start;
        }
    }

    if (marked.length == 0 && text.preedit.text.length == 0) {
        return;
    }
    const ime_edit edit = marked.length == 0 ? (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT} :
        (ime_edit){.type = IME_EDIT_SET_PREEDIT,
            .data.preedit = {{marked.bytes, marked.length}, target, selection, visible}};
    apply_native_edits(context, &text, &edit, 1);
}

- (void)insertText:(id)value replacementRange:(NSRange)replacement
{
    ime_context *context = [self activeContext];
    NSData *inserted = utf8_data(value);
    ime_virtual_text text;
    if (context == NULL || inserted == nil || ime_virtual_open(context, &text) != IME_OK) {
        return;
    }

    ime_edit edits[4];
    size_t count = 0;
    ime_range target = selection_range(text.document.selection);
    const bool marked = text.preedit.text.length != 0;
    if (replacement.location != NSNotFound && !native_to_virtual(&text, replacement, &target)) {
        return;
    }
    if (marked) {
        edits[count++] = (ime_edit){.type = IME_EDIT_CLEAR_PREEDIT};
        const ime_range original = text.preedit.replacement;
        if (replacement.location == NSNotFound ||
            (target.start == original.start && target.end == original.start + text.preedit.text.length)) {
            target = original;
        } else {
            /* Materialize the visible mark before editing a different range in that view. */
            edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE,
                .data.replace = {original, text.preedit.text}};
        }
    }
    if (inserted.length > UINT64_MAX - target.start) {
        return;
    }
    const uint64_t cursor = target.start + inserted.length;
    edits[count++] = (ime_edit){.type = IME_EDIT_REPLACE,
        .data.replace = {target, {inserted.bytes, inserted.length}}};
    edits[count++] = (ime_edit){.type = IME_EDIT_SET_SELECTION, .data.selection = {cursor, cursor}};
    apply_native_edits(context, &text, edits, count);
}

- (void)unmarkText
{
    ime_context *context = [self activeContext];
    if (context == NULL || !ime_has_preedit(context)) {
        return;
    }
    ime_string text = context->preedit.text;
    NSString *string = [[NSString alloc] initWithBytes:text.text length:text.length
                                              encoding:NSUTF8StringEncoding];
    if (string != nil) {
        [self insertText:string replacementRange:missing_range()];
    }
}

- (NSArray<NSAttributedStringKey> *)validAttributesForMarkedText
{
    return @[];
}

- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range
                                                actualRange:(NSRangePointer)actual
{
    if (actual != NULL) {
        *actual = missing_range();
    }
    ime_context *context = [self activeContext];
    ime_virtual_text text;
    ime_range span;
    NSRange native;
    if (context == NULL || ime_virtual_open(context, &text) != IME_OK ||
        !query_range(&text, range, &span) || !virtual_to_native(&text, span, &native) ||
        span.end - span.start > NSUIntegerMax) {
        return nil;
    }
    NSMutableData *bytes = [NSMutableData dataWithLength:(NSUInteger)(span.end - span.start)];
    if (ime_virtual_read(&text, span, bytes.mutableBytes) != IME_OK) {
        return nil;
    }
    NSString *substring = [[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];
    if (substring == nil) {
        return nil;
    }
    if (actual != NULL) {
        *actual = native;
    }
    return [[NSAttributedString alloc] initWithString:substring];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual
{
    if (actual != NULL) {
        *actual = missing_range();
    }
    NSView *root = _root;
    NSWindow *window = root.window;
    ime_context *context = [self activeContext];
    ime_virtual_text text;
    ime_range requested, covered;
    ime_rect rect;
    NSRange native;
    if (context == NULL || ime_virtual_open(context, &text) != IME_OK ||
        !query_range(&text, range, &requested) ||
        ime_get_rect(context, requested, &covered, &rect) != IME_OK ||
        !virtual_to_native(&text, covered, &native) ||
        !isfinite(rect.x) || !isfinite(rect.y) || !isfinite(rect.width) || !isfinite(rect.height) ||
        rect.height < 0) {
        return NSZeroRect;
    }
    if (actual != NULL) {
        *actual = native;
    }
    const NSRect bounds = root.bounds;
    const double y = root.isFlipped ? NSMinY(bounds) + rect.y : NSMaxY(bounds) - rect.y - rect.height;
    const NSRect local = NSMakeRect(NSMinX(bounds) + rect.x, y, rect.width, rect.height);
    return [window convertRectToScreen:[root convertRect:local toView:nil]];
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point
{
    NSView *root = _root;
    ime_context *context = [self activeContext];
    ime_virtual_text text;
    if (context == NULL || ime_virtual_open(context, &text) != IME_OK) {
        return NSNotFound;
    }
    const NSPoint local = [root convertPoint:[root.window convertPointFromScreen:point] fromView:nil];
    const NSRect bounds = root.bounds;
    const ime_point logical = {local.x - NSMinX(bounds),
        root.isFlipped ? local.y - NSMinY(bounds) : NSMaxY(bounds) - local.y};
    uint64_t offset, units;
    if (ime_hit_test(context, logical, &offset) != IME_OK ||
        ime_virtual_utf8_to_utf16(&text, offset, &units) != IME_OK || units >= NSNotFound) {
        return NSNotFound;
    }
    return (NSUInteger)units;
}

- (NSInteger)windowLevel
{
    return [self activeContext] != NULL ? _view.window.level : NSNormalWindowLevel;
}

- (void)doCommandBySelector:(SEL)selector
{
    if ([self activeContext] != NULL && selector != NULL) {
        [_view tryToPerform:selector with:nil];
    }
}

@end

static ime_result check_main_thread(const ime_runtime *runtime)
{
    (void)runtime;
    return NSThread.isMainThread ? IME_OK : IME_WRONG_THREAD;
}

static void release_surface(ime_surface *surface)
{
    (void)CFBridgingRelease(surface->native);
}

static void release_context(ime_context *context)
{
    if (context->native != NULL) {
        IMEBridgeInputClient *client = CFBridgingRelease(context->native);
        context->native = NULL;
        [client detach];
    }
}

static void discard(ime_context *context)
{
    IMEBridgeInputClient *client = (__bridge IMEBridgeInputClient *)context->native;
    [client discard];
}

static void layout_changed(ime_context *context)
{
    IMEBridgeInputClient *client = (__bridge IMEBridgeInputClient *)context->native;
    [client.textInputContext invalidateCharacterCoordinates];
}

static ime_capabilities capabilities(const ime_context *context)
{
    if (context->native == NULL) {
        return 0;
    }
    ime_capabilities caps = IME_CAP_PREEDIT | IME_CAP_REPLACE_TEXT | IME_CAP_NATIVE_CANDIDATE_UI |
        IME_CAP_SURROUNDING_TEXT;
    if (context->client.get_text_rect != NULL) {
        caps |= IME_CAP_CANDIDATE_POSITION;
        if (context->client.hit_test != NULL) {
            caps |= IME_CAP_TEXT_GEOMETRY;
        }
    }
    return caps;
}

const ime_backend_ops ime_macos_ops = {
    .check_thread = check_main_thread, .release_surface = release_surface,
    .release_context = release_context, .discard = discard, .layout_changed = layout_changed,
    .capabilities = capabilities
};

ime_result ime_macos_attach(ime_runtime *runtime, NSView *root, ime_surface **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (runtime == NULL || root == nil) {
        return IME_INVALID_ARGUMENT;
    }
    if (runtime->ops != &ime_macos_ops) {
        return IME_UNSUPPORTED;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    IMEBridgeSurfaceView *surface_view = [IMEBridgeSurfaceView new];
    surface_view.root = root;
    result = ime_create_surface(runtime, (__bridge void *)surface_view, out);
    if (result == IME_OK) {
        (*out)->native = (__bridge_retained void *)surface_view;
    }
    return result;
}

ime_result ime_macos_bind(ime_context *context, NSView *view, IMEBridgeInputClient **out)
{
    if (out == NULL) {
        return IME_INVALID_ARGUMENT;
    }
    *out = nil;
    if (context == NULL || view == nil) {
        return IME_INVALID_ARGUMENT;
    }
    ime_runtime *runtime = context->surface->runtime;
    if (runtime->ops != &ime_macos_ops || context->client.input_purpose == IME_INPUT_SENSITIVE) {
        return IME_UNSUPPORTED;
    }
    ime_result result = ime_check_mutation(runtime);
    if (result != IME_OK) {
        return result;
    }
    if (context->native != NULL) {
        return IME_BUSY;
    }
    IMEBridgeSurfaceView *surface_view = (__bridge IMEBridgeSurfaceView *)context->surface->native;
    NSView *root = surface_view.root;
    if (root == nil || (view != root && ![view isDescendantOf:root])) {
        return IME_INVALID_ARGUMENT;
    }
    IMEBridgeInputClient *client = [[IMEBridgeInputClient alloc] initWithContext:context
                                                                           root:root view:view];
    if (client == nil) {
        return IME_OUT_OF_MEMORY;
    }
    context->native = (__bridge_retained void *)client;
    *out = client;
    return IME_OK;
}
