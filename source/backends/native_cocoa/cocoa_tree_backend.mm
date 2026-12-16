#include "cocoa_tree_backend.hpp"

#include "core/entry_lines.hpp"
#include "core/icon_loader.hpp"
#include "core/icon_registry.hpp"
#include "core/image_loader.hpp"
#include "core/markdown/image_state.hpp"
#include "core/markdown/markdown.hpp"
#include "core/markdown/markdown_to_html.hpp"
#include "core/open_url.hpp"
#include "core/paste_file.hpp"
#include "core/style.hpp"
#include "core/theme_color.hpp"
#include "core/tree/dispatch.hpp"
#include "core/tree/persistent.hpp"
#include "core/tree/props.hpp"
#include "core/tree/reconcile.hpp"
#include "core/widgets/page_badge.hpp"

#import <AVFoundation/AVFoundation.h>
#import <AVKit/AVKit.h>
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#if !__has_feature(objc_arc)
#error "cocoa_tree_backend.mm must be compiled with -fobjc-arc"
#endif

@interface N8VBoxView : NSView {
@public
  std::function<void()> onLayout;
  bool blocksEvents;
  bool shieldsCursor;
}
@property(nonatomic, strong) NSColor *fillColor;
@property(nonatomic, strong) NSColor *borderColor;
@property(nonatomic, strong) NSColor *accentColor;
@property(nonatomic) CGFloat cornerRadius;
@end

@implementation N8VBoxView
- (BOOL)isFlipped {
  return YES;
}
- (NSView *)hitTest:(NSPoint)point {
  if (NSView *hit = [super hitTest:point]) return hit;
  if (self.hidden) return nil;
  const NSPoint local = [self convertPoint:point fromView:self.superview];
  for (NSView *child in self.subviews.reverseObjectEnumerator)
    if (NSView *hit = [child hitTest:local]) return hit;
  return nil;
}
- (void)setFrameSize:(NSSize)size {
  [super setFrameSize:size];
  if (onLayout) self.needsLayout = YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  return blocksEvents || [super acceptsFirstMouse:event];
}
- (void)mouseDown:(NSEvent *)event {
  if (!blocksEvents) [super mouseDown:event];
}
- (void)mouseUp:(NSEvent *)event {
  if (!blocksEvents) [super mouseUp:event];
}
- (void)mouseDragged:(NSEvent *)event {
  if (!blocksEvents) [super mouseDragged:event];
}
- (void)rightMouseDown:(NSEvent *)event {
  if (!blocksEvents) [super rightMouseDown:event];
}
- (void)rightMouseUp:(NSEvent *)event {
  if (!blocksEvents) [super rightMouseUp:event];
}
- (void)otherMouseDown:(NSEvent *)event {
  if (!blocksEvents) [super otherMouseDown:event];
}
- (void)scrollWheel:(NSEvent *)event {
  if (!blocksEvents) [super scrollWheel:event];
}
- (NSMenu *)menuForEvent:(NSEvent *)event {
  return blocksEvents ? nil : [super menuForEvent:event];
}
- (void)resetCursorRects {
  if (blocksEvents || shieldsCursor) [self addCursorRect:self.bounds cursor:NSCursor.arrowCursor];
}
- (void)layout {
  [super layout];
  if (onLayout) onLayout();
}
- (void)drawRect:(NSRect)dirty {
  (void)dirty;
  if (!_fillColor && !_borderColor && !_accentColor) return;
  const NSRect box = NSInsetRect(self.bounds, 0.5, 0.5);
  NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:box xRadius:_cornerRadius yRadius:_cornerRadius];
  if (_fillColor) {
    [_fillColor setFill];
    [shape fill];
  }
  if (_accentColor) {
    [NSGraphicsContext saveGraphicsState];
    [shape addClip];
    [_accentColor setFill];
    NSRectFill(NSMakeRect(0, 0, 4, self.bounds.size.height));
    [NSGraphicsContext restoreGraphicsState];
  }
  if (_borderColor) {
    [_borderColor setStroke];
    shape.lineWidth = 1.0;
    [shape stroke];
  }
}
@end

@interface N8VRuleView : NSView
@property(nonatomic, strong) NSColor *color;
@end

@implementation N8VRuleView
- (void)drawRect:(NSRect)dirty {
  (void)dirty;
  [(_color ?: [NSColor separatorColor]) setFill];
  NSRectFillUsingOperation(self.bounds, NSCompositingOperationSourceOver);
}
@end

@interface N8VBadgeView : NSView
@property(nonatomic, copy) NSString *text;
@property(nonatomic, strong) NSColor *color;
@end

@implementation N8VBadgeView
+ (NSDictionary *)attributes {
  return @{NSFontAttributeName : [NSFont systemFontOfSize:[NSFont smallSystemFontSize] weight:NSFontWeightSemibold], NSForegroundColorAttributeName : NSColor.whiteColor};
}
- (NSSize)intrinsicContentSize {
  const NSSize text = [(_text ?: @"") sizeWithAttributes:[N8VBadgeView attributes]];
  return NSMakeSize(std::max(text.width + 12.0, 20.0), 18.0);
}
- (void)drawRect:(NSRect)dirty {
  (void)dirty;
  const NSRect box = self.bounds;
  [(_color ?: NSColor.controlAccentColor) setFill];
  [[NSBezierPath bezierPathWithRoundedRect:box xRadius:box.size.height / 2 yRadius:box.size.height / 2] fill];
  NSDictionary *attrs = [N8VBadgeView attributes];
  const NSSize text = [(_text ?: @"") sizeWithAttributes:attrs];
  [(_text ?: @"") drawAtPoint:NSMakePoint(NSMidX(box) - text.width / 2, NSMidY(box) - text.height / 2) withAttributes:attrs];
}
@end

@interface N8VTarget : NSObject {
@public
  std::function<void(id)> fn;
}
- (void)fire:(id)sender;
@end

@implementation N8VTarget
- (void)fire:(id)sender {
  if (fn) fn(sender);
}
@end

@interface N8VHoverOwner : NSObject {
@public
  std::function<void(bool)> fn;
}
@end

@implementation N8VHoverOwner
- (void)mouseEntered:(NSEvent *)event {
  (void)event;
  if (fn) fn(true);
}
- (void)mouseExited:(NSEvent *)event {
  (void)event;
  if (fn) fn(false);
}
@end

@interface N8VLabel : NSTextField {
@public
  std::function<void()> onClick;
}
@property(nonatomic) BOOL clickable;
@end

@implementation N8VLabel
- (void)mouseDown:(NSEvent *)event {
  if (!_clickable) [super mouseDown:event];
}
- (void)mouseUp:(NSEvent *)event {
  if (!_clickable) {
    [super mouseUp:event];
    return;
  }
  const NSPoint here = [self convertPoint:event.locationInWindow fromView:nil];
  if (NSPointInRect(here, self.bounds) && onClick) onClick();
}
- (void)resetCursorRects {
  if (_clickable) [self addCursorRect:self.bounds cursor:NSCursor.pointingHandCursor];
}
@end

@interface N8VImageView : NSImageView {
@public
  std::function<void(float, float)> onClickAt;
  std::function<void(float, float)> onDrag;
  std::function<void(float, float, float)> onZoom;
  NSPoint dragFrom, dragLast;
  BOOL dragged;
}
@property(nonatomic) BOOL clickable;
@property(nonatomic) BOOL draggable;
@end

@implementation N8VImageView
- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  (void)event;
  return _clickable || _draggable;
}
- (void)mouseDown:(NSEvent *)event {
  dragFrom = dragLast = [self convertPoint:event.locationInWindow fromView:nil];
  dragged = NO;
  if (!_clickable && !_draggable) [super mouseDown:event];
}
- (void)mouseDragged:(NSEvent *)event {
  if (!_draggable || !onDrag) return;
  const NSPoint here = [self convertPoint:event.locationInWindow fromView:nil];
  if (!dragged && std::fabs(here.x - dragFrom.x) + std::fabs(here.y - dragFrom.y) < 4) return;
  dragged = YES;
  onDrag((float)(here.x - dragLast.x), (float)(here.y - dragLast.y));
  dragLast = here;
}
- (void)mouseUp:(NSEvent *)event {
  if (dragged) {
    dragged = NO;
    return;
  }
  if (!_clickable || !onClickAt) return;
  const NSPoint here = [self convertPoint:event.locationInWindow fromView:nil];
  const NSSize size = self.bounds.size;
  if (!NSPointInRect(here, self.bounds) || size.width <= 0 || size.height <= 0) return;
  onClickAt((float)(here.x / size.width), (float)(here.y / size.height));
}
- (void)magnifyWithEvent:(NSEvent *)event {
  if (!onZoom) {
    [super magnifyWithEvent:event];
    return;
  }
  const NSPoint here = [self convertPoint:event.locationInWindow fromView:nil];
  const NSSize size = self.bounds.size;
  onZoom((float)(1.0 + event.magnification), size.width > 0 ? (float)(here.x / size.width) : 0.5f, size.height > 0 ? (float)(here.y / size.height) : 0.5f);
}
- (void)scrollWheel:(NSEvent *)event {
  if (onZoom && (event.modifierFlags & (NSEventModifierFlagControl | NSEventModifierFlagCommand)) && event.scrollingDeltaY != 0) {
    const NSPoint here = [self convertPoint:event.locationInWindow fromView:nil];
    const NSSize size = self.bounds.size;
    const double step = event.hasPreciseScrollingDeltas ? event.scrollingDeltaY / 100.0 : event.scrollingDeltaY / 10.0;
    onZoom((float)std::exp(step), size.width > 0 ? (float)(here.x / size.width) : 0.5f, size.height > 0 ? (float)(here.y / size.height) : 0.5f);
    return;
  }
  [super scrollWheel:event];
}
- (void)resetCursorRects {
  if (_draggable) [self addCursorRect:self.bounds cursor:NSCursor.openHandCursor];
  else if (_clickable) [self addCursorRect:self.bounds cursor:NSCursor.pointingHandCursor];
}
@end

@interface N8VFieldDelegate : NSObject <NSTextFieldDelegate> {
@public
  std::function<void(NSString *)> onChange;
  std::function<bool(SEL)> onCommand;
}
@end

@implementation N8VFieldDelegate
- (void)controlTextDidChange:(NSNotification *)note {
  NSTextField *field = note.object;
  if (onChange) onChange(field.stringValue);
}
- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)command {
  (void)control;
  (void)textView;
  return onCommand && onCommand(command);
}
@end

@interface N8VTextView : NSTextView {
@public
  std::function<bool(NSEvent *)> onKeyDown;
  std::function<bool()> onPaste;
}
@property(nonatomic, copy) NSString *placeholder;
+ (void)clearSelectionsExcept:(N8VTextView *)keep;
@end

@implementation N8VTextView
+ (NSHashTable<N8VTextView *> *)instances {
  static NSHashTable<N8VTextView *> *table = [NSHashTable weakObjectsHashTable];
  return table;
}
+ (void)clearSelectionsExcept:(N8VTextView *)keep {
  for (N8VTextView *view in [self.instances allObjects])
    if (view != keep && view.selectedRange.length > 0) view.selectedRange = NSMakeRange(0, 0);
}
- (instancetype)initWithFrame:(NSRect)frame textContainer:(NSTextContainer *)container {
  if ((self = [super initWithFrame:frame textContainer:container])) [N8VTextView.instances addObject:self];
  return self;
}
- (void)setSelectedRanges:(NSArray<NSValue *> *)ranges affinity:(NSSelectionAffinity)affinity stillSelecting:(BOOL)stillSelecting {
  [super setSelectedRanges:ranges affinity:affinity stillSelecting:stillSelecting];
  if (self.selectedRange.length > 0 && self.window.firstResponder == self) [N8VTextView clearSelectionsExcept:self];
}
- (void)mouseDown:(NSEvent *)event {
  [N8VTextView clearSelectionsExcept:self];
  [super mouseDown:event];
}
- (void)keyDown:(NSEvent *)event {
  if (onKeyDown && onKeyDown(event)) return;
  [super keyDown:event];
}
- (void)paste:(id)sender {
  if (onPaste && onPaste()) return;
  [super paste:sender];
}
- (BOOL)becomeFirstResponder {
  self.needsDisplay = YES;
  return [super becomeFirstResponder];
}
- (void)drawRect:(NSRect)dirty {
  [super drawRect:dirty];
  if (self.string.length != 0 || _placeholder.length == 0) return;
  NSDictionary *attrs = @{NSFontAttributeName : self.font ?: [NSFont systemFontOfSize:0], NSForegroundColorAttributeName : NSColor.placeholderTextColor};
  const CGFloat padding = self.textContainer.lineFragmentPadding;
  const NSSize inset = self.textContainerInset;
  [_placeholder drawAtPoint:NSMakePoint(inset.width + padding, inset.height) withAttributes:attrs];
}
@end

@interface N8VTextDelegate : NSObject <NSTextViewDelegate> {
@public
  std::function<void()> onChange;
}
@end

@implementation N8VTextDelegate
- (void)textDidChange:(NSNotification *)note {
  (void)note;
  if (onChange) onChange();
}
- (BOOL)textView:(NSTextView *)view clickedOnLink:(id)link atIndex:(NSUInteger)index {
  (void)view;
  (void)index;
  NSString *url = [link isKindOfClass:NSURL.class] ? [(NSURL *)link absoluteString] : [link description];
  if (url.length == 0) return NO;
  n8v::detail::openUrl(url.UTF8String);
  return YES;
}
@end

@interface N8VSidebarRowView : NSTableRowView {
@public
  bool rail;
  bool clickable;
  bool hovered;
  bool pressed;
}
@end

@implementation N8VSidebarRowView
- (NSRect)highlightRect {
  const NSRect b = self.bounds;
  if (!rail) return NSInsetRect(b, 10, 0);
  const CGFloat side = std::min<CGFloat>(b.size.height - 8, 48);
  return NSMakeRect(std::floor((b.size.width - side) / 2), std::floor((b.size.height - side) / 2), side, side);
}
- (void)updateTrackingAreas {
  for (NSTrackingArea *area in self.trackingAreas) [self removeTrackingArea:area];
  if (clickable)
    [self addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                       options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                                         owner:self
                                                      userInfo:nil]];
  [super updateTrackingAreas];
}
- (void)refreshHover:(NSEvent *)event {
  NSView *top = self.window.contentView.superview;
  NSView *hit = event && top ? [top hitTest:[top convertPoint:event.locationInWindow fromView:nil]] : nil;
  const bool now = clickable && hit && (hit == self || [hit isDescendantOf:self]);
  if (now == hovered) return;
  hovered = now;
  self.needsDisplay = YES;
}
- (void)mouseEntered:(NSEvent *)event {
  [self refreshHover:event];
}
- (void)mouseMoved:(NSEvent *)event {
  [self refreshHover:event];
}
- (void)mouseExited:(NSEvent *)event {
  (void)event;
  [self refreshHover:nil];
}
- (void)mouseDown:(NSEvent *)event {
  if (clickable) {
    pressed = true;
    [self display];
  }
  [super mouseDown:event];
  if (pressed) {
    pressed = false;
    self.needsDisplay = YES;
  }
}
- (void)layout {
  [super layout];
  if (!rail) return;
  for (NSView *view in self.subviews)
    if ([view isKindOfClass:NSTableCellView.class]) view.frame = self.bounds;
}
- (void)drawBackgroundInRect:(NSRect)dirty {
  [super drawBackgroundInRect:dirty];
  NSColor *fill = nil;
  if (rail && self.selected) fill = NSColor.secondarySystemFillColor;
  else if (pressed) fill = NSColor.tertiarySystemFillColor;
  else if (hovered && !self.selected) fill = NSColor.quaternarySystemFillColor;
  if (!fill) return;
  const CGFloat radius = rail ? 12 : 6;
  [fill setFill];
  [[NSBezierPath bezierPathWithRoundedRect:[self highlightRect] xRadius:radius yRadius:radius] fill];
}
- (void)setSelected:(BOOL)selected {
  [super setSelected:selected];
  self.needsDisplay = YES;
}
@end

@interface N8VTableBridge : NSObject <NSTableViewDataSource, NSTableViewDelegate> {
@public
  std::function<NSTableRowView *(NSInteger)> rowViewForRow;
  std::function<NSInteger()> rowCount;
  std::function<NSView *(NSTableView *, NSInteger)> viewForRow;
  std::function<CGFloat(NSInteger)> heightOfRow;
  std::function<bool(NSInteger)> isGroupRow;
  std::function<bool(NSInteger)> shouldSelectRow;
  std::function<void()> selectionChanged;
}
@end

@implementation N8VTableBridge
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
  (void)table;
  return rowCount ? rowCount() : 0;
}
- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
  (void)column;
  return viewForRow ? viewForRow(table, row) : nil;
}
- (NSTableRowView *)tableView:(NSTableView *)table rowViewForRow:(NSInteger)row {
  (void)table;
  return rowViewForRow ? rowViewForRow(row) : nil;
}
- (CGFloat)tableView:(NSTableView *)table heightOfRow:(NSInteger)row {
  (void)table;
  return heightOfRow ? std::max<CGFloat>(1.0, heightOfRow(row)) : 24.0;
}
- (BOOL)tableView:(NSTableView *)table isGroupRow:(NSInteger)row {
  (void)table;
  return isGroupRow && isGroupRow(row);
}
- (BOOL)tableView:(NSTableView *)table shouldSelectRow:(NSInteger)row {
  (void)table;
  return !shouldSelectRow || shouldSelectRow(row);
}
- (void)tableViewSelectionDidChange:(NSNotification *)note {
  (void)note;
  if (selectionChanged) selectionChanged();
}
@end

@interface N8VAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate> {
@public
  std::function<void()> onQuit;
}
@end

@implementation N8VAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
  (void)app;
  if (onQuit) onQuit();
  return NSTerminateCancel;
}
- (void)windowWillClose:(NSNotification *)note {
  (void)note;
  if (onQuit) onQuit();
}
@end

namespace n8v::detail {
namespace {

using tree::BoundValue;
using tree::OwnedProps;
using tree::PNode;
namespace dispatch = tree::dispatch;

template <typename... Ts> struct Overloaded : Ts... {
  using Ts::operator()...;
};
template <typename... Ts> Overloaded(Ts...) -> Overloaded<Ts...>;

template <typename T> const T *propsOf(const PNode &node) { return std::get_if<T>(&node.current.props); }

constexpr CGFloat kUnbounded = 1.0e7;
constexpr CGFloat kDefaultIconSize = 16.0;
constexpr CGFloat kSidebarDefaultWidth = 220.0;
constexpr CGFloat kSidebarMinWidth = 160.0;
constexpr CGFloat kSidebarMaxWidth = 400.0;
constexpr CGFloat kHeaderButtonSize = 28.0;
constexpr CGFloat kCollapsedSidebarWidth = 72.0;
constexpr CGFloat kCollapsedRowHeight = 60.0;
constexpr CGFloat kCollapsedImageSize = 40.0;
constexpr CGFloat kStickyBottomEpsilon = 24.0;
constexpr CGFloat kMultilineInset = 4.0;
constexpr std::chrono::milliseconds kScrollSettleTime{50};
constexpr std::chrono::milliseconds kScrollRequestTimeout{2000};
constexpr double kBusyFrameSeconds = 1.0 / 60.0, kIdleFrameSeconds = 0.25;
constexpr int kSettleFrames = 4;
constexpr short kWakeSubtype = 0x6e38;

NSString *nsstr(std::string_view s) { return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @""; }
NSString *nsstr(const char *s) { return s ? ([NSString stringWithUTF8String:s] ?: @"") : @""; }
std::string utf8(NSString *s) { return s ? std::string(s.UTF8String ?: "") : std::string(); }
bool hasText(const char *s) { return s && *s; }

bool isDefaultColor(const n8v_color &c) { return c.a <= 0.0f || (c.r == 0.0f && c.g == 0.0f && c.b == 0.0f && c.a == 255.0f); }

NSColor *systemColorFor(n8v_named_color name) {
  switch (name) {
  case N8V_NAMED_COLOR_RED:
    return NSColor.systemRedColor;
  case N8V_NAMED_COLOR_ORANGE:
    return NSColor.systemOrangeColor;
  case N8V_NAMED_COLOR_YELLOW:
    return NSColor.systemYellowColor;
  case N8V_NAMED_COLOR_GREEN:
    return NSColor.systemGreenColor;
  case N8V_NAMED_COLOR_BLUE:
    return NSColor.systemBlueColor;
  case N8V_NAMED_COLOR_PURPLE:
    return NSColor.systemPurpleColor;
  case N8V_NAMED_COLOR_PINK:
    return NSColor.systemPinkColor;
  default:
    return nil;
  }
}

NSColor *nscolor(const n8v_color &c) {
  if (isThemeColor(c)) return systemColorFor(themeColorName(c));
  if (c.a <= 0.0f) return nil;
  return [NSColor colorWithSRGBRed:c.r / 255.0 green:c.g / 255.0 blue:c.b / 255.0 alpha:c.a / 255.0];
}

std::string hexOf(NSColor *color) {
  NSColor *rgb = [color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
  if (!rgb) return "#000000";
  char buffer[16];
  std::snprintf(
    buffer,
    sizeof buffer,
    "#%02X%02X%02X",
    (int)std::lround(rgb.redComponent * 255),
    (int)std::lround(rgb.greenComponent * 255),
    (int)std::lround(rgb.blueComponent * 255)
  );
  return buffer;
}

NSImage *imageFromDecoded(const DecodedImage *image, NSSize pointSize) {
  if (!image || image->width <= 0 || image->height <= 0) return nil;
  NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                  pixelsWide:image->width
                                                                  pixelsHigh:image->height
                                                               bitsPerSample:8
                                                             samplesPerPixel:4
                                                                    hasAlpha:YES
                                                                    isPlanar:NO
                                                              colorSpaceName:NSDeviceRGBColorSpace
                                                                bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                                                                 bytesPerRow:image->width * 4
                                                                bitsPerPixel:32];
  if (!rep) return nil;
  std::memcpy(rep.bitmapData, image->rgba, (size_t)image->width * (size_t)image->height * 4);
  rep = [rep bitmapImageRepByRetaggingWithColorSpace:NSColorSpace.sRGBColorSpace] ?: rep;
  rep.size = pointSize;
  NSImage *result = [[NSImage alloc] initWithSize:pointSize];
  [result addRepresentation:rep];
  return result;
}

CornerRadius radiusFor(const n8v_rounding &rounding) {
  switch (rounding.mode) {
  case N8V_ROUNDING_STYLE_DEFAULT:
    return activePaint().image().cornerRadius;
  case N8V_ROUNDING_NONE:
    return {};
  case N8V_ROUNDING_FIXED:
    return {rounding.radius.top_left, rounding.radius.top_right, rounding.radius.bottom_left, rounding.radius.bottom_right};
  }
  return {};
}

const char *sfSymbolFor(std::string_view name) {
  static const std::pair<const char *, const char *> table[] = {
    {"settings", "gearshape"},
    {"search", "magnifyingglass"},
    {"check", "checkmark"},
    {"close", "xmark"},
    {"menu", "line.3.horizontal"},
    {"add", "plus"},
    {"remove", "minus"},
    {"delete", "trash"},
    {"edit", "pencil"},
    {"copy", "doc.on.doc"},
    {"download", "arrow.down.circle"},
    {"upload", "arrow.up.circle"},
    {"refresh", "arrow.clockwise"},
    {"share", "square.and.arrow.up"},
    {"star", "star"},
    {"heart", "heart"},
    {"home", "house"},
    {"info", "info.circle"},
    {"warning", "exclamationmark.triangle"},
    {"error", "xmark.octagon"},
    {"notification", "bell"},
    {"notification-off", "bell.slash"},
    {"calendar", "calendar"},
    {"clock", "clock"},
    {"mail", "envelope"},
    {"folder", "folder"},
    {"file", "doc"},
    {"image", "photo"},
    {"link", "link"},
    {"lock", "lock"},
    {"unlock", "lock.open"},
    {"visibility", "eye"},
    {"visibility-off", "eye.slash"},
    {"wifi", "wifi"},
    {"volume", "speaker.wave.2"},
    {"mute", "speaker.slash"},
    {"play", "play.fill"},
    {"pause", "pause.fill"},
    {"fullscreen", "arrow.up.left.and.arrow.down.right"},
    {"fullscreen-exit", "arrow.down.right.and.arrow.up.left"},
    {"chevron-left", "chevron.left"},
    {"chevron-right", "chevron.right"},
    {"chevron-up", "chevron.up"},
    {"chevron-down", "chevron.down"},
    {"arrow-left", "arrow.left"},
    {"arrow-right", "arrow.right"},
    {"arrow-up", "arrow.up"},
    {"arrow-down", "arrow.down"},
    {"external-link", "arrow.up.right.square"},
    {"user", "person"},
    {"pin", "pin"},
    {"mention", "at"},
  };
  for (const auto &[n8vName, symbol] : table)
    if (name == n8vName) return symbol;
  return nullptr;
}

NSImage *iconImage(const char *name, CGFloat pointSize, bool filled) {
  if (!hasText(name)) return nil;
  NSImageSymbolConfiguration *config = [NSImageSymbolConfiguration configurationWithPointSize:pointSize * 0.85 weight:NSFontWeightRegular];
  auto symbol = [&](const char *symbolName) -> NSImage * {
    if (!symbolName) return nil;
    NSImage *image = nil;
    if (filled) image = [NSImage imageWithSystemSymbolName:[nsstr(symbolName) stringByAppendingString:@".fill"] accessibilityDescription:nsstr(name)];
    if (!image) image = [NSImage imageWithSystemSymbolName:nsstr(symbolName) accessibilityDescription:nsstr(name)];
    return image ? [image imageWithSymbolConfiguration:config] : nil;
  };
  if (NSImage *image = symbol(sfSymbolFor(name))) return image;
  if (NSImage *image = symbol(name)) return image;
  const CGFloat scale = NSScreen.mainScreen ? NSScreen.mainScreen.backingScaleFactor : 2.0;
  const DecodedImage *decoded = getOrDecodeIcon(name, (uint16_t)std::lround(pointSize * scale), n8v::Color{0, 0, 0, 255});
  NSImage *image = imageFromDecoded(decoded, NSMakeSize(pointSize, pointSize));
  [image setTemplate:YES];
  return image;
}

enum class NativeKind {
  Root,
  Flex,
  Panel,
  Floating,
  Sidebar,
  Page,
  Button,
  Text,
  Checkbox,
  Toggle,
  Radio,
  Entry,
  Dropdown,
  Slider,
  Image,
  Icon,
  Document,
  SidebarSection,
  SidebarDivider,
  Video,
  Audio,
  Divider,
  Tabs
};

struct NativeNode {
  NativeKind kind() const { return node ? (NativeKind)node->current.props.index() : NativeKind::Root; }

  PNode *node = nullptr;
  NativeNode *parentNode = nullptr;
  NSView *outer = nil;
  N8VBoxView *content = nil;
  NSScrollView *scroll = nil;
  NSView *widget = nil;
  NSMutableArray *keep = nil;

  NSTextField *field = nil;
  N8VTextView *textView = nil;
  NSScrollView *textScroll = nil;
  bool secure = false;

  NSTextField *label = nil;

  bool placeholderItem = false;

  NSSplitViewController *split = nil;
  NSSplitViewItem *sidebarItem = nil;
  NSButton *collapseButton = nil;
  NSTextField *titleLabel = nil;
  N8VBoxView *sidebarPanel = nil;
  NSButton *headerButtons[2] = {nil, nil};
  NSTableView *table = nil;
  NSScrollView *tableScroll = nil;
  N8VTableBridge *bridge = nil;
  N8VBoxView *contentArea = nil;
  std::vector<NativeNode *> rows;
  CGFloat appliedWidth = -1;
  CGFloat expandedWidth = 0;
  bool shownCollapsed = false;
  bool windowLevel = false;

  AVPlayer *player = nil;
  id endObserver = nil;
  std::shared_ptr<bool> loop = std::make_shared<bool>(false);
  std::string mediaSource;

  CGFloat imageWidth = 0, imageHeight = 0;
  const void *imageSource = nullptr;

  NSTrackingArea *tracking = nil;
  N8VHoverOwner *hoverOwner = nil;
  NSView *trackedView = nil;

  std::string registeredId;
  std::string iconKey;
  std::string itemsKey;
  std::string documentKey;
  bool floating = false;
  bool stickyBottom = false;
  bool stickyAtBottom = true;

  std::vector<NativeNode *> kids;
};

struct PendingScroll {
  NativeScrollRequest request;
  std::chrono::steady_clock::time_point requestedAt = std::chrono::steady_clock::now();
};

n8v_sizing fitSizing() { return n8v_sizing_fit(0.0f, 0.0f); }
n8v_sizing growSizing() { return n8v_sizing_grow(0.0f, 0.0f); }

n8v_sizing sizingFor(const NativeNode &nn, bool horizontal) {
  if (!nn.node) return growSizing();
  return std::visit(
    Overloaded{
      [&](const n8v_flex_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_panel_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_floating_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_document_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_icon_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_image_options &o) {
        n8v_sizing s = horizontal ? o.width : o.height;
        if (s.mode == N8V_SIZING_FIT && s.min <= 0.0f && s.max <= 0.0f) return n8v_sizing_fixed((float)(horizontal ? nn.imageWidth : nn.imageHeight));
        return s;
      },
      [&](const n8v_video_options &o) {
        n8v_sizing s = horizontal ? o.width : o.height;
        if (s.mode == N8V_SIZING_FIT && s.min <= 0.0f && s.max <= 0.0f) return n8v_sizing_fixed(horizontal ? 480.0f : 270.0f);
        return s;
      },
      [&](const n8v_audio_options &o) {
        if (!horizontal) return fitSizing();
        if (o.width.mode == N8V_SIZING_FIT && o.width.min <= 0.0f && o.width.max <= 0.0f) return n8v_sizing_fixed(320.0f);
        return o.width;
      },
      [&](const n8v_divider_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const n8v_sidebar_options &) { return growSizing(); },
      [&](const n8v_page_options &) { return growSizing(); },
      [&](const n8v_entry_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const n8v_dropdown_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const n8v_slider_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const auto &) { return fitSizing(); },
    },
    nn.node->current.props
  );
}

CGFloat clampTo(const n8v_sizing &s, CGFloat v) {
  if (s.max > 0.0f) v = std::min(v, (CGFloat)s.max);
  if (s.min > 0.0f) v = std::max(v, (CGFloat)s.min);
  return v;
}

bool isContainerKind(NativeKind k) { return k == NativeKind::Root || k == NativeKind::Flex || k == NativeKind::Panel || k == NativeKind::Floating || k == NativeKind::Page; }
bool isSidebarDecoration(NativeKind k) { return k == NativeKind::SidebarSection || k == NativeKind::SidebarDivider; }
bool isSidebarRow(NativeKind k) { return k == NativeKind::Page || isSidebarDecoration(k); }
bool isActionPage(const NativeNode &nn) {
  const auto *o = nn.node ? propsOf<n8v_page_options>(*nn.node) : nullptr;
  return o && o->action;
}

struct ContainerInfo {
  bool horizontal = false;
  CGFloat gap = 0;
  CGFloat padLeft = 0, padRight = 0, padTop = 0, padBottom = 0;
  n8v_align hAlign = N8V_ALIGN_START;
  n8v_align vAlign = N8V_ALIGN_START;
  bool wrap = false;
};

ContainerInfo infoFor(const NativeNode &nn) {
  ContainerInfo info;
  if (!nn.node) return info;
  auto pad = [&](const n8v_padding &p) { info.padLeft = p.left, info.padRight = p.right, info.padTop = p.top, info.padBottom = p.bottom; };
  std::visit(
    Overloaded{
      [&](const n8v_flex_options &o) {
        info.horizontal = o.direction == N8V_DIRECTION_HORIZONTAL;
        info.gap = o.gap;
        pad(o.padding);
        info.hAlign = o.h_align;
        info.vAlign = o.v_align;
        info.wrap = o.wrap && info.horizontal;
      },
      [&](const n8v_panel_options &o) {
        info.horizontal = o.direction == N8V_DIRECTION_HORIZONTAL;
        info.gap = o.gap;
        info.hAlign = o.h_align;
        info.vAlign = o.v_align;
        if (o.has_padding) {
          pad(o.padding);
        } else {
          const bool card = o.role == N8V_PANEL_ROLE_CARD;
          info.padLeft = info.padRight = card ? 12 : 10;
          info.padTop = info.padBottom = card ? 10 : 6;
        }
      },
      [](const auto &) {},
    },
    nn.node->current.props
  );
  return info;
}

struct Slot {
  NativeNode *nn = nullptr;
  CGFloat main = 0, cross = 0;
};

class CocoaTreeBackend final : public Backend, public tree::TreeOps {
public:
  ~CocoaTreeBackend() override { shutdown(); }

  bool supportsFlexWrap() const override { return true; }

  bool initialize(int width, int height, std::string_view title) override {
    @autoreleasepool {
      [NSApplication sharedApplication];
      [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
      delegate_ = [N8VAppDelegate new];
      delegate_->onQuit = [this] { closed_ = true; };
      NSApp.delegate = delegate_;
      buildMenu();
      [NSApp finishLaunching];

      const NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
      window_ = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height) styleMask:style backing:NSBackingStoreBuffered defer:NO];
      window_.releasedWhenClosed = NO;
      window_.title = nsstr(title);
      window_.delegate = delegate_;
      window_.tabbingMode = NSWindowTabbingModeDisallowed;
      window_.contentMinSize = NSMakeSize(200, 150);

      rootView_ = [[N8VBoxView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
      rootView_->onLayout = [this] { layoutAll(); };
      rootView_.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
      window_.contentView = rootView_;
      root_.outer = rootView_;
      root_.content = rootView_;

      window_.acceptsMouseMovedEvents = YES;
      clickMonitor_ = [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown | NSEventMaskKeyDown | NSEventMaskMouseMoved | NSEventMaskScrollWheel
                                     handler:^NSEvent *(NSEvent *event) {
                                       return onLocalEvent(event) ? event : nil;
                                     }];

      [window_ center];
      [window_ makeKeyAndOrderFront:nil];
      [NSApp activateIgnoringOtherApps:YES];
      lastDark_ = prefersDark();
    }
    return true;
  }

  bool pumpEvents() override {
    if (!window_) return false;
    const bool busy = settleFrames_ > 0 || videoPlaying_ || !pendingScrolls_.empty() || !pendingFocus_.empty();
    bool activity = false;
    @autoreleasepool {
      NSDate *until = [NSDate dateWithTimeIntervalSinceNow:busy ? kBusyFrameSeconds : kIdleFrameSeconds];
      NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
      while (event) {
        activity = true;
        if (!(event.type == NSEventTypeApplicationDefined && event.subtype == kWakeSubtype)) [NSApp sendEvent:event];
        event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:NSDate.distantPast inMode:NSDefaultRunLoopMode dequeue:YES];
      }
      [NSApp updateWindows];
    }
    if (activity) settleFrames_ = kSettleFrames;
    else if (settleFrames_ > 0) --settleFrames_;
    return !closed_;
  }

  bool prefersDark() const override {
    NSAppearance *appearance = window_ ? window_.effectiveAppearance : NSApp.effectiveAppearance;
    return [[appearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]] isEqualToString:NSAppearanceNameDarkAqua];
  }

  n8v_color namedColor(n8v_named_color name) const override {
    NSColor *color = systemColorFor(name);
    if (!color) return Backend::namedColor(name);
    __block NSColor *rgb = nil;
    NSAppearance *appearance = window_ ? window_.effectiveAppearance : NSApp.effectiveAppearance;
    [appearance performAsCurrentDrawingAppearance:^{
      rgb = [color colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    }];
    if (!rgb) return Backend::namedColor(name);
    return {(float)(rgb.redComponent * 255.0), (float)(rgb.greenComponent * 255.0), (float)(rgb.blueComponent * 255.0), 255.0f};
  }

  void wake() override {
    @autoreleasepool {
      NSEvent *event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                          location:NSZeroPoint
                                     modifierFlags:0
                                         timestamp:0
                                      windowNumber:0
                                           context:nil
                                           subtype:kWakeSubtype
                                             data1:0
                                             data2:0];
      [NSApp postEvent:event atStart:NO];
    }
  }

  void raiseWindow() override {
    if (!window_) return;
    if (window_.miniaturized) [window_ deminiaturize:nil];
    [window_ makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
  }

  bool windowFocused() const override { return window_ && window_.isKeyWindow && NSApp.isActive; }

  bool pointerDown() const override { return false; }
  Clay_Dimensions windowSize() const override {
    if (!rootView_) return {0, 0};
    return {(float)rootView_.bounds.size.width, (float)rootView_.bounds.size.height};
  }
  bool windowControlsInset(float &left, float &top) const override {
    if (!window_ || !(window_.styleMask & NSWindowStyleMaskFullSizeContentView) || (window_.styleMask & NSWindowStyleMaskFullScreen)) return false;
    NSButton *zoom = [window_ standardWindowButton:NSWindowZoomButton];
    if (!zoom || zoom.hidden || !window_.contentView) return false;
    const NSRect inWindow = [zoom convertRect:zoom.bounds toView:nil];
    const NSRect inContent = [window_.contentView convertRect:inWindow fromView:nil];
    left = (float)std::ceil(NSMaxX(inContent) + 8.0);
    top = (float)std::ceil(window_.contentView.isFlipped ? NSMaxY(inContent) : window_.contentView.bounds.size.height - NSMinY(inContent));
    return true;
  }
  Clay_Dimensions measureText(std::string_view, FontFamily, uint16_t, bool, bool) const override { return {0, 0}; }

  bool rendersFromClay() const override { return false; }
  bool rendersNativeChrome() const override { return true; }
  tree::TreeOps *treeOps() override { return this; }
  void present(Clay_RenderCommandArray) override {}
  void setCursor(CursorKind) override {}
  void beginFrame() override {}

  void commitFrame() override {
    const bool dark = prefersDark();
    if (dark != lastDark_) {
      lastDark_ = dark;
      for (PNode *pn : std::vector<PNode *>(live_.begin(), live_.end()))
        if (live_.count(pn)) apply(*native(*pn));
      layoutDirty_ = true;
    }
    if (!resync_.empty()) {
      const std::vector<PNode *> nodes(resync_.begin(), resync_.end());
      resync_.clear();
      for (PNode *pn : nodes)
        if (live_.count(pn)) syncValue(*native(*pn));
    }
    updateWindowChrome();
    if (layoutDirty_ && rootView_) {
      rootView_.needsLayout = YES;
      [rootView_ layoutSubtreeIfNeeded];
    }
    updateMedia();
    keepFocusInModal();
    refreshHover();
    resolvePendingScrolls();
    resolvePendingFocus();
    if (++frames_ == 30 && std::getenv("N8V_COCOA_DUMP")) dumpView(rootView_, 0);
    if (const char *path = std::getenv("N8V_COCOA_SNAPSHOT"); path && frames_ % 30 == 0) snapshot(path);
  }

  bool isHovered(std::string_view id) const override { return hovered_.count(std::string(id)) != 0; }

  bool visibleChildren(std::string_view containerId, float margin, const std::function<void(std::string_view, float, float)> &visit) const override {
    auto container = byId_.find(std::string(containerId));
    if (container == byId_.end() || !container->second->scroll) return false;
    const NativeNode &c = *container->second;
    const NSRect view = c.scroll.contentView.bounds;
    if (view.size.height <= 0) return false;
    for (const NativeNode *kid : c.kids) {
      if (kid->floating || !kid->outer || kid->outer.hidden) continue;
      const char *id = tree::idOf(kid->node->current.props);
      if (!hasText(id)) continue;
      const double top = kid->outer.frame.origin.y - view.origin.y;
      const double height = kid->outer.frame.size.height;
      if (top + height >= -margin && top <= view.size.height + margin) visit(id, (float)top, (float)height);
    }
    return true;
  }

  bool scrollState(std::string_view containerId, float &offsetX, float &offsetY, float &viewWidth, float &viewHeight) const override {
    auto container = byId_.find(std::string(containerId));
    if (container == byId_.end() || !container->second->scroll) return false;
    const NSRect view = container->second->scroll.contentView.bounds;
    offsetX = (float)view.origin.x;
    offsetY = (float)view.origin.y;
    viewWidth = (float)view.size.width;
    viewHeight = (float)view.size.height;
    return viewWidth > 0.0f && viewHeight > 0.0f;
  }

  void requestScroll(const NativeScrollRequest &request) override { pendingScrolls_.push_back(PendingScroll{request, std::chrono::steady_clock::now()}); }

  void requestFocus(std::string_view id) override { pendingFocus_.push_back(PendingFocus{std::string(id), 0}); }

  bool showMessageDialog(const MessageDialogRequest &request, MessageDialogDone done) override {
    if (!window_) return false;
    NSAlert *alert = [NSAlert new];
    alert.alertStyle = request.kind == N8V_MESSAGE_DIALOG_ERROR     ? NSAlertStyleCritical
                       : request.kind == N8V_MESSAGE_DIALOG_WARNING ? NSAlertStyleWarning
                                                                    : NSAlertStyleInformational;
    alert.messageText = request.title.empty() ? nsstr(request.message) : nsstr(request.title);
    if (!request.title.empty()) alert.informativeText = nsstr(request.message);
    for (const MessageDialogButton &b : request.buttons) {
      NSButton *button = [alert addButtonWithTitle:nsstr(b.label)];
      button.hasDestructiveAction = b.destructive;
    }
    const size_t count = request.buttons.size();
    [alert beginSheetModalForWindow:window_
                  completionHandler:^(NSModalResponse response) {
                    const long index = (long)response - (long)NSAlertFirstButtonReturn;
                    done(index >= 0 && (size_t)index < count ? (int)index : -1);
                  }];
    return true;
  }

  void shutdown() override {
    if (!window_) return;
    @autoreleasepool {
      if (clickMonitor_) [NSEvent removeMonitor:clickMonitor_];
      clickMonitor_ = nil;
      for (id observer : boundsObservers_) [NSNotificationCenter.defaultCenter removeObserver:observer];
      boundsObservers_.clear();
      for (PNode *pn : live_) stopMedia(*native(*pn));
      window_.delegate = nil;
      if (window_.visible) [window_ orderOut:nil];
      [window_ close];
      window_ = nil;
      rootView_ = nil;
    }
  }

  void create(PNode &node) override {
    auto *nn = new NativeNode;
    nn->node = &node;
    nn->keep = [NSMutableArray array];
    node.handle = nn;
    live_.insert(&node);
    build(*nn);
    apply(*nn);
    registerId(*nn);
    layoutDirty_ = true;
  }

  void update(PNode &node, const OwnedProps &, unsigned) override {
    NativeNode &nn = *native(node);
    apply(nn);
    registerId(nn);
    if (nn.kind() == Kind::Sidebar) {
      for (NativeNode *kid : nn.kids)
        if (kid->kind() == Kind::Page) apply(*kid);
    }
    if (isSidebarRow(nn.kind()) && nn.parentNode) reloadSidebar(*nn.parentNode);
    layoutDirty_ = true;
  }

  void insert(PNode &parent, PNode &child, size_t index) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    c.parentNode = &p;
    p.kids.insert(p.kids.begin() + (ptrdiff_t)index, &c);
    attach(p, c);
    if (&p == &root_) chromeDirty_ = true;
    layoutDirty_ = true;
  }

  void move(PNode &parent, PNode &child, size_t index) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    p.kids.erase(std::find(p.kids.begin(), p.kids.end(), &c));
    p.kids.insert(p.kids.begin() + (ptrdiff_t)index, &c);
    if (p.kind() == Kind::Sidebar && isSidebarRow(c.kind())) reloadSidebar(p);
    layoutDirty_ = true;
  }

  void remove(PNode &parent, PNode &child) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    p.kids.erase(std::find(p.kids.begin(), p.kids.end(), &c));
    detach(p, c);
    c.parentNode = nullptr;
    if (&p == &root_) chromeDirty_ = true;
    layoutDirty_ = true;
  }

  void destroy(PNode &node) override {
    NativeNode *nn = native(node);
    if (!nn) return;
    unregisterId(*nn);
    live_.erase(&node);
    resync_.erase(&node);
    stopMedia(*nn);
    if (nn->tracking && nn->trackedView) {
      trackedNodes_.erase((__bridge const void *)nn->trackedView);
      [nn->trackedView removeTrackingArea:nn->tracking];
    }
    hoverNodes_.erase(&node);
    if (nn->kind() == Kind::Page) [nn->content removeFromSuperview];
    else [nn->outer removeFromSuperview];
    if (nn->scroll) forgetScrollObserver(*nn);
    if (nn->bridge && nn->table) {
      nn->table.delegate = nil;
      nn->table.dataSource = nil;
    }
    if (chromeSidebar_ == &node) {
      chromeSidebar_ = nullptr;
      chromeDirty_ = true;
    }
    delete nn;
    node.handle = nullptr;
    layoutDirty_ = true;
  }

private:
  using Kind = NativeKind;

  NativeNode *native(PNode &node) const { return static_cast<NativeNode *>(node.handle); }
  NativeNode &nativeOrRoot(PNode &node) { return node.parent ? *native(node) : root_; }
  bool isLive(PNode *node) const { return node && live_.count(node); }

  template <typename Fn> void fromControl(PNode *node, Fn &&fn) {
    if (!isLive(node)) return;
    fn(*node);
    if (isLive(node)) resync_.insert(node);
    layoutDirty_ = true;
  }

  N8VTarget *target(NativeNode &nn, std::function<void(id)> fn) {
    N8VTarget *t = [N8VTarget new];
    t->fn = std::move(fn);
    [nn.keep addObject:t];
    return t;
  }

  void buildMenu();
  void build(NativeNode &nn);
  void buildEntry(NativeNode &nn, const n8v_entry_options &o);
  void buildSidebar(NativeNode &nn);
  void apply(NativeNode &nn);
  void syncValue(NativeNode &nn);
  void applyFlex(NativeNode &nn, const n8v_flex_options &o);
  void applyPanel(NativeNode &nn, const n8v_panel_options &o);
  void applyButton(NativeNode &nn, const n8v_button_options &o);
  void applyText(NativeNode &nn, const n8v_text_options &o);
  void applyEntry(NativeNode &nn, const n8v_entry_options &o);
  void applyImage(NativeNode &nn, const n8v_image_options &o);
  void applyDocument(NativeNode &nn, const n8v_document_options &o);
  void applyMedia(NativeNode &nn, const char *source, bool autoplay, bool loop, bool muted);
  void applySidebar(NativeNode &nn, const n8v_sidebar_options &o);
  void stopMedia(NativeNode &nn);
  void updateMedia();

  void attach(NativeNode &parent, NativeNode &child);
  void detach(NativeNode &parent, NativeNode &child);
  void setScrolled(NativeNode &nn, bool want, bool horizontal, bool vertical);
  void watchScroll(NativeNode &nn);
  void forgetScrollObserver(NativeNode &nn);

  void reloadSidebar(NativeNode &sidebar);
  void syncSidebarSelection(NativeNode &sidebar);
  NSView *sidebarRowView(NativeNode &sidebar, NSTableView *table, NSInteger row);
  CGFloat sidebarRowHeight(NativeNode &sidebar, NSInteger row);
  void onSidebarSelection(NativeNode &sidebar);

  void registerId(NativeNode &nn);
  void unregisterId(NativeNode &nn);
  void setHover(PNode *node, bool hovered);
  bool onLocalEvent(NSEvent *event);
  bool behindModal(NSView *view) const;
  void keepFocusInModal();
  void refreshHover();
  bool floatsAtRoot(NativeNode &parent, NativeNode &child) {
    const auto *o = propsOf<n8v_floating_options>(*child.node);
    return parent.kind() == Kind::Root || parent.kind() == Kind::Sidebar || !parent.content || (o && (o->keep_on_screen || o->scrim));
  }
  std::unordered_map<const void *, PNode *> trackedNodes_;
  std::unordered_set<PNode *> hoverNodes_;

  void layoutAll();
  NSSize measure(NativeNode &nn, CGFloat maxWidth);
  NSSize measureContent(NativeNode &nn, CGFloat maxWidth);
  NSSize measureChildren(NativeNode &nn, CGFloat maxWidth);
  NSSize measureLeaf(NativeNode &nn, CGFloat maxWidth);
  std::vector<NativeNode *> flowKids(NativeNode &nn);
  std::vector<Slot> planLine(const std::vector<NativeNode *> &kids, bool horizontal, CGFloat innerMain, CGFloat innerCross, CGFloat gap, bool arranging);
  void arrangeChildren(NativeNode &nn, NSRect bounds);
  void layoutNode(NativeNode &nn, NSRect frame);
  void layoutContainer(NativeNode &nn);
  void layoutSidebar(NativeNode &nn);
  void layoutSidebarPanel(NativeNode &nn);
  void layoutSidebarPages(NativeNode &nn);
  void pressHeaderButton(PNode *pn, int right);
  void toggleSidebar(PNode *pn);
  void setSplitItems(NativeNode &nn);
  void updateWindowChrome();
  void layoutFloating();
  void orderRootSubviews();
  void raiseFloating(NativeNode &parent, NativeNode &kid);
  CGFloat multilineHeight(NativeNode &nn);

  void snapshot(const char *path) {
    NSView *view = window_.contentView;
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
    if (!rep) return;
    NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext = context;
    [window_.effectiveAppearance performAsCurrentDrawingAppearance:^{
      [NSColor.windowBackgroundColor setFill];
      NSRectFill(view.bounds);
    }];
    [NSGraphicsContext restoreGraphicsState];
    [view displayRectIgnoringOpacity:view.bounds inContext:context];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:nsstr(path) atomically:YES];
  }

  void resolvePendingScrolls();
  void resolvePendingFocus();
  static void scrollTo(NSScrollView *scroll, NSPoint point) {
    NSClipView *clip = scroll.contentView;
    const NSSize doc = scroll.documentView.frame.size;
    point.x = std::clamp<CGFloat>(point.x, 0, std::max<CGFloat>(0, doc.width - clip.bounds.size.width));
    point.y = std::clamp<CGFloat>(point.y, 0, std::max<CGFloat>(0, doc.height - clip.bounds.size.height));
    [clip scrollToPoint:point];
    [scroll reflectScrolledClipView:clip];
  }

  static void dumpView(NSView *view, int depth) {
    const NSRect f = view.frame;
    std::fprintf(
      stderr,
      "%*s%s @%.0f,%.0f %.0fx%.0f%s\n",
      depth * 2,
      "",
      NSStringFromClass(view.class).UTF8String,
      f.origin.x,
      f.origin.y,
      f.size.width,
      f.size.height,
      view.hidden ? " (hidden)" : ""
    );
    for (NSView *child in view.subviews) dumpView(child, depth + 1);
  }

  N8VAppDelegate *delegate_ = nil;
  NSWindow *window_ = nil;
  N8VBoxView *rootView_ = nil;
  id clickMonitor_ = nil;
  NativeNode root_;
  bool closed_ = false;
  bool layoutDirty_ = true;
  bool inLayout_ = false;
  bool lastDark_ = false;
  bool videoPlaying_ = false;
  bool suppressSelection_ = false;
  bool chromeDirty_ = true;
  PNode *chromeSidebar_ = nullptr;
  int settleFrames_ = 0;
  int frames_ = 0;

  std::unordered_set<PNode *> live_;
  std::unordered_set<PNode *> resync_;
  std::unordered_map<std::string, NativeNode *> byId_;
  std::unordered_set<std::string> hovered_;
  std::unordered_map<NativeNode *, id> scrollObservers_;
  std::vector<id> boundsObservers_;
  struct PendingFocus {
    std::string id;
    int framesWaited;
  };
  std::vector<PendingFocus> pendingFocus_;
  std::vector<PendingScroll> pendingScrolls_;

  struct MeasureKey {
    NativeNode *nn;
    long width;
    bool operator==(const MeasureKey &other) const { return nn == other.nn && width == other.width; }
  };
  struct MeasureKeyHash {
    size_t operator()(const MeasureKey &k) const { return std::hash<void *>()(k.nn) ^ (std::hash<long>()(k.width) << 1); }
  };
  std::unordered_map<MeasureKey, NSSize, MeasureKeyHash> measureCache_;
};

void CocoaTreeBackend::buildMenu() {
  NSString *appName = NSProcessInfo.processInfo.processName;
  NSMenu *bar = [NSMenu new];

  NSMenuItem *appItem = [NSMenuItem new];
  NSMenu *appMenu = [NSMenu new];
  [appMenu addItemWithTitle:[@"Hide " stringByAppendingString:appName] action:@selector(hide:) keyEquivalent:@"h"];
  NSMenuItem *hideOthers = [appMenu addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
  hideOthers.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
  [appMenu addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
  [appMenu addItem:NSMenuItem.separatorItem];
  [appMenu addItemWithTitle:[@"Quit " stringByAppendingString:appName] action:@selector(terminate:) keyEquivalent:@"q"];
  appItem.submenu = appMenu;
  [bar addItem:appItem];

  NSMenuItem *editItem = [NSMenuItem new];
  NSMenu *editMenu = [[NSMenu alloc] initWithTitle:@"Edit"];
  [editMenu addItemWithTitle:@"Undo" action:NSSelectorFromString(@"undo:") keyEquivalent:@"z"];
  NSMenuItem *redo = [editMenu addItemWithTitle:@"Redo" action:NSSelectorFromString(@"redo:") keyEquivalent:@"z"];
  redo.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
  [editMenu addItem:NSMenuItem.separatorItem];
  [editMenu addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
  [editMenu addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
  [editMenu addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
  [editMenu addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
  editItem.submenu = editMenu;
  [bar addItem:editItem];

  NSMenuItem *viewItem = [NSMenuItem new];
  NSMenu *viewMenu = [[NSMenu alloc] initWithTitle:@"View"];
  NSMenuItem *fullScreen = [viewMenu addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
  fullScreen.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
  viewItem.submenu = viewMenu;
  [bar addItem:viewItem];

  NSMenuItem *windowItem = [NSMenuItem new];
  NSMenu *windowMenu = [[NSMenu alloc] initWithTitle:@"Window"];
  [windowMenu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
  [windowMenu addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
  [windowMenu addItem:NSMenuItem.separatorItem];
  [windowMenu addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
  windowItem.submenu = windowMenu;
  [bar addItem:windowItem];
  NSApp.windowsMenu = windowMenu;

  NSApp.mainMenu = bar;
}

bool CocoaTreeBackend::behindModal(NSView *view) const {
  if (!rootView_ || !view) return false;
  NSArray<NSView *> *layers = rootView_.subviews;
  for (NSInteger i = (NSInteger)layers.count - 1; i >= 0; --i) {
    NSView *layer = layers[(NSUInteger)i];
    if (view == layer || [view isDescendantOf:layer]) return false;
    if (!layer.hidden && [layer isKindOfClass:N8VBoxView.class] && static_cast<N8VBoxView *>(layer)->blocksEvents) return true;
  }
  return false;
}

void CocoaTreeBackend::keepFocusInModal() {
  if (!window_) return;
  NSResponder *first = window_.firstResponder;
  if ([first isKindOfClass:NSView.class] && behindModal(static_cast<NSView *>(first))) [window_ makeFirstResponder:nil];
}

bool CocoaTreeBackend::onLocalEvent(NSEvent *event) {
  if (event.window != window_) return true;
  if (event.type == NSEventTypeMouseMoved || event.type == NSEventTypeScrollWheel) {
    refreshHover();
    return true;
  }
  const bool escape = event.type == NSEventTypeKeyDown && event.keyCode == 53;
  if (event.type == NSEventTypeKeyDown && !escape) {
    keepFocusInModal();
    NSResponder *first = window_.firstResponder;
    const bool modalOpen = behindModal(window_.contentView.superview) && !(event.modifierFlags & NSEventModifierFlagCommand);
    return !modalOpen || ([first isKindOfClass:NSView.class] && !behindModal(static_cast<NSView *>(first)) && first != window_.contentView.superview);
  }
  NSView *under = escape ? nil : [rootView_ hitTest:[rootView_ convertPoint:event.locationInWindow fromView:nil]];
  if (event.type == NSEventTypeLeftMouseDown || event.type == NSEventTypeRightMouseDown) {
    bool onText = false;
    for (NSView *view = under; view && !onText; view = view.superview) onText = [view isKindOfClass:N8VTextView.class];
    if (!onText) [N8VTextView clearSelectionsExcept:nil];
  }
  std::vector<PNode *> dismissed;
  for (PNode *pn : live_) {
    const auto *o = propsOf<n8v_floating_options>(*pn);
    if (!o || !o->on_dismiss) continue;
    NativeNode &nn = *native(*pn);
    if (!nn.outer || nn.outer.hidden) continue;
    if (!escape) {
      auto inside = [&](NSView *v) { return v && under && (under == v || [under isDescendantOf:v]); };
      NativeNode *host = nn.parentNode;
      NSView *hostView = host && host->kind() != Kind::Root ? host->outer : nil;
      if (inside(nn.outer) || inside(hostView)) continue;
    }
    dismissed.push_back(pn);
  }
  for (PNode *pn : dismissed)
    if (live_.count(pn)) dispatch::dismiss(*pn);
  if (!dismissed.empty()) settleFrames_ = kSettleFrames;
  return true;
}

void CocoaTreeBackend::attach(NativeNode &parent, NativeNode &child) {
  if (parent.kind() == Kind::Sidebar) {
    if (child.kind() == Kind::Page) [parent.contentArea addSubview:child.content];
    if (isSidebarRow(child.kind())) reloadSidebar(parent);
    return;
  }
  if (child.floating) {
    [(floatsAtRoot(parent, child) ? rootView_ : parent.content) addSubview:child.outer];
    return;
  }
  NSView *into = parent.kind() == Kind::Root ? rootView_ : parent.content;
  if (child.outer.superview != into) [into addSubview:child.outer];
}

void CocoaTreeBackend::detach(NativeNode &parent, NativeNode &child) {
  if (parent.kind() == Kind::Sidebar) {
    if (child.kind() == Kind::Page) [child.content removeFromSuperview];
    if (isSidebarRow(child.kind())) reloadSidebar(parent);
    return;
  }
  [child.outer removeFromSuperview];
}

void CocoaTreeBackend::setScrolled(NativeNode &nn, bool want, bool horizontal, bool vertical) {
  auto replaceOuter = [&](NSView *replacement) {
    NSView *old = nn.outer;
    if (old.superview) [old.superview replaceSubview:old with:replacement];
    nn.outer = replacement;
  };
  if (want && !nn.scroll) {
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:nn.content.frame];
    scroll.drawsBackground = NO;
    scroll.borderType = NSNoBorder;
    scroll.autohidesScrollers = YES;
    replaceOuter(scroll);
    scroll.documentView = nn.content;
    nn.scroll = scroll;
    watchScroll(nn);
  } else if (!want && nn.scroll) {
    forgetScrollObserver(nn);
    NSScrollView *scroll = nn.scroll;
    scroll.documentView = nil;
    nn.scroll = nil;
    nn.content.frame = scroll.frame;
    replaceOuter(nn.content);
  }
  if (nn.scroll) {
    nn.scroll.hasHorizontalScroller = horizontal;
    nn.scroll.hasVerticalScroller = vertical;
    nn.scroll.horizontalScrollElasticity = horizontal ? NSScrollElasticityAutomatic : NSScrollElasticityNone;
    nn.scroll.verticalScrollElasticity = vertical ? NSScrollElasticityAutomatic : NSScrollElasticityNone;
  }
}

void CocoaTreeBackend::watchScroll(NativeNode &nn) {
  NSClipView *clip = nn.scroll.contentView;
  clip.postsBoundsChangedNotifications = YES;
  NativeNode *self = &nn;
  id observer = [NSNotificationCenter.defaultCenter addObserverForName:NSViewBoundsDidChangeNotification
                                                                object:clip
                                                                 queue:nil
                                                            usingBlock:^(NSNotification *) {
                                                              if (self->stickyBottom && self->scroll && !inLayout_) {
                                                                const NSRect view = self->scroll.contentView.bounds;
                                                                self->stickyAtBottom = NSMaxY(view) >= self->content.frame.size.height - kStickyBottomEpsilon;
                                                              }
                                                              if (!inLayout_) layoutFloating();
                                                            }];
  scrollObservers_[&nn] = observer;
}

void CocoaTreeBackend::forgetScrollObserver(NativeNode &nn) {
  auto it = scrollObservers_.find(&nn);
  if (it == scrollObservers_.end()) return;
  [NSNotificationCenter.defaultCenter removeObserver:it->second];
  scrollObservers_.erase(it);
}

void CocoaTreeBackend::unregisterId(NativeNode &nn) {
  if (nn.registeredId.empty()) return;
  auto it = byId_.find(nn.registeredId);
  if (it != byId_.end() && it->second == &nn) byId_.erase(it);
  hovered_.erase(nn.registeredId);
  nn.registeredId.clear();
}

void CocoaTreeBackend::registerId(NativeNode &nn) {
  const char *id = tree::idOf(nn.node->current.props);
  const std::string wanted = id ? id : "";
  if (wanted != nn.registeredId) {
    unregisterId(nn);
    nn.registeredId = wanted;
    if (!wanted.empty()) byId_[wanted] = &nn;
  }
  const auto *flex = propsOf<n8v_flex_options>(*nn.node);
  NSView *view = nn.kind() == Kind::Page ? nil : nn.outer;
  const bool want = view && (!wanted.empty() || (flex && flex->on_hover));
  if (nn.tracking && (!want || nn.trackedView != view)) {
    trackedNodes_.erase((__bridge const void *)nn.trackedView);
    [nn.trackedView removeTrackingArea:nn.tracking];
    nn.tracking = nil;
    nn.trackedView = nil;
  }
  if (want && !nn.tracking) {
    if (!nn.hoverOwner) {
      nn.hoverOwner = [N8VHoverOwner new];
      PNode *node = nn.node;
      nn.hoverOwner->fn = [this](bool) { refreshHover(); };
    }
    nn.tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                               options:NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                                 owner:nn.hoverOwner
                                              userInfo:nil];
    [view addTrackingArea:nn.tracking];
    nn.trackedView = view;
    trackedNodes_[(__bridge const void *)view] = nn.node;
  }
}

void CocoaTreeBackend::refreshHover() {
  std::unordered_set<PNode *> now;
  if (window_ && window_.isKeyWindow) {
    const NSPoint point = window_.mouseLocationOutsideOfEventStream;
    NSView *frame = window_.contentView.superview;
    NSView *hit = NSPointInRect(point, window_.contentView.frame) ? [frame hitTest:point] : nil;
    for (NSView *view = hit; view; view = view.superview) {
      auto found = trackedNodes_.find((__bridge const void *)view);
      if (found != trackedNodes_.end() && isLive(found->second)) now.insert(found->second);
    }
  }
  if (now == hoverNodes_) return;
  const std::unordered_set<PNode *> before = std::move(hoverNodes_);
  hoverNodes_ = now;
  for (PNode *pn : before)
    if (!now.count(pn)) setHover(pn, false);
  for (PNode *pn : now)
    if (!before.count(pn)) setHover(pn, true);
}

void CocoaTreeBackend::setHover(PNode *node, bool hovered) {
  if (!isLive(node)) return;
  NativeNode &nn = *native(*node);
  if (!nn.registeredId.empty()) {
    if (hovered) hovered_.insert(nn.registeredId);
    else hovered_.erase(nn.registeredId);
  }
  dispatch::hover(*node, hovered);
  settleFrames_ = kSettleFrames;
}

void CocoaTreeBackend::build(NativeNode &nn) {
  PNode *pn = nn.node;
  switch (nn.kind()) {
  case Kind::Flex:
  case Kind::Floating:
  case Kind::Panel: {
    nn.content = [[N8VBoxView alloc] initWithFrame:NSZeroRect];
    nn.outer = nn.content;
    nn.floating = nn.kind() == Kind::Floating;
    break;
  }
  case Kind::Page: {
    nn.content = [[N8VBoxView alloc] initWithFrame:NSZeroRect];
    nn.content.hidden = YES;
    break;
  }
  case Kind::Text: {
    N8VLabel *label = [N8VLabel wrappingLabelWithString:@""];
    label.selectable = NO;
    label.lineBreakMode = NSLineBreakByWordWrapping;
    label->onClick = [this, pn] { fromControl(pn, [](PNode &node) { dispatch::activate(node); }); };
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Button: {
    NSButton *button = [NSButton buttonWithTitle:@"" target:nil action:@selector(fire:)];
    button.target = target(nn, [this, pn](id) { fromControl(pn, [](PNode &node) { dispatch::activate(node); }); });
    nn.outer = nn.widget = button;
    break;
  }
  case Kind::Checkbox: {
    NSButton *box = [NSButton checkboxWithTitle:@"" target:nil action:@selector(fire:)];
    box.target = target(nn, [this, pn](id sender) {
      const bool on = [(NSButton *)sender state] == NSControlStateValueOn;
      fromControl(pn, [on](PNode &node) { dispatch::setChecked(node, on); });
    });
    nn.outer = nn.widget = box;
    break;
  }
  case Kind::Radio: {
    NSButton *radio = [NSButton radioButtonWithTitle:@"" target:nil action:@selector(fire:)];
    radio.target = target(nn, [this, pn](id) { fromControl(pn, [](PNode &node) { dispatch::select(node, 0); }); });
    nn.outer = nn.widget = radio;
    break;
  }
  case Kind::Toggle: {
    N8VBoxView *row = [[N8VBoxView alloc] initWithFrame:NSZeroRect];
    NSSwitch *toggle = [[NSSwitch alloc] initWithFrame:NSZeroRect];
    toggle.action = @selector(fire:);
    toggle.target = target(nn, [this, pn](id sender) {
      const bool on = [(NSSwitch *)sender state] == NSControlStateValueOn;
      fromControl(pn, [on](PNode &node) { dispatch::setChecked(node, on); });
    });
    nn.label = [NSTextField labelWithString:@""];
    [row addSubview:toggle];
    [row addSubview:nn.label];
    nn.outer = row;
    nn.widget = toggle;
    break;
  }
  case Kind::Entry: {
    const auto *o = propsOf<n8v_entry_options>(*pn);
    buildEntry(nn, o ? *o : n8v_entry_options{});
    break;
  }
  case Kind::Dropdown: {
    NSPopUpButton *popup = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    popup.action = @selector(fire:);
    popup.target = target(nn, [this, pn](id sender) {
      if (!isLive(pn)) return;
      const NSInteger index = [(NSPopUpButton *)sender indexOfSelectedItem] - (native(*pn)->placeholderItem ? 1 : 0);
      if (index >= 0) fromControl(pn, [index](PNode &node) { dispatch::select(node, (int)index); });
    });
    nn.outer = nn.widget = popup;
    break;
  }
  case Kind::Tabs: {
    NSSegmentedControl *tabs = [NSSegmentedControl segmentedControlWithLabels:@[] trackingMode:NSSegmentSwitchTrackingSelectOne target:nil action:@selector(fire:)];
    tabs.target = target(nn, [this, pn](id sender) {
      const NSInteger index = [(NSSegmentedControl *)sender selectedSegment];
      if (index >= 0) fromControl(pn, [index](PNode &node) { dispatch::select(node, (int)index); });
    });
    nn.outer = nn.widget = tabs;
    break;
  }
  case Kind::Slider: {
    NSSlider *slider = [NSSlider sliderWithValue:0 minValue:0 maxValue:1 target:nil action:@selector(fire:)];
    slider.continuous = YES;
    slider.target = target(nn, [this, pn](id sender) {
      const float value = (float)[(NSSlider *)sender doubleValue];
      fromControl(pn, [value](PNode &node) { dispatch::setSlider(node, value); });
    });
    nn.outer = nn.widget = slider;
    break;
  }
  case Kind::Image: {
    N8VImageView *image = [[N8VImageView alloc] initWithFrame:NSZeroRect];
    image.editable = NO;
    image.imageScaling = NSImageScaleAxesIndependently;
    image->onClickAt = [this, pn](float x, float y) { fromControl(pn, [x, y](PNode &node) { dispatch::activateAt(node, x, y); }); };
    image->onDrag = [this, pn](float dx, float dy) { fromControl(pn, [dx, dy](PNode &node) { dispatch::drag(node, dx, dy); }); };
    image->onZoom = [this, pn](float factor, float x, float y) { fromControl(pn, [factor, x, y](PNode &node) { dispatch::zoom(node, factor, x, y); }); };
    nn.outer = nn.widget = image;
    break;
  }
  case Kind::Icon: {
    NSImageView *image = [NSImageView imageViewWithImage:[NSImage new]];
    image.imageScaling = NSImageScaleProportionallyUpOrDown;
    nn.outer = nn.widget = image;
    break;
  }
  case Kind::Divider: {
    nn.outer = nn.widget = [[N8VRuleView alloc] initWithFrame:NSZeroRect];
    break;
  }
  case Kind::Video:
  case Kind::Audio: {
    AVPlayerView *view = [[AVPlayerView alloc] initWithFrame:NSZeroRect];
    view.controlsStyle = nn.kind() == Kind::Audio ? AVPlayerViewControlsStyleInline : AVPlayerViewControlsStyleNone;
    view.videoGravity = AVLayerVideoGravityResizeAspect;
    view.wantsLayer = YES;
    nn.outer = nn.widget = view;
    break;
  }
  case Kind::Document: {
    NSTextStorage *storage = [NSTextStorage new];
    NSLayoutManager *layout = [NSLayoutManager new];
    NSTextContainer *container = [[NSTextContainer alloc] initWithSize:NSMakeSize(kUnbounded, kUnbounded)];
    container.lineFragmentPadding = 2;
    [layout addTextContainer:container];
    [storage addLayoutManager:layout];
    N8VTextView *text = [[N8VTextView alloc] initWithFrame:NSZeroRect textContainer:container];
    text.editable = NO;
    text.selectable = YES;
    text.drawsBackground = NO;
    text.textContainerInset = NSZeroSize;
    text.verticallyResizable = NO;
    text.horizontallyResizable = NO;
    N8VTextDelegate *delegate = [N8VTextDelegate new];
    [nn.keep addObject:delegate];
    text.delegate = delegate;
    nn.textView = text;
    nn.outer = nn.widget = text;
    break;
  }
  case Kind::Sidebar:
    buildSidebar(nn);
    break;
  case Kind::SidebarSection:
  case Kind::SidebarDivider:
  case Kind::Root:
    break;
  }
}

void CocoaTreeBackend::buildEntry(NativeNode &nn, const n8v_entry_options &o) {
  PNode *pn = nn.node;
  if (o.multiline) {
    N8VBoxView *frame = [[N8VBoxView alloc] initWithFrame:NSZeroRect];
    frame.cornerRadius = 6;
    frame.fillColor = NSColor.textBackgroundColor;
    frame.borderColor = NSColor.separatorColor;

    NSTextStorage *storage = [NSTextStorage new];
    NSLayoutManager *layout = [NSLayoutManager new];
    NSTextContainer *container = [[NSTextContainer alloc] initWithSize:NSMakeSize(kUnbounded, kUnbounded)];
    container.widthTracksTextView = YES;
    [layout addTextContainer:container];
    [storage addLayoutManager:layout];
    N8VTextView *text = [[N8VTextView alloc] initWithFrame:NSZeroRect textContainer:container];
    text.richText = NO;
    text.allowsUndo = YES;
    text.drawsBackground = NO;
    text.font = [NSFont systemFontOfSize:NSFont.systemFontSize];
    text.textContainerInset = NSMakeSize(kMultilineInset, kMultilineInset);
    text.verticallyResizable = YES;
    text.horizontallyResizable = NO;
    text.autoresizingMask = NSViewWidthSizable;
    text.automaticQuoteSubstitutionEnabled = NO;
    text.automaticDashSubstitutionEnabled = NO;

    N8VTextDelegate *delegate = [N8VTextDelegate new];
    delegate->onChange = [this, pn] {
      if (!isLive(pn)) return;
      const std::string value = utf8(native(*pn)->textView.string);
      fromControl(pn, [&value](PNode &node) { dispatch::setText(node, value); });
    };
    [nn.keep addObject:delegate];
    text.delegate = delegate;
    text->onKeyDown = [this, pn](NSEvent *event) -> bool {
      if (!isLive(pn)) return false;
      const NSEventModifierFlags flags = event.modifierFlags;
      const unsigned mods = ((flags & NSEventModifierFlagShift) ? N8V_MOD_SHIFT : 0u) |
                            ((flags & (NSEventModifierFlagControl | NSEventModifierFlagCommand)) ? N8V_MOD_CTRL : 0u) |
                            ((flags & NSEventModifierFlagOption) ? N8V_MOD_ALT : 0u);
      int key = -1;
      if (event.keyCode == 126) key = N8V_KEY_UP;
      else if (event.keyCode == 125) key = N8V_KEY_DOWN;
      else if (event.keyCode == 53) key = N8V_KEY_ESCAPE;
      if (key >= 0 && dispatch::key(*pn, (n8v_key)key, mods)) return true;
      if (event.keyCode == 36 || event.keyCode == 76) {
        const auto *opts = propsOf<n8v_entry_options>(*pn);
        if (opts && enterSubmits(opts->submit_mode, mods & N8V_MOD_CTRL, mods & N8V_MOD_SHIFT)) {
          fromControl(pn, [](PNode &node) { dispatch::submit(node); });
          return true;
        }
      }
      return false;
    };
    text->onPaste = [this, pn]() -> bool {
      const auto *opts = isLive(pn) ? propsOf<n8v_entry_options>(*pn) : nullptr;
      if (!opts || !opts->on_paste_files) return false;
      NSPasteboard *board = NSPasteboard.generalPasteboard;
      std::vector<std::string> paths;
      NSArray<NSURL *> *urls = [board readObjectsForClasses:@[ NSURL.class ] options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
      for (NSURL *url in urls)
        if (url.fileURL && url.path) paths.push_back(utf8(url.path));
      if (paths.empty() && ![board availableTypeFromArray:@[ NSPasteboardTypeString ]]) {
        NSData *png = [board dataForType:NSPasteboardTypePNG];
        if (!png) {
          NSData *tiff = [board dataForType:NSPasteboardTypeTIFF];
          NSBitmapImageRep *rep = tiff ? [NSBitmapImageRep imageRepWithData:tiff] : nil;
          png = rep ? [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] : nil;
        }
        if (png) {
          const std::string path = newPastedImagePath("png");
          if ([png writeToFile:nsstr(path) atomically:YES]) paths.push_back(path);
        }
      }
      if (paths.empty()) return false;
      fromControl(pn, [&paths](PNode &node) { dispatch::pasteFiles(node, paths); });
      return true;
    };

    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
    scroll.drawsBackground = NO;
    scroll.borderType = NSNoBorder;
    scroll.hasVerticalScroller = YES;
    scroll.autohidesScrollers = YES;
    scroll.documentView = text;
    [frame addSubview:scroll];

    nn.textView = text;
    nn.textScroll = scroll;
    nn.outer = frame;
    nn.widget = text;
    return;
  }

  N8VBoxView *host = [[N8VBoxView alloc] initWithFrame:NSZeroRect];
  N8VFieldDelegate *delegate = [N8VFieldDelegate new];
  delegate->onChange = [this, pn](NSString *value) {
    const std::string text = utf8(value);
    fromControl(pn, [&text](PNode &node) { dispatch::setText(node, text); });
  };
  delegate->onCommand = [this, pn](SEL command) -> bool {
    if (!isLive(pn)) return false;
    const NSEventModifierFlags flags = NSApp.currentEvent.modifierFlags;
    const unsigned mods = ((flags & NSEventModifierFlagShift) ? N8V_MOD_SHIFT : 0u) |
                          ((flags & (NSEventModifierFlagControl | NSEventModifierFlagCommand)) ? N8V_MOD_CTRL : 0u) | ((flags & NSEventModifierFlagOption) ? N8V_MOD_ALT : 0u);
    if (command == @selector(insertNewline:)) {
      fromControl(pn, [](PNode &node) { dispatch::submit(node); });
      return true;
    }
    if (command == @selector(moveUp:)) return dispatch::key(*pn, N8V_KEY_UP, mods);
    if (command == @selector(moveDown:)) return dispatch::key(*pn, N8V_KEY_DOWN, mods);
    if (command == @selector(cancelOperation:)) return dispatch::key(*pn, N8V_KEY_ESCAPE, mods);
    return false;
  };
  [nn.keep addObject:delegate];
  nn.outer = host;
  nn.secure = !o.password;
}

void CocoaTreeBackend::buildSidebar(NativeNode &nn) {
  PNode *pn = nn.node;
  NativeNode *self = &nn;

  nn.sidebarPanel = [[N8VBoxView alloc] initWithFrame:NSMakeRect(0, 0, kSidebarDefaultWidth, 400)];
  nn.sidebarPanel->onLayout = [this, self] { layoutSidebarPanel(*self); };
  for (int right = 0; right < 2; ++right) {
    NSButton *button = [NSButton buttonWithImage:[NSImage new] target:nil action:@selector(fire:)];
    button.bezelStyle = NSBezelStyleAccessoryBarAction;
    button.showsBorderOnlyWhileMouseInside = YES;
    button.imagePosition = NSImageOnly;
    button.target = target(nn, [this, pn, right](id) { pressHeaderButton(pn, right); });
    button.hidden = YES;
    [nn.sidebarPanel addSubview:button];
    nn.headerButtons[right] = button;
  }

  NSTableView *table = [[NSTableView alloc] initWithFrame:NSZeroRect];
  table.style = NSTableViewStyleSourceList;
  table.headerView = nil;
  table.backgroundColor = NSColor.clearColor;
  table.allowsEmptySelection = YES;
  table.allowsMultipleSelection = NO;
  table.columnAutoresizingStyle = NSTableViewFirstColumnOnlyAutoresizingStyle;
  table.focusRingType = NSFocusRingTypeNone;
  NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:@"page"];
  column.resizingMask = NSTableColumnAutoresizingMask;
  [table addTableColumn:column];

  N8VTableBridge *bridge = [N8VTableBridge new];
  bridge->rowCount = [self] { return (NSInteger)self->rows.size(); };
  bridge->viewForRow = [this, self](NSTableView *t, NSInteger row) { return sidebarRowView(*self, t, row); };
  bridge->heightOfRow = [this, self](NSInteger row) { return sidebarRowHeight(*self, row); };
  bridge->rowViewForRow = [self](NSInteger row) -> NSTableRowView * {
    N8VSidebarRowView *view = [N8VSidebarRowView new];
    NativeNode *kid = row >= 0 && (size_t)row < self->rows.size() ? self->rows[(size_t)row] : nullptr;
    view->rail = self->shownCollapsed;
    view->clickable = kid && kid->kind() == Kind::Page;
    return view;
  };
  bridge->isGroupRow = [self](NSInteger row) {
    if (row < 0 || (size_t)row >= self->rows.size()) return false;
    NativeNode *kid = self->rows[(size_t)row];
    return !kid || kid->kind() == Kind::SidebarSection;
  };
  bridge->shouldSelectRow = [this, self](NSInteger row) -> bool {
    if (row < 0 || (size_t)row >= self->rows.size()) return false;
    NativeNode *kid = self->rows[(size_t)row];
    if (!kid || kid->kind() != Kind::Page) return false;
    if (isActionPage(*kid)) {
      if (!suppressSelection_) fromControl(kid->node, [](PNode &node) { dispatch::selectPage(node); });
      return false;
    }
    return true;
  };
  bridge->selectionChanged = [this, self] {
    if (!suppressSelection_) onSidebarSelection(*self);
  };
  table.dataSource = bridge;
  table.delegate = bridge;
  nn.bridge = bridge;
  nn.table = table;

  nn.tableScroll = [[NSScrollView alloc] initWithFrame:NSZeroRect];
  nn.tableScroll.drawsBackground = NO;
  nn.tableScroll.borderType = NSNoBorder;
  nn.tableScroll.hasVerticalScroller = YES;
  nn.tableScroll.autohidesScrollers = YES;
  nn.tableScroll.automaticallyAdjustsContentInsets = NO;
  nn.tableScroll.documentView = table;
  [nn.sidebarPanel addSubview:nn.tableScroll];

  nn.contentArea = [[N8VBoxView alloc] initWithFrame:NSMakeRect(0, 0, 400, 400)];
  nn.contentArea->onLayout = [this, self] { layoutSidebarPages(*self); };

  nn.split = [NSSplitViewController new];
  nn.split.splitView.vertical = YES;
  nn.collapseButton = [NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"sidebar.left" accessibilityDescription:@"Toggle Sidebar"]
                                         target:nil
                                         action:@selector(fire:)];
  nn.collapseButton.bezelStyle = NSBezelStyleAccessoryBarAction;
  nn.collapseButton.showsBorderOnlyWhileMouseInside = YES;
  nn.collapseButton.imagePosition = NSImageOnly;
  nn.collapseButton.target = target(nn, [this, pn](id) { toggleSidebar(pn); });
  nn.collapseButton.hidden = YES;
  [nn.sidebarPanel addSubview:nn.collapseButton];

  nn.titleLabel = [NSTextField labelWithString:@""];
  nn.titleLabel.font = [NSFont systemFontOfSize:NSFont.systemFontSize weight:NSFontWeightSemibold];
  nn.titleLabel.lineBreakMode = NSLineBreakByTruncatingTail;
  [nn.sidebarPanel addSubview:nn.titleLabel];

  setSplitItems(nn);
  nn.outer = nn.split.view;
}

void CocoaTreeBackend::setSplitItems(NativeNode &nn) {
  const CGFloat width = nn.sidebarItem ? nn.sidebarPanel.frame.size.width : 0;
  for (NSSplitViewItem *item in [nn.split.splitViewItems copy]) [nn.split removeSplitViewItem:item];

  NSViewController *sidebarController = [NSViewController new];
  sidebarController.view = nn.sidebarPanel;
  NSViewController *contentController = [NSViewController new];
  contentController.view = nn.contentArea;
  nn.sidebarItem = nn.windowLevel ? [NSSplitViewItem sidebarWithViewController:sidebarController] : [NSSplitViewItem contentListWithViewController:sidebarController];
  nn.sidebarItem.minimumThickness = kSidebarMinWidth;
  nn.sidebarItem.maximumThickness = kSidebarMaxWidth;
  nn.sidebarItem.canCollapse = NO;
  NSSplitViewItem *contentItem = [NSSplitViewItem splitViewItemWithViewController:contentController];
  for (NSSplitViewItem *item in @[ nn.sidebarItem, contentItem ])
    if ([item respondsToSelector:NSSelectorFromString(@"setAutomaticallyAdjustsSafeAreaInsets:")])
      [item setValue:@(nn.windowLevel) forKey:@"automaticallyAdjustsSafeAreaInsets"];
  nn.split.splitView.dividerStyle = NSSplitViewDividerStyleThin;
  [nn.split addSplitViewItem:nn.sidebarItem];
  [nn.split addSplitViewItem:contentItem];
  if (width > kCollapsedSidebarWidth && !nn.shownCollapsed) nn.expandedWidth = width;
  nn.appliedWidth = -1;
  if (const auto *o = propsOf<n8v_sidebar_options>(*nn.node)) applySidebar(nn, *o);
}

void CocoaTreeBackend::pressHeaderButton(PNode *pn, int right) {
  if (!isLive(pn)) return;
  const auto *o = propsOf<n8v_sidebar_options>(*pn);
  if (!o) return;
  const n8v_sidebar_button &b = right ? o->right_button : o->left_button;
  if (b.on_click) b.on_click(b.on_click_userdata);
  settleFrames_ = kSettleFrames;
}

void CocoaTreeBackend::toggleSidebar(PNode *pn) {
  if (!isLive(pn)) return;
  const auto *o = propsOf<n8v_sidebar_options>(*pn);
  if (!o || !o->collapsed) return;
  *o->collapsed = !*o->collapsed;
  if (o->on_collapse) o->on_collapse(*o->collapsed, o->on_collapse_userdata);
  if (!isLive(pn)) return;
  applySidebar(*native(*pn), *o);
  settleFrames_ = kSettleFrames;
}

void CocoaTreeBackend::apply(NativeNode &nn) {
  PNode &pn = *nn.node;
  const std::string &label = pn.current.label;
  std::visit(
    Overloaded{
      [&](const std::monostate &) {},
      [&](const n8v_flex_options &o) { applyFlex(nn, o); },
      [&](const n8v_panel_options &o) { applyPanel(nn, o); },
      [&](const n8v_floating_options &o) {
        nn.content->blocksEvents = o.scrim;
        nn.content->shieldsCursor = o.opaque && !o.scrim;
        [nn.content.window invalidateCursorRectsForView:nn.content];
        if (o.scrim) {
          nn.content.fillColor = [NSColor colorWithWhite:0 alpha:0.45];
          nn.content.borderColor = nil;
          nn.content.cornerRadius = 0;
        } else if (o.opaque) {
          nn.content.fillColor = NSColor.windowBackgroundColor;
          nn.content.borderColor = NSColor.separatorColor;
          nn.content.cornerRadius = 8;
          nn.content.wantsLayer = YES;
          nn.content.layer.shadowOpacity = 0.2f;
          nn.content.layer.shadowRadius = 8;
          nn.content.layer.shadowOffset = CGSizeMake(0, -2);
        } else {
          nn.content.fillColor = nil;
          nn.content.borderColor = nil;
        }
        nn.content.needsDisplay = YES;
      },
      [&](const n8v_sidebar_options &o) { applySidebar(nn, o); },
      [&](const n8v_page_options &) {
        if (nn.parentNode) reloadSidebar(*nn.parentNode);
      },
      [&](const n8v_button_options &o) { applyButton(nn, o); },
      [&](const n8v_text_options &o) { applyText(nn, o); },
      [&](const n8v_checkbox_options &) {
        static_cast<NSButton *>(nn.widget).title = nsstr(label);
        syncValue(nn);
      },
      [&](const n8v_toggle_options &) {
        nn.label.stringValue = nsstr(label);
        syncValue(nn);
      },
      [&](const n8v_radio_options &) {
        static_cast<NSButton *>(nn.widget).title = nsstr(label);
        syncValue(nn);
      },
      [&](const n8v_entry_options &o) { applyEntry(nn, o); },
      [&](const n8v_dropdown_options &o) {
        auto *popup = static_cast<NSPopUpButton *>(nn.widget);
        std::string key = std::string(o.placeholder ? o.placeholder : "") + '\n';
        for (size_t i = 0; i < o.item_count; ++i) key += std::string(o.items[i] ? o.items[i] : "") + '\n';
        if (key != nn.itemsKey) {
          NSMenu *menu = popup.menu;
          [menu removeAllItems];
          nn.placeholderItem = hasText(o.placeholder);
          if (nn.placeholderItem) {
            NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:nsstr(o.placeholder) action:nil keyEquivalent:@""];
            item.hidden = YES;
            [menu addItem:item];
          }
          for (size_t i = 0; i < o.item_count; ++i) [menu addItem:[[NSMenuItem alloc] initWithTitle:nsstr(o.items[i]) action:nil keyEquivalent:@""]];
          nn.itemsKey = key;
        }
        syncValue(nn);
      },
      [&](const n8v_tabs_options &o) {
        auto *tabs = static_cast<NSSegmentedControl *>(nn.widget);
        std::string key;
        for (size_t i = 0; i < o.item_count; ++i) key += std::string(o.items[i] ? o.items[i] : "") + '\n';
        if (key != nn.itemsKey) {
          tabs.segmentCount = (NSInteger)o.item_count;
          for (size_t i = 0; i < o.item_count; ++i) {
            [tabs setLabel:nsstr(o.items[i]) forSegment:(NSInteger)i];
            [tabs setWidth:0 forSegment:(NSInteger)i];
          }
          nn.itemsKey = key;
        }
        syncValue(nn);
      },
      [&](const n8v_slider_options &o) {
        auto *slider = static_cast<NSSlider *>(nn.widget);
        slider.minValue = o.min;
        slider.maxValue = o.max > o.min ? o.max : o.min + 1.0f;
        syncValue(nn);
      },
      [&](const n8v_image_options &o) { applyImage(nn, o); },
      [&](const n8v_icon_options &o) {
        auto *view = static_cast<NSImageView *>(nn.widget);
        const CGFloat size = o.width.mode == N8V_SIZING_FIXED ? o.width.value : kDefaultIconSize;
        const std::string key = std::string(o.name ? o.name : "") + "@" + std::to_string((int)size) + (o.variant == N8V_ICON_VARIANT_FILLED ? "#filled" : "");
        if (key != nn.iconKey) {
          view.image = iconImage(o.name, size, o.variant == N8V_ICON_VARIANT_FILLED);
          nn.iconKey = key;
        }
        view.contentTintColor = isDefaultColor(o.tint) ? nil : nscolor(o.tint);
      },
      [&](const n8v_divider_options &o) {
        auto *rule = static_cast<N8VRuleView *>(nn.widget);
        rule.color = isDefaultColor(o.color) && !isThemeColor(o.color) ? nil : nscolor(o.color);
        rule.needsDisplay = YES;
      },
      [&](const n8v_audio_options &o) { applyMedia(nn, o.source, o.autoplay, o.loop, o.muted); },
      [&](const n8v_video_options &o) {
        auto *view = static_cast<AVPlayerView *>(nn.widget);
        view.controlsStyle = o.controls ? AVPlayerViewControlsStyleInline : AVPlayerViewControlsStyleNone;
        const CornerRadius radius = radiusFor(o.rounding);
        view.layer.cornerRadius = radius.topLeft;
        view.layer.masksToBounds = radius.topLeft > 0;
        applyMedia(nn, o.source, o.autoplay, o.loop, o.muted);
      },
      [&](const n8v_sidebar_section_options &) {
        if (nn.parentNode) reloadSidebar(*nn.parentNode);
      },
      [&](const n8v_sidebar_divider_options &) {},
      [&](const n8v_document_options &o) { applyDocument(nn, o); },
    },
    pn.current.props
  );
}

void CocoaTreeBackend::syncValue(NativeNode &nn) {
  PNode &pn = *nn.node;
  switch (nn.kind()) {
  case Kind::Checkbox:
    if (const bool *checked = std::get_if<bool>(&pn.bound)) static_cast<NSButton *>(nn.widget).state = *checked ? NSControlStateValueOn : NSControlStateValueOff;
    break;
  case Kind::Toggle:
    if (const bool *checked = std::get_if<bool>(&pn.bound)) static_cast<NSSwitch *>(nn.widget).state = *checked ? NSControlStateValueOn : NSControlStateValueOff;
    break;
  case Kind::Radio:
    if (const auto *o = propsOf<n8v_radio_options>(pn)) {
      const int *selected = std::get_if<int>(&pn.bound);
      static_cast<NSButton *>(nn.widget).state = selected && *selected == o->value ? NSControlStateValueOn : NSControlStateValueOff;
    }
    break;
  case Kind::Button:
    if (const auto *o = propsOf<n8v_button_options>(pn); o && o->checked)
      static_cast<NSButton *>(nn.widget).state = *o->checked ? NSControlStateValueOn : NSControlStateValueOff;
    break;
  case Kind::Entry:
    if (const std::string *text = std::get_if<std::string>(&pn.bound)) {
      NSString *want = nsstr(*text);
      if (nn.textView && ![nn.textView.string isEqualToString:want]) nn.textView.string = want;
      else if (nn.field && ![nn.field.stringValue isEqualToString:want]) nn.field.stringValue = want;
    }
    break;
  case Kind::Dropdown: {
    const auto *o = propsOf<n8v_dropdown_options>(pn);
    auto *popup = static_cast<NSPopUpButton *>(nn.widget);
    const int *selected = std::get_if<int>(&pn.bound);
    const bool valid = o && selected && *selected >= 0 && (size_t)*selected < o->item_count;
    const NSInteger want = valid ? *selected + (nn.placeholderItem ? 1 : 0) : (nn.placeholderItem ? 0 : -1);
    if (popup.indexOfSelectedItem != want) {
      if (want < 0) [popup selectItem:nil];
      else [popup selectItemAtIndex:want];
    }
    break;
  }
  case Kind::Tabs: {
    const auto *o = propsOf<n8v_tabs_options>(pn);
    auto *tabs = static_cast<NSSegmentedControl *>(nn.widget);
    const int *selected = std::get_if<int>(&pn.bound);
    const NSInteger want = o && selected && *selected >= 0 && (size_t)*selected < o->item_count ? *selected : -1;
    if (tabs.selectedSegment != want) tabs.selectedSegment = want;
    break;
  }
  case Kind::Slider:
    if (const float *value = std::get_if<float>(&pn.bound)) {
      auto *slider = static_cast<NSSlider *>(nn.widget);
      if (slider.doubleValue != *value) slider.doubleValue = *value;
    }
    break;
  case Kind::Sidebar:
    syncSidebarSelection(nn);
    break;
  default:
    break;
  }
}

void CocoaTreeBackend::applyFlex(NativeNode &nn, const n8v_flex_options &o) {
  setScrolled(nn, o.clip_horizontal || o.clip_vertical, o.clip_horizontal, o.clip_vertical);
  nn.stickyBottom = o.stick_to_bottom && o.clip_vertical;
}

void CocoaTreeBackend::applyPanel(NativeNode &nn, const n8v_panel_options &o) {
  const bool card = o.role == N8V_PANEL_ROLE_CARD;
  N8VBoxView *box = nn.content;
  NSColor *accent = nscolor(o.accent);
  box.fillColor = card ? NSColor.quaternarySystemFillColor : nil;
  box.borderColor = accent ? NSColor.separatorColor : nil;
  box.accentColor = accent;
  box.cornerRadius = card ? 10 : (accent ? 4 : 0);
  box.needsDisplay = YES;
}

void CocoaTreeBackend::applyButton(NativeNode &nn, const n8v_button_options &o) {
  auto *button = static_cast<NSButton *>(nn.widget);
  NSString *title = nsstr(nn.node->current.label);
  const bool hasIcon = hasText(o.icon);
  const bool hasImage = !hasIcon && hasText(o.image);

  button.buttonType = o.checked ? NSButtonTypePushOnPushOff : NSButtonTypeMomentaryPushIn;
  if (o.style == N8V_BUTTON_STYLE_GHOST) {
    button.bezelStyle = NSBezelStyleAccessoryBarAction;
    button.showsBorderOnlyWhileMouseInside = YES;
    button.bezelColor = nil;
  } else {
    button.bezelStyle = NSBezelStylePush;
    button.showsBorderOnlyWhileMouseInside = NO;
    button.bezelColor = o.style == N8V_BUTTON_STYLE_PRIMARY ? NSColor.controlAccentColor : nil;
  }
  button.title = title;

  if (hasIcon) {
    const std::string key = std::string(o.icon) + (o.icon_variant == N8V_ICON_VARIANT_FILLED ? "#filled" : "");
    if (key != nn.iconKey) {
      button.image = iconImage(o.icon, kDefaultIconSize, o.icon_variant == N8V_ICON_VARIANT_FILLED);
      nn.iconKey = key;
    }
  } else if (hasImage) {
    n8v_image_options imageOptions{};
    imageOptions.source_kind = N8V_IMAGE_SOURCE_PATH;
    imageOptions.path = o.image;
    const DecodedImage *decoded = getOrDecodeImage(imageOptions);
    const std::string key = std::string("image:") + o.image + "@" + std::to_string(o.image_height);
    if (decoded && decoded->width > 0 && decoded->height > 0 && key != nn.iconKey) {
      const CGFloat height = o.image_height > 0 ? o.image_height : std::round(kDefaultIconSize * 1.15);
      const CGFloat width = std::max<CGFloat>(1, std::round((CGFloat)decoded->width * height / decoded->height));
      button.image = imageFromDecoded(decoded, NSMakeSize(width, height));
      nn.iconKey = key;
    }
  } else if (!nn.iconKey.empty()) {
    button.image = nil;
    nn.iconKey.clear();
  }
  if (button.image) button.imagePosition = title.length == 0 ? NSImageOnly : o.icon_position == N8V_ICON_POSITION_TRAILING ? NSImageTrailing : NSImageLeading;
  else button.imagePosition = NSNoImage;
  syncValue(nn);
}

void CocoaTreeBackend::applyText(NativeNode &nn, const n8v_text_options &o) {
  auto *label = static_cast<N8VLabel *>(nn.widget);
  const CGFloat size = o.large ? std::round(NSFont.systemFontSize * 2.6) : o.small ? NSFont.smallSystemFontSize : NSFont.systemFontSize;
  NSFont *font = o.bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size];
  if (o.italic) font = [NSFontManager.sharedFontManager convertFont:font toHaveTrait:NSItalicFontMask];

  const bool link = hasText(o.url) || (o.on_click && !o.click_unstyled);
  NSColor *color = NSColor.labelColor;
  if (!isDefaultColor(o.color)) color = nscolor(o.color) ?: color;
  else if (link) color = NSColor.linkColor;
  if (o.darken) color = isDefaultColor(o.color) && !link ? NSColor.secondaryLabelColor : [color colorWithAlphaComponent:color.alphaComponent * 0.6];

  NSMutableDictionary *attrs = [@{NSFontAttributeName : font, NSForegroundColorAttributeName : color} mutableCopy];
  if (o.strikethrough) attrs[NSStrikethroughStyleAttributeName] = @(NSUnderlineStyleSingle);
  NSMutableParagraphStyle *paragraph = [NSMutableParagraphStyle new];
  paragraph.lineBreakMode = NSLineBreakByWordWrapping;
  attrs[NSParagraphStyleAttributeName] = paragraph;
  label.attributedStringValue = [[NSAttributedString alloc] initWithString:nsstr(nn.node->current.label) attributes:attrs];
  label.clickable = link || o.on_click;
  [label.window invalidateCursorRectsForView:label];
}

void CocoaTreeBackend::applyEntry(NativeNode &nn, const n8v_entry_options &o) {
  if (o.multiline) {
    nn.textView.placeholder = nsstr(o.placeholder);
    nn.textView.needsDisplay = YES;
    syncValue(nn);
    return;
  }
  if (!nn.field || nn.secure != o.password) {
    NSString *text = nn.field ? nn.field.stringValue : @"";
    const bool hadFocus = nn.field && nn.field.currentEditor != nil;
    NSTextField *field = o.password ? [NSSecureTextField new] : [NSTextField new];
    field.bezeled = YES;
    field.bezelStyle = NSTextFieldRoundedBezel;
    field.editable = YES;
    field.selectable = YES;
    field.usesSingleLineMode = YES;
    field.lineBreakMode = NSLineBreakByTruncatingTail;
    field.cell.scrollable = YES;
    field.stringValue = text;
    for (id kept in nn.keep)
      if ([kept isKindOfClass:N8VFieldDelegate.class]) field.delegate = kept;
    [nn.field removeFromSuperview];
    [nn.outer addSubview:field];
    field.frame = nn.outer.bounds;
    field.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    nn.field = field;
    nn.widget = field;
    nn.secure = o.password;
    if (hadFocus) [window_ makeFirstResponder:field];
  }
  nn.field.placeholderString = nsstr(o.placeholder);
  syncValue(nn);
}

void CocoaTreeBackend::applyImage(NativeNode &nn, const n8v_image_options &o) {
  auto *view = static_cast<N8VImageView *>(nn.widget);
  view.clickable = o.on_click != nullptr || o.on_click_at != nullptr;
  view.draggable = o.on_drag != nullptr;
  [view.window invalidateCursorRectsForView:view];
  const DecodedImage *decoded = getOrDecodeImage(o);
  if (!decoded) {
    view.image = nil;
    nn.imageSource = nullptr;
    nn.imageWidth = nn.imageHeight = 0;
    return;
  }
  nn.imageWidth = decoded->width;
  nn.imageHeight = decoded->height;
  int targetW = o.width.mode == N8V_SIZING_FIXED ? std::max(1, (int)o.width.value) : decoded->width;
  int targetH = o.height.mode == N8V_SIZING_FIXED ? std::max(1, (int)o.height.value) : decoded->height;
  if (o.fit == N8V_IMAGE_FIT_CONTAIN) {
    double scale = std::min((double)targetW / decoded->width, (double)targetH / decoded->height);
    if (!o.upscale) scale = std::min(scale, 1.0);
    targetW = std::max(1, (int)std::lround(decoded->width * scale));
    targetH = std::max(1, (int)std::lround(decoded->height * scale));
    nn.imageWidth = targetW;
    nn.imageHeight = targetH;
  }
  view.imageScaling = o.fit == N8V_IMAGE_FIT_CONTAIN ? NSImageScaleProportionallyUpOrDown : NSImageScaleAxesIndependently;
  const CornerRadius radius = radiusFor(o.rounding);
  const DecodedImage *baked = getOrBakeRoundedImage(decoded, targetW, targetH, radius.topLeft, radius.topRight, radius.bottomLeft, radius.bottomRight);
  if (baked == decoded && (targetW != decoded->width || targetH != decoded->height)) baked = getOrScaleImage(decoded, targetW, targetH);
  if (nn.imageSource != baked) {
    view.image = imageFromDecoded(baked, NSMakeSize(targetW, targetH));
    nn.imageSource = baked;
  }
}

void CocoaTreeBackend::applyDocument(NativeNode &nn, const n8v_document_options &o) {
  N8VTextView *text = nn.textView;
  NSColor *labelColor = NSColor.labelColor, *linkColor = NSColor.linkColor;
  __block std::string fg, link;
  [window_.effectiveAppearance performAsCurrentDrawingAppearance:^{
    fg = hexOf(labelColor);
    link = hexOf(linkColor);
  }];
  const std::string key = std::string(o.markdown ? o.markdown : "") + '\x1f' + fg + (o.image_state ? o.image_state : "");
  if (key == nn.documentKey) return;
  nn.documentKey = key;

  const markdown::CachedDocument cached = markdown::getOrParse(o.markdown ? o.markdown : "");
  markdown::HtmlOptions html;
  html.flavor = markdown::HtmlFlavor::Browser;
  html.linkStyler = markdown::makeLinkStyler(o.link_style, o.link_style_userdata);
  std::vector<std::string> imagePaths;
  html.imageResolver = [&o, &imagePaths](const std::string &src) -> std::string {
    std::string path = o.image_resolver ? markdown::lookupImage(o.image_state, src) : std::string();
    if (path.empty() && src.find("://") == std::string::npos) path = src;
    if (path.empty()) return {};
    imagePaths.push_back(path);
    return "n8v-image:" + std::to_string(imagePaths.size() - 1);
  };
  html.defaultImageHeight = (int)std::lround(NSFont.systemFontSize * 1.5);
  NSColor *window = [NSColor.windowBackgroundColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
  if (window) html.backdrop = {(float)(window.redComponent * 255), (float)(window.greenComponent * 255), (float)(window.blueComponent * 255), 255.0f};

  const std::string body = markdown::toHtml(*cached.document, html);
  struct Picture {
    size_t path;
    CGFloat height;
  };
  std::vector<Picture> pictures;
  for (size_t at = body.find("<img "); at != std::string::npos; at = body.find("<img ", at + 1)) {
    const size_t end = body.find('>', at);
    const size_t height = body.find(" height=\"", at);
    const size_t src = body.find("src=\"n8v-image:", at);
    pictures.push_back({src < end ? (size_t)std::atoi(body.c_str() + src + 15) : 0, height < end ? (CGFloat)std::atoi(body.c_str() + height + 9) : 0});
  }
  std::string page = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>"
                     "body{font-family:-apple-system,system-ui,sans-serif;font-size:" +
                     std::to_string((int)NSFont.systemFontSize) + "px;color:" + fg + ";margin:0}" + "a{color:" + link +
                     "}pre,code{font-family:ui-monospace,Menlo,monospace}"
                     "p,ul,ol,blockquote,pre,h1,h2,h3,h4,h5,h6{margin-top:0;margin-bottom:.5em}"
                     "</style></head><body>" +
                     body + "</body></html>";
  NSData *data = [NSData dataWithBytes:page.data() length:page.size()];
  NSDictionary *options = @{NSDocumentTypeDocumentOption : NSHTMLTextDocumentType, NSCharacterEncodingDocumentOption : @(NSUTF8StringEncoding)};
  NSMutableAttributedString *content = [[NSMutableAttributedString alloc] initWithData:data options:options documentAttributes:nil error:nil];
  if (!content) content = [[NSMutableAttributedString alloc] initWithString:nsstr(o.markdown)];
  while (content.length > 0 && [[NSCharacterSet newlineCharacterSet] characterIsMember:[content.string characterAtIndex:content.length - 1]])
    [content deleteCharactersInRange:NSMakeRange(content.length - 1, 1)];
  __block size_t imageIndex = 0;
  const CGFloat capHeight = [NSFont systemFontOfSize:NSFont.systemFontSize].capHeight;
  [content enumerateAttribute:NSAttachmentAttributeName
                      inRange:NSMakeRange(0, content.length)
                      options:0
                   usingBlock:^(NSTextAttachment *attachment, NSRange, BOOL *) {
                     if (!attachment || imageIndex >= pictures.size()) return;
                     const Picture picture = pictures[imageIndex++];
                     if (picture.path >= imagePaths.size()) return;
                     n8v_image_options source{};
                     source.source_kind = N8V_IMAGE_SOURCE_PATH;
                     source.path = imagePaths[picture.path].c_str();
                     const DecodedImage *decoded = getOrDecodeImage(source);
                     if (!decoded) return;
                     const CGFloat wanted = picture.height > 0 ? picture.height : decoded->height;
                     const NSSize natural = NSMakeSize(decoded->width, decoded->height);
                     const CGFloat scale = window_ ? window_.backingScaleFactor : 2.0;
                     const int pixelsH = std::max(1, (int)std::lround(wanted * scale));
                     const int pixelsW = std::max(1, (int)std::lround(natural.width * pixelsH / natural.height));
                     const DecodedImage *fitted = pixelsH < decoded->height ? getOrScaleImage(decoded, pixelsW, pixelsH) : decoded;
                     attachment.fileWrapper = nil;
                     attachment.image = imageFromDecoded(fitted, NSMakeSize(std::round(natural.width * wanted / natural.height), wanted));
                     const CGFloat width = std::round(natural.width * wanted / natural.height);
                     attachment.bounds = NSMakeRect(0, std::round((capHeight - wanted) / 2), width, wanted);
                   }];
  if (content.length > 0) {
    auto trimSpacing = [&](NSUInteger at, bool first) {
      NSRange range;
      NSParagraphStyle *style = [content attribute:NSParagraphStyleAttributeName atIndex:at effectiveRange:&range];
      if (!style) return;
      NSMutableParagraphStyle *trimmed = [style mutableCopy];
      if (first) trimmed.paragraphSpacingBefore = 0;
      else trimmed.paragraphSpacing = 0;
      const NSRange paragraph = [content.string paragraphRangeForRange:NSMakeRange(at, 0)];
      [content addAttribute:NSParagraphStyleAttributeName value:trimmed range:NSIntersectionRange(range, paragraph)];
    };
    trimSpacing(0, true);
    trimSpacing(content.length - 1, false);
  }
  [text.textStorage setAttributedString:content];
  text.linkTextAttributes = @{NSForegroundColorAttributeName : NSColor.linkColor, NSCursorAttributeName : NSCursor.pointingHandCursor};
}

static NSString *sniffedMimeType(NSURL *url) {
  if (!url.isFileURL || url.pathExtension.length > 0) return nil;
  NSFileHandle *file = [NSFileHandle fileHandleForReadingFromURL:url error:nil];
  NSData *head = [file readDataUpToLength:16 error:nil];
  [file closeAndReturnError:nil];
  if (head.length < 12) return nil;
  const unsigned char *b = static_cast<const unsigned char *>(head.bytes);
  const auto is = [&](size_t at, const char *text) { return std::memcmp(b + at, text, std::strlen(text)) == 0; };
  if (is(4, "ftyp")) {
    if (is(8, "qt  ")) return @"video/quicktime";
    if (is(8, "M4A ") || is(8, "M4B ")) return @"audio/mp4";
    return @"video/mp4";
  }
  if (is(0, "ID3") || (b[0] == 0xFF && (b[1] & 0xE0) == 0xE0)) return @"audio/mpeg";
  if (is(0, "RIFF") && is(8, "WAVE")) return @"audio/wav";
  if (is(0, "FORM") && is(8, "AIFF")) return @"audio/aiff";
  if (is(0, "fLaC")) return @"audio/flac";
  return nil;
}

void CocoaTreeBackend::applyMedia(NativeNode &nn, const char *source, bool autoplay, bool loop, bool muted) {
  auto *view = static_cast<AVPlayerView *>(nn.widget);
  *nn.loop = loop;
  const std::string wanted = source ? source : "";
  if (wanted != nn.mediaSource) {
    stopMedia(nn);
    nn.mediaSource = wanted;
    if (!wanted.empty()) {
      NSURL *url = wanted.find("://") != std::string::npos ? [NSURL URLWithString:nsstr(wanted)] : [NSURL fileURLWithPath:nsstr(wanted)];
      if (url) {
        AVPlayer *player = nil;
        if (NSString *mime = sniffedMimeType(url)) {
          if (@available(macOS 14.0, *)) {
            AVURLAsset *asset = [AVURLAsset URLAssetWithURL:url options:@{AVURLAssetOverrideMIMETypeKey : mime}];
            player = [AVPlayer playerWithPlayerItem:[AVPlayerItem playerItemWithAsset:asset]];
          }
        }
        if (!player) player = [AVPlayer playerWithURL:url];
        __weak AVPlayer *weakPlayer = player;
        std::shared_ptr<bool> loops = nn.loop;
        nn.endObserver = [NSNotificationCenter.defaultCenter addObserverForName:AVPlayerItemDidPlayToEndTimeNotification
                                                                         object:player.currentItem
                                                                          queue:NSOperationQueue.mainQueue
                                                                     usingBlock:^(NSNotification *) {
                                                                       AVPlayer *strong = weakPlayer;
                                                                       if (!strong || !*loops) return;
                                                                       [strong seekToTime:kCMTimeZero];
                                                                       [strong play];
                                                                     }];
        nn.player = player;
        view.player = player;
        if (autoplay) [player play];
      }
    }
  }
  if (nn.player) nn.player.muted = muted;
}

void CocoaTreeBackend::stopMedia(NativeNode &nn) {
  if (nn.endObserver) [NSNotificationCenter.defaultCenter removeObserver:nn.endObserver];
  nn.endObserver = nil;
  if (nn.player) [nn.player pause];
  if (nn.widget && (nn.kind() == Kind::Video || nn.kind() == Kind::Audio)) static_cast<AVPlayerView *>(nn.widget).player = nil;
  nn.player = nil;
}

void CocoaTreeBackend::updateMedia() {
  videoPlaying_ = false;
  for (PNode *pn : live_) {
    NativeNode &nn = *native(*pn);
    if (nn.kind() != Kind::Video || !nn.player) continue;
    if (nn.player.rate != 0 && nn.outer.window && !nn.outer.hiddenOrHasHiddenAncestor) videoPlaying_ = true;
  }
}

void CocoaTreeBackend::applySidebar(NativeNode &nn, const n8v_sidebar_options &o) {
  const bool collapsed = o.collapsed && *o.collapsed;
  if (collapsed != nn.shownCollapsed) {
    if (collapsed && nn.sidebarPanel.frame.size.width > kCollapsedSidebarWidth) nn.expandedWidth = nn.sidebarPanel.frame.size.width;
    nn.shownCollapsed = collapsed;
    nn.appliedWidth = -1;
  }
  static const NSTableViewSelectionHighlightStyle sourceListHighlight = [] {
    NSTableView *probe = [NSTableView new];
    probe.style = NSTableViewStyleSourceList;
    return probe.selectionHighlightStyle;
  }();
  nn.table.selectionHighlightStyle = collapsed ? NSTableViewSelectionHighlightStyleNone : sourceListHighlight;
  nn.tableScroll.hasVerticalScroller = !collapsed;
  [nn.tableScroll tile];
  CGFloat minWidth = o.min_width > 0.0f ? (CGFloat)o.min_width : kSidebarMinWidth;
  CGFloat maxWidth = o.max_width > 0.0f ? (CGFloat)o.max_width : kSidebarMaxWidth;
  if (o.width.mode == N8V_SIZING_FIXED) {
    minWidth = std::min(minWidth, (CGFloat)o.width.value);
    maxWidth = std::max(maxWidth, (CGFloat)o.width.value);
  }
  if (collapsed) minWidth = maxWidth = kCollapsedSidebarWidth;
  nn.sidebarItem.minimumThickness = minWidth;
  nn.sidebarItem.maximumThickness = std::max(minWidth, maxWidth);

  nn.collapseButton.hidden = !o.collapsed;
  nn.titleLabel.stringValue = nsstr(o.title);
  nn.titleLabel.hidden = !hasText(o.title) || collapsed;
  nn.collapseButton.toolTip = collapsed ? @"Expand" : @"Collapse";
  for (int right = 0; right < 2; ++right) {
    const n8v_sidebar_button &b = right ? o.right_button : o.left_button;
    NSButton *button = nn.headerButtons[right];
    button.hidden = !hasText(b.icon) || collapsed || (right && o.collapsed);
    if (!hasText(b.icon)) continue;
    button.image = iconImage(b.icon, kDefaultIconSize, false);
    button.toolTip = hasText(b.tooltip) ? nsstr(b.tooltip) : nil;
  }
  reloadSidebar(nn);
  chromeDirty_ = true;
  layoutDirty_ = true;
}

void CocoaTreeBackend::reloadSidebar(NativeNode &sidebar) {
  if (!sidebar.table) return;
  sidebar.rows.clear();
  const auto *o = sidebar.node ? propsOf<n8v_sidebar_options>(*sidebar.node) : nullptr;
  for (NativeNode *kid : sidebar.kids)
    if (isSidebarRow(kid->kind())) sidebar.rows.push_back(kid);
  suppressSelection_ = true;
  [sidebar.table reloadData];
  suppressSelection_ = false;
  syncSidebarSelection(sidebar);
}

void CocoaTreeBackend::syncSidebarSelection(NativeNode &sidebar) {
  if (!sidebar.table) return;
  int selected = 0;
  if (const int *bound = std::get_if<int>(&sidebar.node->bound)) selected = *bound;
  NSInteger row = -1;
  int pageNumber = 0;
  for (size_t i = 0; i < sidebar.rows.size(); ++i) {
    NativeNode *kid = sidebar.rows[i];
    if (!kid || kid->kind() != Kind::Page || isActionPage(*kid)) continue;
    if (pageNumber++ == selected) {
      row = (NSInteger)i;
      break;
    }
  }
  if (sidebar.table.selectedRow == row) return;
  suppressSelection_ = true;
  if (row < 0) [sidebar.table deselectAll:nil];
  else [sidebar.table selectRowIndexes:[NSIndexSet indexSetWithIndex:(NSUInteger)row] byExtendingSelection:NO];
  suppressSelection_ = false;
}

void CocoaTreeBackend::onSidebarSelection(NativeNode &sidebar) {
  const NSInteger row = sidebar.table.selectedRow;
  if (row < 0 || (size_t)row >= sidebar.rows.size()) return;
  NativeNode *kid = sidebar.rows[(size_t)row];
  if (!kid || kid->kind() != Kind::Page) return;
  PNode *self = sidebar.node;
  fromControl(kid->node, [](PNode &node) { dispatch::selectPage(node); });
  if (isLive(self)) resync_.insert(self);
}

CGFloat CocoaTreeBackend::sidebarRowHeight(NativeNode &sidebar, NSInteger row) {
  if (row < 0 || (size_t)row >= sidebar.rows.size()) return 24;
  NativeNode *kid = sidebar.rows[(size_t)row];
  if (!kid || kid->kind() == Kind::SidebarSection) return sidebar.shownCollapsed ? 8 : 26;
  if (kid->kind() == Kind::SidebarDivider) return 9;
  if (sidebar.shownCollapsed) return kCollapsedRowHeight;
  const auto *o = propsOf<n8v_sidebar_options>(*sidebar.node);
  const bool compact = o && o->compact;
  const auto *page = propsOf<n8v_page_options>(*kid->node);
  if (page && hasText(page->image) && !hasText(page->icon)) {
    const CGFloat image = page->image_size > 0.0f ? (CGFloat)page->image_size : (compact ? 18 : 24);
    return std::max<CGFloat>(compact ? 24 : 32, image + 8);
  }
  return compact ? 24 : 32;
}

NSView *CocoaTreeBackend::sidebarRowView(NativeNode &sidebar, NSTableView *table, NSInteger rowIndex) {
  if (rowIndex < 0 || (size_t)rowIndex >= sidebar.rows.size()) return nil;
  NativeNode *kidPtr = sidebar.rows[(size_t)rowIndex];
  const CGFloat width = std::max<CGFloat>(table.bounds.size.width, 40);
  const CGFloat height = sidebarRowHeight(sidebar, rowIndex);

  if (kidPtr && kidPtr->kind() == Kind::SidebarDivider) {
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
    N8VRuleView *line = [[N8VRuleView alloc] initWithFrame:NSMakeRect(10, std::floor(height / 2), width - 20, 1)];
    line.autoresizingMask = NSViewWidthSizable;
    [view addSubview:line];
    return view;
  }
  if (sidebar.shownCollapsed && kidPtr && kidPtr->kind() == Kind::SidebarSection) return [[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
  if (!kidPtr || kidPtr->kind() == Kind::SidebarSection) {
    const auto *section = kidPtr ? propsOf<n8v_sidebar_section_options>(*kidPtr->node) : nullptr;
    const auto *o = propsOf<n8v_sidebar_options>(*sidebar.node);
    const char *title = kidPtr ? (section ? section->title : "") : (o ? o->title : "");
    NSTableCellView *cell = [[NSTableCellView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
    NSTextField *text = [NSTextField labelWithString:nsstr(title)];
    text.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize weight:NSFontWeightSemibold];
    text.textColor = NSColor.secondaryLabelColor;
    text.lineBreakMode = NSLineBreakByTruncatingTail;
    const CGFloat textHeight = text.fittingSize.height;
    text.frame = NSMakeRect(2, std::floor((height - textHeight) / 2), width - 4, textHeight);
    text.autoresizingMask = NSViewWidthSizable;
    [cell addSubview:text];
    cell.textField = text;
    return cell;
  }

  NativeNode &kid = *kidPtr;
  const auto *o = propsOf<n8v_page_options>(*kid.node);
  if (!o) return nil;
  const auto *sidebarProps = propsOf<n8v_sidebar_options>(*sidebar.node);
  const bool compact = sidebarProps && sidebarProps->compact;
  NSTableCellView *cell = [[NSTableCellView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
  const std::string name = o->name ? o->name : "";

  NSImage *image = nil;
  CGFloat imageSize = 20;
  const bool hasIcon = hasText(o->icon);
  const bool collapsed = sidebar.shownCollapsed;
  if (hasIcon) {
    image = iconImage(o->icon, collapsed ? 24 : kDefaultIconSize, false);
    if (collapsed) imageSize = 28;
  } else if (hasText(o->image)) {
    const int points = collapsed ? (int)kCollapsedImageSize : o->image_size > 0.0f ? std::max(8, (int)std::lround(o->image_size)) : (compact ? 18 : 24);
    const CGFloat scale = table.window ? table.window.backingScaleFactor : 2.0;
    n8v_image_options imageOptions{};
    imageOptions.source_kind = N8V_IMAGE_SOURCE_PATH;
    imageOptions.path = o->image;
    const DecodedImage *decoded = getOrFitImageInSquare(getOrDecodeImage(imageOptions), (int)std::lround(points * scale));
    if (decoded) {
      const CornerRadius r = radiusFor(o->image_rounding);
      const float s = (float)scale;
      const DecodedImage *baked = getOrBakeRoundedImage(decoded, decoded->width, decoded->height, r.topLeft * s, r.topRight * s, r.bottomLeft * s, r.bottomRight * s);
      image = imageFromDecoded(baked, NSMakeSize(baked->width / scale, baked->height / scale));
      imageSize = points;
    }
  }

  if (collapsed) {
    cell.toolTip = nsstr(name);
    if (o->notify) {
      N8VBadgeView *dot = [[N8VBadgeView alloc] initWithFrame:NSMakeRect(4, std::floor((height - 6) / 2), 6, 6)];
      dot.text = @"";
      [cell addSubview:dot];
    }
    if (image) {
      NSImageView *iv = [NSImageView imageViewWithImage:image];
      iv.imageScaling = NSImageScaleProportionallyDown;
      iv.frame = NSMakeRect(std::floor((width - imageSize) / 2), std::floor((height - imageSize) / 2), imageSize, imageSize);
      iv.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin;
      [cell addSubview:iv];
      cell.imageView = iv;
    }
    return cell;
  }

  CGFloat x = 2 + std::max<CGFloat>(0, (CGFloat)o->indent);
  if (o->notify) {
    N8VBadgeView *dot = [[N8VBadgeView alloc] initWithFrame:NSMakeRect(x, std::floor((height - 6) / 2), 6, 6)];
    dot.text = @"";
    dot.autoresizingMask = NSViewMinYMargin | NSViewMaxYMargin;
    [cell addSubview:dot];
  }
  x += 10;
  if (image) {
    NSImageView *iv = [NSImageView imageViewWithImage:image];
    iv.imageScaling = NSImageScaleProportionallyDown;
    iv.frame = NSMakeRect(x, std::floor((height - imageSize) / 2), imageSize, imageSize);
    iv.autoresizingMask = NSViewMinYMargin | NSViewMaxYMargin;
    [cell addSubview:iv];
    cell.imageView = iv;
    x += imageSize + 6;
  }

  CGFloat right = width - 4;
  if (hasText(o->badge)) {
    NSView *badgeView = nil;
    NSSize size;
    if (o->badge_color > 0) {
      N8VBadgeView *badge = [[N8VBadgeView alloc] initWithFrame:NSZeroRect];
      badge.text = nsstr(o->badge);
      badge.color = systemColorFor((n8v_named_color)o->badge_color);
      size = badge.intrinsicContentSize;
      badgeView = badge;
    } else {
      NSTextField *count = [NSTextField labelWithString:nsstr(o->badge)];
      count.textColor = NSColor.secondaryLabelColor;
      size = count.fittingSize;
      badgeView = count;
    }
    badgeView.frame = NSMakeRect(right - size.width, std::floor((height - size.height) / 2), size.width, size.height);
    badgeView.autoresizingMask = NSViewMinXMargin | NSViewMinYMargin | NSViewMaxYMargin;
    [cell addSubview:badgeView];
    right -= size.width + 6;
  }

  NSTextField *text = [NSTextField labelWithString:nsstr(name)];
  text.lineBreakMode = NSLineBreakByTruncatingTail;
  if (o->notify) text.font = [NSFont systemFontOfSize:NSFont.systemFontSize weight:NSFontWeightSemibold];
  const CGFloat textHeight = text.fittingSize.height;
  text.frame = NSMakeRect(x, std::floor((height - textHeight) / 2), std::max<CGFloat>(10, right - x), textHeight);
  text.autoresizingMask = NSViewWidthSizable | NSViewMinYMargin | NSViewMaxYMargin;
  [cell addSubview:text];
  cell.textField = text;
  return cell;
}

void CocoaTreeBackend::updateWindowChrome() {
  if (!window_ || !chromeDirty_) return;
  chromeDirty_ = false;
  NativeNode *sidebar = nullptr;
  for (NativeNode *kid : root_.kids)
    if (kid->kind() == Kind::Sidebar && !sidebar) sidebar = kid;
  for (PNode *pn : live_) {
    NativeNode &nn = *native(*pn);
    if (nn.kind() != Kind::Sidebar) continue;
    const bool windowLevel = &nn == sidebar;
    if (nn.windowLevel != windowLevel) {
      nn.windowLevel = windowLevel;
      setSplitItems(nn);
      chromeDirty_ = false;
    }
  }
  chromeSidebar_ = sidebar ? sidebar->node : nullptr;

  if (sidebar) {
    window_.styleMask |= NSWindowStyleMaskFullSizeContentView;
    window_.titlebarAppearsTransparent = YES;
    window_.titleVisibility = NSWindowTitleHidden;
  } else {
    window_.styleMask &= ~NSWindowStyleMaskFullSizeContentView;
    window_.titlebarAppearsTransparent = NO;
    window_.titleVisibility = NSWindowTitleVisible;
  }
}

void CocoaTreeBackend::layoutAll() {
  if (inLayout_ || !rootView_) return;
  inLayout_ = true;
  layoutDirty_ = false;
  measureCache_.clear();
  for (auto &[id, nn] : byId_) {
    if (!nn->stickyBottom || !nn->scroll) continue;
    const NSRect view = nn->scroll.contentView.bounds;
    nn->stickyAtBottom = NSMaxY(view) >= nn->content.frame.size.height - kStickyBottomEpsilon;
  }
  arrangeChildren(root_, rootView_.bounds);
  layoutFloating();
  for (auto &[id, nn] : byId_) {
    if (!nn->stickyBottom || !nn->scroll || !nn->stickyAtBottom) continue;
    scrollTo(nn->scroll, NSMakePoint(nn->scroll.contentView.bounds.origin.x, kUnbounded));
  }
  measureCache_.clear();
  inLayout_ = false;
}

std::vector<NativeNode *> CocoaTreeBackend::flowKids(NativeNode &nn) {
  std::vector<NativeNode *> kids;
  for (NativeNode *kid : nn.kids)
    if (!kid->floating && kid->outer && !isSidebarRow(kid->kind())) kids.push_back(kid);
  return kids;
}

NSSize CocoaTreeBackend::measure(NativeNode &nn, CGFloat maxWidth) {
  const MeasureKey key{&nn, (long)std::lround(std::min(maxWidth, kUnbounded))};
  if (auto it = measureCache_.find(key); it != measureCache_.end()) return it->second;
  const n8v_sizing sw = sizingFor(nn, true), sh = sizingFor(nn, false);
  CGFloat available = maxWidth;
  if (sw.mode == N8V_SIZING_FIXED) available = sw.value;
  else if (sw.max > 0.0f) available = std::min(available, (CGFloat)sw.max);
  NSSize size = measureContent(nn, available);
  size.width = sw.mode == N8V_SIZING_FIXED ? (CGFloat)sw.value : clampTo(sw, size.width);
  size.height = sh.mode == N8V_SIZING_FIXED ? (CGFloat)sh.value : clampTo(sh, size.height);
  size.width = std::ceil(size.width);
  size.height = std::ceil(size.height);
  measureCache_[key] = size;
  return size;
}

NSSize CocoaTreeBackend::measureContent(NativeNode &nn, CGFloat maxWidth) {
  if (isContainerKind(nn.kind())) return measureChildren(nn, maxWidth);
  return measureLeaf(nn, maxWidth);
}

NSSize CocoaTreeBackend::measureChildren(NativeNode &nn, CGFloat maxWidth) {
  const ContainerInfo info = infoFor(nn);
  const CGFloat padW = info.padLeft + info.padRight, padH = info.padTop + info.padBottom;
  const CGFloat inner = std::max<CGFloat>(0, maxWidth - padW);
  const std::vector<NativeNode *> kids = flowKids(nn);
  if (kids.empty()) return NSMakeSize(padW, padH);

  if (info.wrap) {
    CGFloat x = 0, lineHeight = 0, width = 0, height = 0;
    bool first = true;
    for (NativeNode *kid : kids) {
      const NSSize size = measure(*kid, inner);
      const CGFloat w = std::min(size.width, inner);
      if (!first && x + info.gap + w > inner) {
        height += lineHeight + info.gap;
        width = std::max(width, x);
        x = 0;
        lineHeight = 0;
        first = true;
      }
      x += (first ? 0 : info.gap) + w;
      lineHeight = std::max(lineHeight, size.height);
      first = false;
    }
    width = std::max(width, x);
    height += lineHeight;
    return NSMakeSize(width + padW, height + padH);
  }

  const std::vector<Slot> slots = info.horizontal ? planLine(kids, true, inner, kUnbounded, info.gap, false) : planLine(kids, false, kUnbounded, inner, info.gap, false);
  CGFloat main = info.gap * (CGFloat)(slots.size() - 1), cross = 0;
  for (const Slot &s : slots) {
    main += s.main;
    cross = std::max(cross, s.cross);
  }
  return info.horizontal ? NSMakeSize(main + padW, cross + padH) : NSMakeSize(cross + padW, main + padH);
}

NSSize CocoaTreeBackend::measureLeaf(NativeNode &nn, CGFloat maxWidth) {
  const CGFloat bound = std::min(maxWidth, kUnbounded);
  switch (nn.kind()) {
  case Kind::Text: {
    const NSSize size = [static_cast<NSTextField *>(nn.widget).cell cellSizeForBounds:NSMakeRect(0, 0, bound, kUnbounded)];
    return NSMakeSize(std::ceil(std::min(size.width, bound)), std::ceil(size.height));
  }
  case Kind::Document: {
    NSTextContainer *container = nn.textView.textContainer;
    NSLayoutManager *layout = nn.textView.layoutManager;
    container.size = NSMakeSize(bound, kUnbounded);
    [layout ensureLayoutForTextContainer:container];
    const NSRect used = [layout usedRectForTextContainer:container];
    return NSMakeSize(std::ceil(std::min(used.size.width, bound)), std::ceil(used.size.height));
  }
  case Kind::Entry: {
    if (nn.textView) return NSMakeSize(120, multilineHeight(nn));
    return NSMakeSize(120, nn.field ? nn.field.intrinsicContentSize.height : 22);
  }
  case Kind::Toggle: {
    const NSSize toggle = nn.widget.fittingSize;
    const NSSize text = nn.label.stringValue.length ? nn.label.fittingSize : NSZeroSize;
    return NSMakeSize(toggle.width + (text.width > 0 ? 6 + text.width : 0), std::max(toggle.height, text.height));
  }
  case Kind::Slider:
    return NSMakeSize(120, nn.widget.fittingSize.height);
  case Kind::Image:
    return NSMakeSize(nn.imageWidth, nn.imageHeight);
  case Kind::Icon: {
    const auto *o = propsOf<n8v_icon_options>(*nn.node);
    const CGFloat w = o && o->width.mode == N8V_SIZING_FIXED ? o->width.value : kDefaultIconSize;
    const CGFloat h = o && o->height.mode == N8V_SIZING_FIXED ? o->height.value : w;
    return NSMakeSize(w, h);
  }
  case Kind::Divider:
    return NSMakeSize(0, 1);
  case Kind::Video:
    return NSMakeSize(480, 270);
  case Kind::Audio:
    return NSMakeSize(320, 48);
  case Kind::Sidebar:
    return NSMakeSize(kSidebarDefaultWidth + 200, 240);
  default:
    return nn.widget ? nn.widget.fittingSize : NSZeroSize;
  }
}

CGFloat CocoaTreeBackend::multilineHeight(NativeNode &nn) {
  const auto *o = propsOf<n8v_entry_options>(*nn.node);
  if (!o || !nn.textView) return 0;
  NSLayoutManager *layout = nn.textView.layoutManager;
  const CGFloat lineHeight = std::ceil([layout defaultLineHeightForFont:nn.textView.font]);
  const EntryLines lines = entryLines(*o);
  CGFloat count = lines.min;
  if (!lines.fixed) {
    [layout ensureLayoutForTextContainer:nn.textView.textContainer];
    const CGFloat used = [layout usedRectForTextContainer:nn.textView.textContainer].size.height;
    count = std::clamp<CGFloat>(std::ceil(used / std::max<CGFloat>(1, lineHeight)), lines.min, lines.max);
  }
  return count * lineHeight + 2 * kMultilineInset + 2;
}

std::vector<Slot> CocoaTreeBackend::planLine(const std::vector<NativeNode *> &kids, bool horizontal, CGFloat innerMain, CGFloat innerCross, CGFloat gap, bool arranging) {
  std::vector<Slot> slots(kids.size());
  std::vector<CGFloat> minMain(kids.size()), maxMain(kids.size());
  const bool mainBounded = innerMain < kUnbounded / 2, crossBounded = innerCross < kUnbounded / 2;

  auto crossFor = [&](NativeNode &kid, CGFloat measured) {
    const n8v_sizing s = sizingFor(kid, !horizontal);
    switch (s.mode) {
    case N8V_SIZING_FIXED:
      return (CGFloat)s.value;
    case N8V_SIZING_PERCENT:
      return crossBounded ? (CGFloat)s.value * innerCross : measured;
    case N8V_SIZING_GROW:
      if (arranging && crossBounded) return clampTo(s, innerCross);
      return clampTo(s, crossBounded ? std::min(measured, innerCross) : measured);
    case N8V_SIZING_FIT:
      return clampTo(s, crossBounded ? std::min(measured, innerCross) : measured);
    }
    return measured;
  };

  CGFloat total = gap * (CGFloat)(kids.size() > 0 ? kids.size() - 1 : 0);
  for (size_t i = 0; i < kids.size(); ++i) {
    NativeNode &kid = *kids[i];
    Slot &slot = slots[i];
    slot.nn = &kid;
    const n8v_sizing s = sizingFor(kid, horizontal);
    if (!horizontal) slot.cross = crossFor(kid, measure(kid, innerCross).width);
    CGFloat base = 0;
    switch (s.mode) {
    case N8V_SIZING_FIXED:
      base = s.value;
      break;
    case N8V_SIZING_PERCENT:
      base = mainBounded ? (CGFloat)s.value * innerMain : (horizontal ? measure(kid, kUnbounded).width : measure(kid, slot.cross).height);
      break;
    case N8V_SIZING_FIT:
    case N8V_SIZING_GROW:
      base = clampTo(s, horizontal ? measure(kid, innerMain).width : measure(kid, slot.cross).height);
      break;
    }
    const Kind k = kid.kind();
    const bool shrinks = s.mode == N8V_SIZING_GROW || kid.scroll ||
                         (horizontal && (k == Kind::Text || k == Kind::Document || isContainerKind(k) || k == Kind::Sidebar || k == Kind::Entry || k == Kind::Dropdown ||
                                         k == Kind::Slider || k == Kind::Tabs));
    const bool locked = s.mode == N8V_SIZING_FIXED || s.mode == N8V_SIZING_PERCENT;
    minMain[i] = locked || !shrinks ? base : std::min(base, (CGFloat)std::max(0.0f, s.min));
    maxMain[i] = s.mode == N8V_SIZING_GROW ? (s.max > 0.0f ? (CGFloat)s.max : kUnbounded) : base;
    slot.main = base;
    total += base;
  }

  if (mainBounded && total > innerMain) {
    CGFloat spare = 0;
    for (size_t i = 0; i < slots.size(); ++i) spare += slots[i].main - minMain[i];
    if (spare > 0) {
      const CGFloat ratio = std::min<CGFloat>(1, (total - innerMain) / spare);
      for (size_t i = 0; i < slots.size(); ++i) slots[i].main -= (slots[i].main - minMain[i]) * ratio;
    }
  } else if (arranging && mainBounded && total < innerMain) {
    CGFloat left = innerMain - total;
    for (int round = 0; round < 8 && left > 0.5; ++round) {
      size_t open = 0;
      for (size_t i = 0; i < slots.size(); ++i)
        if (sizingFor(*slots[i].nn, horizontal).mode == N8V_SIZING_GROW && slots[i].main < maxMain[i]) ++open;
      if (open == 0) break;
      const CGFloat share = left / (CGFloat)open;
      for (size_t i = 0; i < slots.size(); ++i) {
        if (sizingFor(*slots[i].nn, horizontal).mode != N8V_SIZING_GROW || slots[i].main >= maxMain[i]) continue;
        const CGFloat add = std::min(share, maxMain[i] - slots[i].main);
        slots[i].main += add;
        left -= add;
      }
    }
  }

  if (horizontal)
    for (Slot &slot : slots) slot.cross = crossFor(*slot.nn, measure(*slot.nn, slot.main).height);
  return slots;
}

void CocoaTreeBackend::arrangeChildren(NativeNode &nn, NSRect bounds) {
  const ContainerInfo info = infoFor(nn);
  const NSRect inner = NSMakeRect(
    bounds.origin.x + info.padLeft,
    bounds.origin.y + info.padTop,
    std::max<CGFloat>(0, bounds.size.width - info.padLeft - info.padRight),
    std::max<CGFloat>(0, bounds.size.height - info.padTop - info.padBottom)
  );
  const std::vector<NativeNode *> kids = flowKids(nn);
  if (kids.empty()) return;

  auto offsetFor = [](n8v_align align, CGFloat free) { return align == N8V_ALIGN_CENTER ? std::floor(free / 2) : align == N8V_ALIGN_END ? free : 0; };

  if (info.wrap) {
    struct Placed {
      NativeNode *nn;
      NSSize size;
    };
    std::vector<std::vector<Placed>> lines(1);
    CGFloat x = 0;
    for (NativeNode *kid : kids) {
      NSSize size = measure(*kid, inner.size.width);
      size.width = std::min(size.width, inner.size.width);
      if (!lines.back().empty() && x + info.gap + size.width > inner.size.width) {
        lines.emplace_back();
        x = 0;
      }
      x += (lines.back().empty() ? 0 : info.gap) + size.width;
      lines.back().push_back({kid, size});
    }
    CGFloat y = inner.origin.y;
    for (const auto &line : lines) {
      CGFloat width = info.gap * (CGFloat)(line.size() - 1), height = 0;
      for (const Placed &p : line) {
        width += p.size.width;
        height = std::max(height, p.size.height);
      }
      CGFloat px = inner.origin.x + offsetFor(info.hAlign, inner.size.width - width);
      for (const Placed &p : line) {
        layoutNode(*p.nn, NSMakeRect(px, y + offsetFor(info.vAlign, height - p.size.height), p.size.width, p.size.height));
        px += p.size.width + info.gap;
      }
      y += height + info.gap;
    }
    return;
  }

  const bool horizontal = info.horizontal;
  const CGFloat innerMain = horizontal ? inner.size.width : inner.size.height;
  const CGFloat innerCross = horizontal ? inner.size.height : inner.size.width;
  const std::vector<Slot> slots = planLine(kids, horizontal, innerMain, innerCross, info.gap, true);
  CGFloat used = info.gap * (CGFloat)(slots.size() - 1);
  for (const Slot &s : slots) used += s.main;
  CGFloat pos = (horizontal ? inner.origin.x : inner.origin.y) + offsetFor(horizontal ? info.hAlign : info.vAlign, std::max<CGFloat>(0, innerMain - used));
  const n8v_align crossAlign = horizontal ? info.vAlign : info.hAlign;
  for (const Slot &s : slots) {
    const CGFloat crossPos = (horizontal ? inner.origin.y : inner.origin.x) + offsetFor(crossAlign, innerCross - s.cross);
    const NSRect frame = horizontal ? NSMakeRect(pos, crossPos, s.main, s.cross) : NSMakeRect(crossPos, pos, s.cross, s.main);
    layoutNode(*s.nn, frame);
    pos += s.main + info.gap;
  }
}

void CocoaTreeBackend::layoutNode(NativeNode &nn, NSRect frame) {
  frame = NSMakeRect(
    std::round(frame.origin.x),
    std::round(frame.origin.y),
    std::round(std::max<CGFloat>(0, frame.size.width)),
    std::round(std::max<CGFloat>(0, frame.size.height))
  );
  if (!NSEqualRects(nn.outer.frame, frame)) nn.outer.frame = frame;
  const NSRect bounds = NSMakeRect(0, 0, frame.size.width, frame.size.height);
  switch (nn.kind()) {
  case Kind::Flex:
  case Kind::Panel:
  case Kind::Floating:
    layoutContainer(nn);
    break;
  case Kind::Sidebar:
    layoutSidebar(nn);
    break;
  case Kind::Entry:
    if (nn.textScroll) nn.textScroll.frame = NSInsetRect(bounds, 1, 1);
    else if (nn.field) nn.field.frame = bounds;
    break;
  case Kind::Toggle: {
    const NSSize toggle = nn.widget.fittingSize;
    nn.widget.frame = NSMakeRect(0, std::floor((frame.size.height - toggle.height) / 2), toggle.width, toggle.height);
    const NSSize text = nn.label.fittingSize;
    nn.label.frame = NSMakeRect(toggle.width + 6, std::floor((frame.size.height - text.height) / 2), std::max<CGFloat>(0, frame.size.width - toggle.width - 6), text.height);
    break;
  }
  case Kind::Document:
    nn.textView.textContainer.size = NSMakeSize(frame.size.width, kUnbounded);
    break;
  default:
    break;
  }
}

void CocoaTreeBackend::layoutContainer(NativeNode &nn) {
  if (!nn.scroll) {
    arrangeChildren(nn, nn.content.bounds);
    return;
  }
  [nn.scroll tile];
  const NSSize clip = nn.scroll.contentView.bounds.size;
  const bool scrollH = nn.scroll.hasHorizontalScroller, scrollV = nn.scroll.hasVerticalScroller;
  const CGFloat docW = scrollH ? std::max(clip.width, std::ceil(measureChildren(nn, kUnbounded).width)) : clip.width;
  const CGFloat docH = scrollV ? std::max(clip.height, std::ceil(measureChildren(nn, docW).height)) : clip.height;
  const NSRect doc = NSMakeRect(0, 0, docW, docH);
  if (!NSEqualRects(nn.content.frame, doc)) nn.content.frame = doc;
  arrangeChildren(nn, doc);
}

void CocoaTreeBackend::layoutSidebar(NativeNode &nn) {
  const auto *o = propsOf<n8v_sidebar_options>(*nn.node);
  CGFloat wanted = o && o->width.mode == N8V_SIZING_FIXED ? (CGFloat)o->width.value : kSidebarDefaultWidth;
  if (nn.expandedWidth > 0) wanted = nn.expandedWidth;
  if (nn.shownCollapsed) wanted = kCollapsedSidebarWidth;
  if (nn.appliedWidth != wanted && nn.outer.frame.size.width > 0) {
    nn.appliedWidth = wanted;
    [nn.split.splitView layoutSubtreeIfNeeded];
    [nn.split.splitView setPosition:wanted ofDividerAtIndex:0];
    [nn.split.splitView layoutSubtreeIfNeeded];
    suppressSelection_ = true;
    [nn.table reloadData];
    suppressSelection_ = false;
    syncSidebarSelection(nn);
  }
  layoutSidebarPages(nn);
}

void CocoaTreeBackend::layoutSidebarPanel(NativeNode &nn) {
  const NSRect bounds = nn.sidebarPanel.bounds;
  const CGFloat top = nn.windowLevel ? nn.sidebarPanel.safeAreaInsets.top : 0;
  const bool collapse = !nn.collapseButton.hidden;
  const bool header = !nn.shownCollapsed && (collapse || !nn.titleLabel.hidden || !nn.headerButtons[0].hidden || !nn.headerButtons[1].hidden);
  const CGFloat headerH = header ? 36 : 0;
  const CGFloat footerH = collapse && nn.shownCollapsed ? 48 : 0;
  const CGFloat buttonY = top + std::floor((headerH - kHeaderButtonSize) / 2);
  nn.headerButtons[0].frame = NSMakeRect(10, buttonY, kHeaderButtonSize, kHeaderButtonSize);
  CGFloat rightX = bounds.size.width - 10 - kHeaderButtonSize;
  if (nn.shownCollapsed) {
    nn.collapseButton.frame = NSMakeRect(std::floor((bounds.size.width - kHeaderButtonSize) / 2), bounds.size.height - footerH + 10, kHeaderButtonSize, kHeaderButtonSize);
  } else {
    nn.collapseButton.frame = NSMakeRect(rightX, buttonY, kHeaderButtonSize, kHeaderButtonSize);
    if (collapse) rightX -= kHeaderButtonSize + 2;
  }
  nn.headerButtons[1].frame = NSMakeRect(rightX, buttonY, kHeaderButtonSize, kHeaderButtonSize);
  if (!nn.headerButtons[1].hidden) rightX -= kHeaderButtonSize + 2;
  const CGFloat titleX = nn.headerButtons[0].hidden ? 14 : 10 + kHeaderButtonSize + 4;
  const CGFloat titleH = nn.titleLabel.fittingSize.height;
  nn.titleLabel.frame = NSMakeRect(titleX, top + std::floor((headerH - titleH) / 2), std::max<CGFloat>(0, rightX + kHeaderButtonSize - titleX), titleH);
  const NSRect tableFrame = NSMakeRect(0, top + headerH, bounds.size.width, std::max<CGFloat>(0, bounds.size.height - top - headerH - footerH));
  if (!NSEqualRects(nn.tableScroll.frame, tableFrame)) {
    nn.tableScroll.frame = tableFrame;
    [nn.table sizeLastColumnToFit];
  }
  nn.contentArea.needsLayout = YES;
}

void CocoaTreeBackend::layoutSidebarPages(NativeNode &nn) {
  const bool own = !inLayout_;
  if (own) {
    inLayout_ = true;
    measureCache_.clear();
  }
  const NSRect bounds = nn.contentArea.bounds;
  const NSEdgeInsets safe = nn.windowLevel ? nn.contentArea.safeAreaInsets : NSEdgeInsetsZero;
  const NSRect area =
    NSMakeRect(safe.left, safe.top, std::max<CGFloat>(0, bounds.size.width - safe.left - safe.right), std::max<CGFloat>(0, bounds.size.height - safe.top - safe.bottom));
  std::vector<NativeNode *> pages;
  for (NativeNode *kid : nn.kids) {
    if (kid->kind() != Kind::Page) continue;
    const bool shown = !kid->kids.empty();
    kid->content.hidden = !shown;
    if (shown) pages.push_back(kid);
  }
  const CGFloat each = pages.empty() ? 0 : std::floor(area.size.height / (CGFloat)pages.size());
  for (size_t i = 0; i < pages.size(); ++i) {
    const NSRect frame = NSMakeRect(area.origin.x, area.origin.y + each * (CGFloat)i, area.size.width, each);
    if (!NSEqualRects(pages[i]->content.frame, frame)) pages[i]->content.frame = frame;
    arrangeChildren(*pages[i], pages[i]->content.bounds);
  }
  if (own) {
    measureCache_.clear();
    inLayout_ = false;
    layoutFloating();
  }
}

void CocoaTreeBackend::layoutFloating() {
  if (!rootView_) return;
  const bool fresh = measureCache_.empty();
  const NSRect window = rootView_.bounds;
  bool any = false;
  for (PNode *pn : live_) {
    NativeNode &nn = *native(*pn);
    if (!nn.floating || !nn.parentNode || !nn.outer) continue;
    const auto *o = propsOf<n8v_floating_options>(*pn);
    if (!o) continue;
    any = true;
    NativeNode &host = *nn.parentNode;
    const bool local = nn.outer.superview && nn.outer.superview != rootView_;
    NSRect hostRect;
    if (local) {
      nn.outer.hidden = NO;
      hostRect = host.content.bounds;
    } else {
      NSView *hostView = host.kind() == Kind::Root ? rootView_ : host.kind() == Kind::Page ? host.content : host.outer;
      if (!hostView || !hostView.window || hostView.hiddenOrHasHiddenAncestor) {
        nn.outer.hidden = YES;
        continue;
      }
      nn.outer.hidden = NO;
      hostRect = hostView == rootView_ ? window : [hostView convertRect:hostView.bounds toView:rootView_];
    }

    auto axis = [&](const n8v_sizing &s, CGFloat hostSize, CGFloat natural) {
      CGFloat v = s.mode == N8V_SIZING_FIXED ? (CGFloat)s.value : s.mode == N8V_SIZING_GROW ? hostSize : s.mode == N8V_SIZING_PERCENT ? (CGFloat)s.value * hostSize : natural;
      if (s.mode != N8V_SIZING_FIXED) v = clampTo(s, v);
      return v;
    };
    const CGFloat w = axis(o->width, hostRect.size.width, measureChildren(nn, o->width.max > 0.0f ? (CGFloat)o->width.max : window.size.width).width);
    const CGFloat h = axis(o->height, hostRect.size.height, measureChildren(nn, w).height);

    double pfx = 0, pfy = 0, efx = 0, efy = 0;
    auto fraction = [](n8v_attach_point p, double &fx, double &fy) {
      const int index = (int)p - (int)N8V_ATTACH_POINT_LEFT_TOP;
      fx = (index / 3) * 0.5;
      fy = (index % 3) * 0.5;
    };
    fraction(o->parent_attach_point, pfx, pfy);
    fraction(o->element_attach_point, efx, efy);
    CGFloat x = hostRect.origin.x + pfx * hostRect.size.width - efx * w + o->offset_x;
    CGFloat y = hostRect.origin.y + pfy * hostRect.size.height - efy * h + o->offset_y;
    if (o->keep_on_screen && !local) {
      const CGFloat margin = o->screen_margin;
      x = std::max(margin, std::min(x, window.size.width - w - margin));
      y = std::max(margin, std::min(y, window.size.height - h - margin));
    }
    const NSRect frame = NSMakeRect(std::round(x), std::round(y), std::round(w), std::round(h));
    if (!NSEqualRects(nn.outer.frame, frame)) nn.outer.frame = frame;
    arrangeChildren(nn, nn.content.bounds);
  }
  if (any) orderRootSubviews();
  if (fresh) measureCache_.clear();
}

using RankMap = std::unordered_map<const void *, int>;

NSComparisonResult compareRank(__kindof NSView *a, __kindof NSView *b, void *context) {
  const RankMap &ranks = *static_cast<const RankMap *>(context);
  auto rankOf = [&](id view) {
    auto it = ranks.find((__bridge const void *)view);
    return it == ranks.end() ? -1 : it->second;
  };
  const int ra = rankOf(a), rb = rankOf(b);
  return ra < rb ? NSOrderedAscending : ra > rb ? NSOrderedDescending : NSOrderedSame;
}

void CocoaTreeBackend::raiseFloating(NativeNode &parent, NativeNode &kid) {
  NSView *into = kid.outer.superview;
  NSArray<NSView *> *subviews = into.subviews;
  const NSUInteger mine = [subviews indexOfObjectIdenticalTo:kid.outer];
  for (NativeNode *sibling : parent.kids) {
    if (sibling->floating || !sibling->outer || sibling->outer.superview != into) continue;
    if ([subviews indexOfObjectIdenticalTo:sibling->outer] > mine) {
      [into addSubview:kid.outer positioned:NSWindowAbove relativeTo:nil];
      return;
    }
  }
}

void CocoaTreeBackend::orderRootSubviews() {
  RankMap rank;
  int next = 0;
  for (NativeNode *kid : root_.kids)
    if (!kid->floating && kid->outer) rank[(__bridge const void *)kid->outer] = next++;
  std::function<void(NativeNode &)> walk = [&](NativeNode &parent) {
    for (NativeNode *kid : parent.kids) {
      if (kid->floating && kid->outer) {
        if (kid->outer.superview == rootView_) rank[(__bridge const void *)kid->outer] = next++;
        else raiseFloating(parent, *kid);
      }
      walk(*kid);
    }
  };
  walk(root_);
  bool sorted = true;
  int last = -1;
  for (NSView *view in rootView_.subviews) {
    auto it = rank.find((__bridge const void *)view);
    const int r = it == rank.end() ? -1 : it->second;
    if (r < last) sorted = false;
    last = std::max(last, r);
  }
  if (sorted) return;
  [rootView_ sortSubviewsUsingFunction:compareRank context:&rank];
}

void CocoaTreeBackend::resolvePendingFocus() {
  for (auto it = pendingFocus_.begin(); it != pendingFocus_.end();) {
    auto found = byId_.find(it->id);
    NSView *view = found != byId_.end() ? (found->second->textView ?: found->second->field ?: found->second->widget) : nil;
    if (view && view.window) {
      [window_ makeFirstResponder:view];
      it = pendingFocus_.erase(it);
    } else if (++it->framesWaited > 10) {
      it = pendingFocus_.erase(it);
    } else {
      ++it;
    }
  }
}

void CocoaTreeBackend::resolvePendingScrolls() {
  const auto now = std::chrono::steady_clock::now();
  for (auto it = pendingScrolls_.begin(); it != pendingScrolls_.end();) {
    const NativeScrollRequest &req = it->request;
    if (now - it->requestedAt < kScrollSettleTime) {
      ++it;
      continue;
    }
    bool resolved = false;
    auto container = byId_.find(req.containerId);
    if (container != byId_.end() && container->second->scroll) {
      NativeNode &c = *container->second;
      NSScrollView *scroll = c.scroll;
      const NSPoint at = scroll.contentView.bounds.origin;
      resolved = true;
      switch (req.kind) {
      case NativeScrollRequest::Kind::Bottom:
        scrollTo(scroll, NSMakePoint(at.x, kUnbounded));
        c.stickyAtBottom = true;
        break;
      case NativeScrollRequest::Kind::Top:
        scrollTo(scroll, NSMakePoint(at.x, 0));
        break;
      case NativeScrollRequest::Kind::Left:
        scrollTo(scroll, NSMakePoint(0, at.y));
        break;
      case NativeScrollRequest::Kind::Right:
        scrollTo(scroll, NSMakePoint(kUnbounded, at.y));
        break;
      case NativeScrollRequest::Kind::Offset:
        scrollTo(scroll, NSMakePoint(req.x, req.y));
        break;
      case NativeScrollRequest::Kind::Element: {
        auto element = byId_.find(req.elementId);
        if (element == byId_.end() || !element->second->outer) {
          resolved = false;
          break;
        }
        const NSRect r = [element->second->outer convertRect:element->second->outer.bounds toView:c.content];
        scrollTo(scroll, NSMakePoint(r.origin.x - req.paddingLeft, r.origin.y - req.paddingTop));
        break;
      }
      }
    }
    if (resolved) {
      it = pendingScrolls_.erase(it);
    } else if (now - it->requestedAt > kScrollRequestTimeout) {
      std::fprintf(stderr, "[n8v] scroll request for container '%s' timed out (container or target element id not found)\n", req.containerId.c_str());
      it = pendingScrolls_.erase(it);
    } else {
      ++it;
    }
  }
}

} // namespace

bool cocoaAvailable() {
  NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
  return session != nil;
}

std::unique_ptr<Backend> makeCocoaTreeBackend() { return std::make_unique<CocoaTreeBackend>(); }

} // namespace n8v::detail
