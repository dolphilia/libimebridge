#import <ime/ime_macos.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ime_range sorted_selection(ime_selection selection)
{
    if (selection.anchor <= selection.cursor) {
        return (ime_range){selection.anchor, selection.cursor};
    }
    return (ime_range){selection.cursor, selection.anchor};
}

static NSData *utf8(NSString *string)
{
    return [string dataUsingEncoding:NSUTF8StringEncoding];
}

static NSString *decode(NSData *data)
{
    return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}

static NSUInteger utf16_index(NSData *data, uint64_t index)
{
    NSData *prefix = [data subdataWithRange:NSMakeRange(0, (NSUInteger)index)];
    return decode(prefix).length;
}

@interface Editor : NSView
- (ime_result)connect:(ime_surface *)surface root:(NSView *)root;
- (void)disconnect;
- (void)focusChanged:(NSNotification *)note;
- (void)geometryChanged:(NSNotification *)note;
@property(nonatomic, readonly) IMEBridgeInputClient *bridge;
@property(nonatomic, readonly) NSString *committedText;
@property(nonatomic, readonly) NSString *markedText;
@property(nonatomic, readonly) NSUInteger undoCount;
@property(nonatomic) BOOL traceInput;
@end

@implementation Editor {
    ime_context *_context;
    IMEBridgeInputClient *_bridge;
    __weak NSView *_root;
    NSData *_document;
    NSData *_marked;
    NSData *_visible;
    ime_selection _selection;
    ime_range _replacement;
    ime_selection _markedSelection;
    bool _markedSelectionVisible;
    uint64_t _revision;
    NSUInteger _undoCount;
    NSTextStorage *_storage;
    NSLayoutManager *_layout;
    NSTextContainer *_container;
}

static const CGFloat inset = 12;

- (instancetype)initWithFrame:(NSRect)frame
{
    self = [super initWithFrame:frame];
    if (self) {
        _document = utf8(@"A😀B\n\nこの欄では IME で入力できます。\n"
            "Tab またはクリックで入力欄を切り替えます。\n"
            "下へスクロールして候補表示の位置を確認できます。\n\n"
            "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15\n16\n");
        _selection = (ime_selection){1, 5};
        _storage = [NSTextStorage new];
        _layout = [NSLayoutManager new];
        _container = [[NSTextContainer alloc] initWithContainerSize:NSMakeSize(1, CGFLOAT_MAX)];
        _container.lineFragmentPadding = 0;
        [_layout addTextContainer:_container];
        [_storage addLayoutManager:_layout];
        [self refresh];
    }
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (NSString *)committedText { return decode(_document); }
- (NSString *)markedText { return _marked == nil ? @"" : decode(_marked); }
- (NSUInteger)undoCount { return _undoCount; }
- (IMEBridgeInputClient *)bridge { return _bridge; }

- (void)refresh
{
    NSMutableData *visible = [_document mutableCopy];
    ime_range mark = _replacement;
    if (_marked != nil) {
        [visible replaceBytesInRange:NSMakeRange(mark.start, mark.end - mark.start)
                           withBytes:_marked.bytes length:_marked.length];
        mark.end = mark.start + _marked.length;
    }
    _visible = visible;
    [_storage setAttributedString:[[NSAttributedString alloc]
        initWithString:decode(_visible) attributes:@{
            NSFontAttributeName: [NSFont systemFontOfSize:17],
            NSForegroundColorAttributeName: NSColor.textColor
        }]];
    if (_marked != nil) {
        [_storage addAttribute:NSUnderlineStyleAttributeName value:@(NSUnderlineStyleSingle)
                         range:[self nativeRange:mark]];
    }
    self.needsLayout = YES;
    self.needsDisplay = YES;
}

- (void)layout
{
    [super layout];
    const CGFloat width = fmax(1, self.enclosingScrollView.contentSize.width);
    _container.containerSize = NSMakeSize(fmax(1, width - 2 * inset), CGFLOAT_MAX);
    [_layout ensureLayoutForTextContainer:_container];
    const NSRect used = [_layout usedRectForTextContainer:_container];
    const CGFloat height = fmax(self.enclosingScrollView.contentSize.height, NSMaxY(used) + 2 * inset);
    if (self.frame.size.width != width || self.frame.size.height != height) {
        [self setFrameSize:NSMakeSize(width, height)];
    }
}

- (NSRange)nativeRange:(ime_range)range
{
    const NSUInteger start = utf16_index(_visible, range.start);
    return NSMakeRange(start, utf16_index(_visible, range.end) - start);
}

- (uint64_t)byteAtCharacter:(NSUInteger)character
{
    NSString *text = _storage.string;
    if (character < text.length) {
        character = [text rangeOfComposedCharacterSequenceAtIndex:character].location;
    }
    return utf8([text substringToIndex:character]).length;
}

- (NSRect)caretAtCharacter:(NSUInteger)character
{
    if (character == _storage.length && _layout.extraLineFragmentTextContainer == _container) {
        NSRect extra = _layout.extraLineFragmentUsedRect;
        return NSMakeRect(inset + extra.origin.x, inset + extra.origin.y, 1, fmax(extra.size.height, 22));
    }
    if (_layout.numberOfGlyphs == 0) {
        return NSMakeRect(inset, inset, 1, 22);
    }
    BOOL atEnd = character == _storage.length;
    NSUInteger glyph = atEnd ? _layout.numberOfGlyphs - 1 : [_layout glyphIndexForCharacterAtIndex:character];
    NSRect line = [_layout lineFragmentRectForGlyphAtIndex:glyph effectiveRange:NULL];
    NSPoint location = [_layout locationForGlyphAtIndex:glyph];
    CGFloat x = atEnd ? NSMaxX([_layout boundingRectForGlyphRange:NSMakeRange(glyph, 1)
                                                  inTextContainer:_container]) : NSMinX(line) + location.x;
    return NSMakeRect(inset + x, inset + NSMinY(line), 1, NSHeight(line));
}

- (void)drawRect:(NSRect)rect
{
    [NSColor.textBackgroundColor setFill];
    NSRectFill(rect);
    [self layoutSubtreeIfNeeded];
    ime_selection current = _selection;
    if (_marked != nil) {
        current = (ime_selection){_replacement.start + _markedSelection.anchor,
            _replacement.start + _markedSelection.cursor};
    }
    NSRange selected = [self nativeRange:sorted_selection(current)];
    NSRange glyphs = [_layout glyphRangeForTextContainer:_container];
    if (self.window.firstResponder == self && selected.length != 0) {
        NSRange highlighted = [_layout glyphRangeForCharacterRange:selected actualCharacterRange:NULL];
        [NSColor.selectedTextBackgroundColor setFill];
        [_layout enumerateEnclosingRectsForGlyphRange:highlighted
                             withinSelectedGlyphRange:highlighted inTextContainer:_container
                                          usingBlock:^(NSRect box, BOOL *stop) {
            (void)stop;
            NSRectFill(NSOffsetRect(box, inset, inset));
        }];
    }
    [_layout drawGlyphsForGlyphRange:glyphs atPoint:NSMakePoint(inset, inset)];
    if (self.window.isKeyWindow && self.window.firstResponder == self &&
        selected.length == 0 && (_marked == nil || _markedSelectionVisible)) {
        [NSColor.textColor setFill];
        NSRectFill([self caretAtCharacter:selected.location]);
    }
}

- (NSTextInputContext *)inputContext { return _bridge.textInputContext; }

- (BOOL)becomeFirstResponder
{
    BOOL accepted = [super becomeFirstResponder];
    if (accepted && _context != NULL) {
        accepted = ime_context_focus(_context) == IME_OK;
    }
    self.needsDisplay = YES;
    return accepted;
}

- (BOOL)resignFirstResponder
{
    BOOL accepted = [super resignFirstResponder];
    if (accepted && _context != NULL) {
        accepted = ime_context_blur(_context) == IME_OK;
    }
    self.needsDisplay = YES;
    return accepted;
}

- (void)focusChanged:(NSNotification *)note
{
    (void)note;
    if (_context != NULL && self.window.firstResponder == self) {
        if (self.window.isKeyWindow) {
            ime_context_focus(_context);
        } else {
            ime_context_blur(_context);
        }
    }
    self.needsDisplay = YES;
}

- (void)geometryChanged:(NSNotification *)note
{
    (void)note;
    if (_context != NULL) {
        ime_context_notify_layout_changed(_context);
    }
}

- (void)keyDown:(NSEvent *)event
{
    if (![_bridge handleEvent:event]) {
        [super keyDown:event];
    }
}

- (uint64_t)offsetAtPoint:(NSPoint)local
{
    [self layoutSubtreeIfNeeded];
    if (_storage.length == 0 || local.y >= NSMaxY([_layout usedRectForTextContainer:_container]) + inset) {
        return _visible.length;
    }
    local.x -= inset;
    local.y -= inset;
    CGFloat fraction;
    NSUInteger character = [_layout characterIndexForPoint:local inTextContainer:_container
                                  fractionOfDistanceBetweenInsertionPoints:&fraction];
    if (character < _storage.length && fraction >= 0.5) {
        character = NSMaxRange([_storage.string rangeOfComposedCharacterSequenceAtIndex:character]);
    }
    return [self byteAtCharacter:character];
}

- (void)mouseDown:(NSEvent *)event
{
    if (![self.window makeFirstResponder:self] || [_bridge handleEvent:event]) {
        return;
    }
    ime_context_reset(_context);
    const uint64_t offset = [self offsetAtPoint:[self convertPoint:event.locationInWindow fromView:nil]];
    const BOOL extend = (event.modifierFlags & NSEventModifierFlagShift) != 0;
    [self setHostSelection:(ime_selection){extend ? _selection.anchor : offset, offset}];
}

- (void)setHostSelection:(ime_selection)selection
{
    _selection = selection;
    ++_revision;
    ime_context_notify_text_changed(_context);
    self.needsDisplay = YES;
}

- (void)moveCursorRight:(BOOL)right extending:(BOOL)extend
{
    ime_context_reset(_context);
    NSString *text = self.committedText;
    NSUInteger cursor = utf16_index(_document, _selection.cursor);
    if (!extend && _selection.anchor != _selection.cursor) {
        ime_range selected = sorted_selection(_selection);
        cursor = utf16_index(_document, right ? selected.end : selected.start);
    } else if (right && cursor < text.length) {
        cursor = NSMaxRange([text rangeOfComposedCharacterSequenceAtIndex:cursor]);
    } else if (!right && cursor > 0) {
        cursor = [text rangeOfComposedCharacterSequenceAtIndex:cursor - 1].location;
    }
    const uint64_t next = utf8([text substringToIndex:cursor]).length;
    [self setHostSelection:(ime_selection){extend ? _selection.anchor : next, next}];
}

- (void)moveLeft:(id)sender { (void)sender; [self moveCursorRight:NO extending:NO]; }
- (void)moveRight:(id)sender { (void)sender; [self moveCursorRight:YES extending:NO]; }
- (void)moveLeftAndModifySelection:(id)sender { (void)sender; [self moveCursorRight:NO extending:YES]; }
- (void)moveRightAndModifySelection:(id)sender { (void)sender; [self moveCursorRight:YES extending:YES]; }
- (void)selectAll:(id)sender
{
    (void)sender;
    ime_context_reset(_context);
    [self setHostSelection:(ime_selection){0, _document.length}];
}

- (void)cancelOperation:(id)sender { (void)sender; ime_context_reset(_context); }
- (void)insertTab:(id)sender { (void)sender; [self.window selectNextKeyView:self]; }
- (void)insertBacktab:(id)sender { (void)sender; [self.window selectPreviousKeyView:self]; }

- (void)insertNewline:(id)sender
{
    (void)sender;
    [_bridge insertText:@"\n" replacementRange:NSMakeRange(NSNotFound, 0)];
}

- (void)deleteBackward:(id)sender
{
    (void)sender;
    ime_context_reset(_context);
    NSRange selection = [self nativeRange:sorted_selection(_selection)];
    if (selection.length == 0 && selection.location > 0) {
        selection = [_storage.string rangeOfComposedCharacterSequenceAtIndex:selection.location - 1];
    }
    if (selection.length != 0) {
        [_bridge insertText:@"" replacementRange:selection];
    }
}

- (void)restoreText:(NSData *)text selection:(ime_selection)selection
{
    ime_context_reset(_context);
    NSData *old = _document;
    ime_selection oldSelection = _selection;
    [self.undoManager registerUndoWithTarget:self handler:^(Editor *target) {
        [target restoreText:old selection:oldSelection];
    }];
    _document = text;
    _selection = selection;
    ++_revision;
    ime_context_notify_text_changed(_context);
    [self refresh];
}

static ime_result get_document(void *userdata, ime_document_info *out)
{
    Editor *editor = (__bridge Editor *)userdata;
    *out = (ime_document_info){editor->_revision, editor->_document.length, editor->_selection};
    return IME_OK;
}

static ime_result get_text(void *userdata, uint64_t revision, ime_range range, char *out)
{
    Editor *editor = (__bridge Editor *)userdata;
    if (revision != editor->_revision || range.start > range.end || range.end > editor->_document.length) {
        return IME_STALE;
    }
    [editor->_document getBytes:out range:NSMakeRange(range.start, range.end - range.start)];
    return IME_OK;
}

static ime_result edit_document(void *userdata, const ime_transaction *transaction, uint64_t *revision)
{
    Editor *editor = (__bridge Editor *)userdata;
    if (editor->_revision != transaction->base_revision) {
        return IME_STALE;
    }
    NSMutableData *document = nil;
    NSData *marked = editor->_marked;
    ime_range replacement = editor->_replacement;
    ime_selection selection = editor->_selection;
    ime_selection markedSelection = editor->_markedSelection;
    bool caretVisible = editor->_markedSelectionVisible;
    for (size_t index = 0; index < transaction->edit_count; ++index) {
        const ime_edit *edit = &transaction->edits[index];
        switch (edit->type) {
        case IME_EDIT_REPLACE: {
            if (document == nil) {
                document = [editor->_document mutableCopy];
            }
            const ime_range range = edit->data.replace.range;
            const ime_string text = edit->data.replace.text;
            [document replaceBytesInRange:NSMakeRange(range.start, range.end - range.start)
                                withBytes:text.text length:text.length];
            break;
        }
        case IME_EDIT_SET_SELECTION:
            selection = edit->data.selection;
            break;
        case IME_EDIT_SET_PREEDIT: {
            ime_preedit preedit = edit->data.preedit;
            marked = [NSData dataWithBytes:preedit.text.text length:preedit.text.length];
            replacement = preedit.replacement;
            markedSelection = preedit.selection;
            caretVisible = preedit.selection_visible != 0;
            break;
        }
        case IME_EDIT_CLEAR_PREEDIT:
            marked = nil;
            break;
        default:
            return IME_INVALID_ARGUMENT;
        }
    }
    if (document != nil) {
        NSData *old = editor->_document;
        ime_selection oldSelection = editor->_selection;
        [editor.undoManager registerUndoWithTarget:editor handler:^(Editor *target) {
            [target restoreText:old selection:oldSelection];
        }];
        editor->_document = document;
        ++editor->_undoCount;
    }
    if (document != nil || selection.anchor != editor->_selection.anchor ||
        selection.cursor != editor->_selection.cursor) {
        ++editor->_revision;
    }
    editor->_selection = selection;
    editor->_marked = marked;
    editor->_replacement = replacement;
    editor->_markedSelection = markedSelection;
    editor->_markedSelectionVisible = caretVisible;
    *revision = editor->_revision;
    [editor refresh];
    if (editor.traceInput) {
        const char *source = editor.bridge.textInputContext.selectedKeyboardInputSource.UTF8String;
        printf("editor=%s source=%s transaction=%zu marked-bytes=%lu commits=%lu revision=%llu\n",
            editor.identifier.UTF8String, source != NULL ? source : "unknown",
            transaction->edit_count, (unsigned long)editor->_marked.length,
            (unsigned long)editor->_undoCount, (unsigned long long)editor->_revision);
        fflush(stdout);
    }
    return IME_OK;
}

static ime_result text_rect(void *userdata, ime_range range, ime_range *actual, ime_rect *out)
{
    Editor *editor = (__bridge Editor *)userdata;
    NSView *root = editor->_root;
    if (root == nil || range.end > editor->_visible.length) {
        return IME_NO_LAYOUT;
    }
    [editor layoutSubtreeIfNeeded];
    const NSRange characters = [editor nativeRange:range];
    NSRect local = [editor caretAtCharacter:characters.location];
    *actual = (ime_range){range.start, range.start};
    if (characters.length != 0) {
        NSRange glyphs = [editor->_layout glyphRangeForCharacterRange:characters actualCharacterRange:NULL];
        if (glyphs.length != 0) {
            NSRange line;
            [editor->_layout lineFragmentRectForGlyphAtIndex:glyphs.location effectiveRange:&line];
            glyphs = NSIntersectionRange(glyphs, line);
            local = NSOffsetRect([editor->_layout boundingRectForGlyphRange:glyphs
                                              inTextContainer:editor->_container], inset, inset);
            NSRange covered = [editor->_layout characterRangeForGlyphRange:glyphs actualGlyphRange:NULL];
            NSUInteger end = NSMaxRange(covered);
            if (end > NSMaxRange(characters)) {
                end = NSMaxRange(characters);
            }
            actual->end = [editor byteAtCharacter:end];
        }
    }
    if (!NSIntersectsRect(local, editor.visibleRect)) {
        return IME_NO_LAYOUT;
    }
    const NSRect rect = [root convertRect:local fromView:editor];
    const double y = root.isFlipped ? NSMinY(rect) - NSMinY(root.bounds) : NSMaxY(root.bounds) - NSMaxY(rect);
    *out = (ime_rect){NSMinX(rect) - NSMinX(root.bounds), y, NSWidth(rect), NSHeight(rect)};
    if (editor.traceInput) {
        printf("editor=%s layout=ok range=%llu:%llu rect=%.1f,%.1f,%.1f,%.1f\n",
            editor.identifier.UTF8String, (unsigned long long)actual->start, (unsigned long long)actual->end,
            out->x, out->y, out->width, out->height);
        fflush(stdout);
    }
    return IME_OK;
}

static ime_result hit_test(void *userdata, ime_point point, uint64_t *out)
{
    Editor *editor = (__bridge Editor *)userdata;
    NSView *root = editor->_root;
    if (root == nil) {
        return IME_NO_LAYOUT;
    }
    const double y = root.isFlipped ? NSMinY(root.bounds) + point.y : NSMaxY(root.bounds) - point.y;
    *out = [editor offsetAtPoint:[editor convertPoint:NSMakePoint(NSMinX(root.bounds) + point.x, y)
                                            fromView:root]];
    return IME_OK;
}

- (ime_result)connect:(ime_surface *)surface root:(NSView *)root
{
    _root = root;
    const ime_client client = {
        .struct_size = sizeof(client), .userdata = (__bridge void *)self,
        .get_document_info = get_document, .get_text = get_text, .apply_transaction = edit_document,
        .get_text_rect = text_rect, .hit_test = hit_test, .input_purpose = IME_INPUT_TEXT
    };
    ime_result result = ime_context_create(surface, &client, &_context);
    if (result != IME_OK) {
        return result;
    }
    IMEBridgeInputClient *bridge = nil;
    result = ime_macos_bind(_context, self, &bridge);
    if (result != IME_OK) {
        ime_context_destroy(_context);
        _context = NULL;
        return result;
    }
    _bridge = bridge;
    return IME_OK;
}

- (void)disconnect
{
    if (_context != NULL) {
        if (ime_context_destroy(_context) != IME_OK) {
            abort();
        }
        _context = NULL;
        _bridge = nil;
    }
    [NSNotificationCenter.defaultCenter removeObserver:self];
}

@end

@interface App : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(nonatomic) BOOL selfTest;
@property(nonatomic) BOOL traceInput;
@end

@implementation App {
    NSWindow *_window;
    Editor *_top;
    Editor *_bottom;
    ime_runtime *_runtime;
    ime_surface *_surface;
    NSWindow *_secondWindow;
    Editor *_secondEditor;
    ime_surface *_secondSurface;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    (void)note;
    NSMenu *menu = [NSMenu new];
    NSMenuItem *appItem = [NSMenuItem new];
    [menu addItem:appItem];
    appItem.submenu = [[NSMenu alloc] initWithTitle:@"IME Bridge"];
    [appItem.submenu addItemWithTitle:@"Quit IME Bridge" action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenuItem *editItem = [NSMenuItem new];
    [menu addItem:editItem];
    editItem.submenu = [[NSMenu alloc] initWithTitle:@"Edit"];
    [editItem.submenu addItemWithTitle:@"Undo" action:NSSelectorFromString(@"undo:") keyEquivalent:@"z"];
    [editItem.submenu addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    NSMenuItem *windowItem = [NSMenuItem new];
    [menu addItem:windowItem];
    windowItem.submenu = [[NSMenu alloc] initWithTitle:@"Window"];
    NSMenuItem *openSecond = [windowItem.submenu addItemWithTitle:@"Open Second Window"
        action:@selector(openSecondWindow:) keyEquivalent:@"n"];
    openSecond.target = self;
    NSApp.mainMenu = menu;

    const NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
        NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 660, 560)
                                         styleMask:style backing:NSBackingStoreBuffered defer:NO];
    _window.title = @"libimebridge — macOS";
    _window.delegate = self;
    _window.releasedWhenClosed = NO;
    _window.minSize = NSMakeSize(320, 280);

    NSStackView *root = [[NSStackView alloc] initWithFrame:_window.contentView.bounds];
    root.orientation = NSUserInterfaceLayoutOrientationVertical;
    root.distribution = NSStackViewDistributionFillEqually;
    root.alignment = NSLayoutAttributeWidth;
    root.spacing = 8;
    root.edgeInsets = NSEdgeInsetsMake(12, 12, 12, 12);
    _window.contentView = root;
    if (ime_runtime_create(NULL, &_runtime) != IME_OK || ime_macos_attach(_runtime, root, &_surface) != IME_OK) {
        fputs("Could not initialize AppKit backend\n", stderr);
        exit(EXIT_FAILURE);
    }

    _top = [self addEditorTo:root surface:_surface];
    _bottom = [self addEditorTo:root surface:_surface];
    _top.identifier = @"top";
    _bottom.identifier = @"bottom";
    _top.traceInput = self.traceInput;
    _bottom.traceInput = self.traceInput;
    _top.nextKeyView = _bottom;
    _bottom.nextKeyView = _top;
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_top];
    [NSApp activate];

    if (self.selfTest) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            [self runSelfTest];
        });
    }
}

- (Editor *)addEditorTo:(NSStackView *)root surface:(ime_surface *)surface
{
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 620, 250)];
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = YES;
    scroll.borderType = NSBezelBorder;
    Editor *editor = [[Editor alloc] initWithFrame:scroll.contentView.bounds];
    scroll.documentView = editor;
    [root addArrangedSubview:scroll];
    if ([editor connect:surface root:root] != IME_OK) {
        fputs("Could not bind the editor view\n", stderr);
        exit(EXIT_FAILURE);
    }
    scroll.contentView.postsBoundsChangedNotifications = YES;
    NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
    NSWindow *window = root.window;
    [center addObserver:editor selector:@selector(geometryChanged:) name:NSViewBoundsDidChangeNotification
                 object:scroll.contentView];
    for (NSNotificationName name in @[NSWindowDidMoveNotification, NSWindowDidResizeNotification,
                                     NSWindowDidChangeBackingPropertiesNotification]) {
        [center addObserver:editor selector:@selector(geometryChanged:) name:name object:window];
    }
    [center addObserver:editor selector:@selector(focusChanged:) name:NSWindowDidBecomeKeyNotification object:window];
    [center addObserver:editor selector:@selector(focusChanged:) name:NSWindowDidResignKeyNotification object:window];
    return editor;
}

static void require(BOOL condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "AppKit self-test failed: %s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void pump_events(NSTimeInterval seconds)
{
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

- (BOOL)activateTestEditor
{
    [NSRunningApplication.currentApplication activateWithOptions:NSApplicationActivateAllWindows];
    [NSApp activate];
    [_window makeKeyAndOrderFront:nil];
    NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:2.5];
    while (!_window.isKeyWindow && deadline.timeIntervalSinceNow > 0) {
        pump_events(0.1);
    }
    [_window makeFirstResponder:_top];
    if (!_window.isKeyWindow || _window.firstResponder != _top) {
        fprintf(stderr, "Activation state: app=%d key=%d responder=%d\n",
            NSApp.isActive, _window.isKeyWindow, _window.firstResponder == _top);
        return NO;
    }
    return YES;
}

- (void)openSecondWindow:(id)sender
{
    (void)sender;
    if (_secondWindow != nil) {
        [_secondWindow makeKeyAndOrderFront:nil];
        return;
    }
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 380, 240)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
        backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed = NO;
    window.title = @"libimebridge — Second Window";
    window.delegate = self;
    NSStackView *root = [[NSStackView alloc] initWithFrame:window.contentView.bounds];
    root.orientation = NSUserInterfaceLayoutOrientationVertical;
    root.alignment = NSLayoutAttributeWidth;
    window.contentView = root;

    if (ime_macos_attach(_runtime, root, &_secondSurface) != IME_OK) {
        fputs("Could not attach the second window\n", stderr);
        return;
    }
    _secondWindow = window;
    _secondEditor = [self addEditorTo:root surface:_secondSurface];
    _secondEditor.identifier = @"second-window";
    _secondEditor.traceInput = self.traceInput;
    [window setFrameTopLeftPoint:NSMakePoint(NSMinX(_window.frame) + 30, NSMaxY(_window.frame) - 30)];
    [window makeKeyAndOrderFront:nil];
    [window makeFirstResponder:_secondEditor];
}

- (void)testWindowSwitch
{
    IMEBridgeInputClient *previous = _bottom.bridge;
    const NSRange missing = NSMakeRange(NSNotFound, 0);
    [previous setMarkedText:@"旧" selectedRange:NSMakeRange(1, 0) replacementRange:missing];
    require(previous.hasMarkedText, "preedit before switching windows");
    [self openSecondWindow:nil];
    NSWindow *window = _secondWindow;
    Editor *other = _secondEditor;
    IMEBridgeInputClient *current = other.bridge;
    require(window.isKeyWindow && window.firstResponder == other, "focus the second window");
    require(NSTextInputContext.currentInputContext == current.textInputContext,
        "AppKit activated the second input context");
    window.level = NSFloatingWindowLevel + 1;
    require(current.windowLevel == window.level, "candidate accessory uses the host window level");

    NSEvent *foreignKey = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
        modifierFlags:0 timestamp:0 windowNumber:_window.windowNumber context:nil
        characters:@"q" charactersIgnoringModifiers:@"q" isARepeat:NO keyCode:12];
    require(foreignKey != nil && ![current handleEvent:foreignKey], "input from another window is ignored");
    require(_bottom.markedText.length == 0, "switching windows cancelled the previous preedit");
    [previous insertText:@"遅延" replacementRange:missing];
    require([_bottom.committedText hasPrefix:@"AQねB"] && [other.committedText hasPrefix:@"A😀B"],
        "late commit cannot reach either document after switching windows");

    NSRect beforeMove = [current firstRectForCharacterRange:NSMakeRange(1, 0) actualRange:NULL];
    NSPoint origin = window.frame.origin;
    [window setFrameOrigin:NSMakePoint(origin.x + 20, origin.y + 10)];
    NSRect afterMove = [current firstRectForCharacterRange:NSMakeRange(1, 0) actualRange:NULL];
    require(NSHeight(beforeMove) > 0 && NSHeight(afterMove) > 0 &&
        fabs(NSMinX(afterMove) - NSMinX(beforeMove) - 20) < 1 &&
        fabs(NSMinY(afterMove) - NSMinY(beforeMove) - 10) < 1, "screen geometry after moving a window");

    [current setMarkedText:@"向こう" selectedRange:NSMakeRange(3, 0) replacementRange:missing];
    [current insertText:@"外" replacementRange:NSMakeRange(2, 1)];
    require(!current.hasMarkedText && [other.committedText hasPrefix:@"A向外うB"] && other.undoCount == 1,
        "a replacement inside the visible mark commits in one transaction");

    [current setMarkedText:@"仮" selectedRange:NSMakeRange(1, 0) replacementRange:missing];
    require(current.hasMarkedText, "preedit in the second window");
    [window close];
    [current insertText:@"遅延" replacementRange:missing];
    require(_secondSurface == NULL && current.textInputContext == nil && other.markedText.length == 0 &&
        [other.committedText hasPrefix:@"A向外うB"], "closing a window discards its composition");
    require([self activateTestEditor] && NSTextInputContext.currentInputContext == _top.bridge.textInputContext,
        "AppKit activated the first window again");
}

- (void)runSelfTest
{
    require([self activateTestEditor], "initial responder");
    IMEBridgeInputClient *bridge = _top.bridge;
    const NSRange missing = NSMakeRange(NSNotFound, 0);
    require(NSEqualRanges(bridge.selectedRange, NSMakeRange(1, 2)), "UTF-16 selected emoji");
    NSRange actual;
    require([[[bridge attributedSubstringForProposedRange:NSMakeRange(2, 0) actualRange:&actual] string]
        isEqualToString:@"😀"] && NSEqualRanges(actual, NSMakeRange(1, 2)), "query inside a surrogate pair");
    [bridge setMarkedText:[[NSAttributedString alloc] initWithString:@"にほん"]
            selectedRange:NSMakeRange(3, 0) replacementRange:missing];
    require(bridge.hasMarkedText && NSEqualRanges(bridge.markedRange, NSMakeRange(1, 3)), "marked range");
    require([_top.committedText hasPrefix:@"A😀B"] && [_top.markedText isEqualToString:@"にほん"],
        "preedit stayed out of committed text");
    require([[[bridge attributedSubstringForProposedRange:NSMakeRange(0, 5) actualRange:&actual] string]
        isEqualToString:@"AにほんB"], "virtual document");
    require(NSEqualRanges(actual, NSMakeRange(0, 5)), "actual substring range");
    NSRect rect = [bridge firstRectForCharacterRange:NSMakeRange(2, 0) actualRange:&actual];
    require(rect.size.height > 0 && NSEqualRanges(actual, NSMakeRange(2, 0)), "screen geometry");
    require([bridge characterIndexForPoint:NSMakePoint(NSMinX(rect), NSMidY(rect))] == 2, "hit test");
    [bridge setMarkedText:@"本" selectedRange:NSMakeRange(1, 0) replacementRange:NSMakeRange(1, 2)];
    require([_top.markedText isEqualToString:@"に本"], "replacement relative to marked text");
    [bridge doCommandBySelector:@selector(cancelOperation:)];
    require(!bridge.hasMarkedText && [_top.committedText hasPrefix:@"A😀B"] && _top.undoCount == 0, "cancel");
    [bridge setMarkedText:@"にほん" selectedRange:NSMakeRange(3, 0) replacementRange:missing];
    [bridge insertText:@"日本" replacementRange:missing];
    require([_top.committedText hasPrefix:@"A日本B"] && _top.undoCount == 1, "commit once");
    NSScrollView *scroll = _top.enclosingScrollView;
    NSRange later = [_top.committedText rangeOfString:@"1\n2"];
    NSRange laterCaret = NSMakeRange(later.location, 0);
    NSRect beforeScroll = [bridge firstRectForCharacterRange:laterCaret actualRange:NULL];
    [scroll.contentView scrollToPoint:NSMakePoint(0, 20)];
    [scroll reflectScrolledClipView:scroll.contentView];
    NSRect afterScroll = [bridge firstRectForCharacterRange:laterCaret actualRange:NULL];
    require(NSHeight(beforeScroll) > 0 && NSHeight(afterScroll) > 0 &&
        NSMinY(afterScroll) > NSMinY(beforeScroll), "screen geometry after scrolling");
    [bridge setMarkedText:@"x" selectedRange:NSMakeRange(1, 0) replacementRange:missing];
    [_window makeFirstResponder:_bottom];
    [bridge insertText:@"old" replacementRange:missing];
    require(!bridge.hasMarkedText && [_top.committedText hasPrefix:@"A日本B"] &&
        [_bottom.committedText hasPrefix:@"A😀B"], "focus isolation");
    IMEBridgeInputClient *bottom = _bottom.bridge;
    [bottom insertText:@"Q" replacementRange:missing];
    require([_bottom.committedText hasPrefix:@"AQB"], "ordinary text");
    [bottom setMarkedText:@"ね" selectedRange:NSMakeRange(1, 0) replacementRange:missing];
    [bottom unmarkText];
    require(!bottom.hasMarkedText && [_bottom.committedText hasPrefix:@"AQねB"], "accept marked text");
    [self testWindowSwitch];
    [self disconnect];
    require(!bridge.hasMarkedText && bridge.textInputContext == nil, "retained bridge is inert after detach");
    puts("AppKit self-test passed");
    exit(EXIT_SUCCESS);
}

- (void)windowWillClose:(NSNotification *)note
{
    if (note.object == _secondWindow) {
        [_secondEditor disconnect];
        ime_surface_destroy(_secondSurface);
        _secondSurface = NULL;
        _secondEditor = nil;
        _secondWindow = nil;
        return;
    }
    [self disconnect];
}

- (void)disconnect
{
    [_secondWindow close];
    [_top disconnect];
    [_bottom disconnect];
    if (_surface != NULL) {
        ime_surface_destroy(_surface);
        _surface = NULL;
    }
    if (_runtime != NULL) {
        ime_runtime_destroy(_runtime);
        _runtime = NULL;
    }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)sender
{
    (void)sender;
    return YES;
}

@end

int main(int argc, const char *argv[])
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        App *delegate = [App new];
        for (int i = 1; i < argc; ++i) {
            if (strcmp(argv[i], "--self-test") == 0) {
                delegate.selfTest = YES;
            } else if (strcmp(argv[i], "--trace-input") == 0) {
                delegate.traceInput = YES;
            }
        }
        NSApp.delegate = delegate;
        [NSApp run];
    }
    return EXIT_SUCCESS;
}
