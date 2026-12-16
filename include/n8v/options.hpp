#pragma once

#include <n8v/types.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace n8v {

struct FlexOptions {
  Direction direction = Direction::Horizontal;
  uint16_t gap = 0;
  Padding padding = {};
  Align hAlign = Align::Start;
  Align vAlign = Align::Start;
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  bool clipHorizontal = false;
  bool clipVertical = false;
  std::string_view id = {};
  bool stickToBottom = false;
  /** Invoked once when the pointer enters or leaves this element, with the new hover state. Requires `.id`. */
  std::function<void(bool)> onHover = {};
  /** Horizontal only: lay the children out in lines, starting a new one when the next doesn't fit. A backend that can't wrap (see `flexWrapSupported()`) keeps them on one line. */
  bool wrap = false;
};

struct PanelOptions {
  PanelRole role = PanelRole::Card;
  Direction direction = Direction::Vertical;
  uint16_t gap = 0;
  Align hAlign = Align::Start;
  Align vAlign = Align::Start;
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  bool clipHorizontal = false;
  bool clipVertical = false;
  std::string_view id = {};
  /** A colored bar down the left edge, like a chat embed's. A zero alpha (the default) means none. */
  Color accent = {0, 0, 0, 0};
  /** The space between the panel's edge and its contents. Unset means the style's own padding for the role. */
  std::optional<Padding> padding = std::nullopt;
};

struct TextOptions {
  bool bold = false;
  bool italic = false;
  bool strikethrough = false;
  /** Secondary text: smaller than normal, by whatever the style considers small. */
  bool small = false;
  /** Secondary text: fainter than normal, by whatever the style considers dimmed. Combine with `small` for captions. */
  bool darken = false;
  /** Jumbo text, a few times the normal size, for things like a message that is only emoji. */
  bool large = false;
  /** If non-empty, the text is painted as a link (color + underline) to this URL and opens it on
      click - ignored if onClick is set. */
  std::string_view url = {};
  /** If set, the text is painted as a link (color + underline) and this fires on click instead of
      opening `url`. Takes priority over `url` if both are set. */
  std::function<void()> onClick = nullptr;
  /** With onClick, the text stays clickable but keeps its own look (color, no underline) instead of being painted as a link. */
  bool clickUnstyled = false;
  /** Lets the user select the text with the mouse and copy it. Backends that can't select (e.g. a terminal, which has its own selection) ignore it. */
  bool selectable = false;
  /** Ignored by style families that pick their own color (e.g. links). */
  Color color = {0, 0, 0, 255};
};

/** What badges called their named colors; they are the same as any other theme color now. */
using BadgeColor = NamedColor;

struct ButtonOptions {
  ButtonStyle style = ButtonStyle::Secondary;
  /** Fires on press, not release. */
  std::function<void()> onClick = nullptr;
  std::string icon;
  IconVariant iconVariant = IconVariant::Outline;
  IconPosition iconPosition = IconPosition::Leading;
  std::string_view id = {};
  std::string image = {};
  int imageHeight = 0;
  /**
   * The rest is for a button inside a sidebar(), where it is a row that can be clicked but never selected, set out like a page (`icon` or `image`,
   * the label as its name) and with these. Such a button doesn't count among the sidebar's pages, so it leaves its `selected` alone. Give it an `id`
   * to keep it the same row while others come and go. Backends without a native sidebar list may not draw it.
   */
  bool notify = false;
  std::string_view badge = {};
  BadgeColor badgeColor = BadgeColor::Default;
  Rounding imageRounding = Rounding::styleDefault();
  float indent = 0.0f;
};

struct CheckboxOptions {
  bool *checked = nullptr;
  std::function<void(bool)> onChange = nullptr;
  std::string_view id = {};
};

/** A button that stays pressed while `*checked` is true. Draw it with toggleButton(). */
struct ToggleButtonOptions {
  /** Flipped on every click. Required. */
  bool *checked = nullptr;
  std::function<void(bool)> onChange = nullptr;
  ButtonStyle style = ButtonStyle::Secondary;
  std::string icon;
  IconVariant iconVariant = IconVariant::Outline;
  IconPosition iconPosition = IconPosition::Leading;
  std::string_view id = {};
  std::string image = {};
  int imageHeight = 0;
};

struct ToggleOptions {
  bool *checked = nullptr;
  std::function<void(bool)> onChange = nullptr;
  std::string_view id = {};
};

struct RadioOptions {
  /** Shared by every radio button in the same group - selecting one sets *selected to its value. */
  int *selected = nullptr;
  int value = 0;
  std::function<void(int)> onChange = nullptr;
  std::string_view id = {};
};

struct TabsOptions {
  /** One label per tab. */
  std::vector<std::string> items;
  /** The chosen tab; updated when one is clicked. */
  int *selected = nullptr;
  std::function<void(int)> onChange = nullptr;
  std::string_view id = {};
};

enum class Key {
  Up,
  Down,
  Escape,
};

struct KeyMods {
  bool shift = false;
  bool ctrl = false;
  bool alt = false;
};

struct EntryOptions {
  std::string *value = nullptr;
  std::string_view placeholder = {};
  bool password = false;
  std::function<void(std::string_view)> onChange = nullptr;
  std::function<void()> onSubmit = nullptr;
  std::string_view id = {};
  bool multiline = false;
  SubmitMode submitMode = SubmitMode::Enter;
  uint16_t minLines = 3;
  uint16_t maxLines = 0;
  /** GTK4 Only. */
  bool matchEntryStyle = false;
  std::function<bool(Key, KeyMods)> onKey = nullptr;
  std::function<void(const std::vector<std::string> &)> onPasteFiles = nullptr;
};

struct DropdownOptions {
  std::vector<std::string_view> items = {};
  /** Index into `items`. Out of range (including untouched -1) shows `placeholder`. */
  int *selected = nullptr;
  std::string_view placeholder = {};
  std::function<void(int)> onChange = nullptr;
  std::string_view id = {};
};

struct SliderOptions {
  float *value = nullptr;
  float min = 0.0f;
  float max = 1.0f;
  std::function<void(float)> onChange = nullptr;
  std::string_view id = {};
};

enum class ImageSource {
  Path,
  Bundle,
  Encoded,
  Rgba,
};

enum class ImageFit {
  /** The image fills the box given by width and height. */
  Stretch,
  /** Keeps the image's proportions: width and height (where fixed) are limits, and the image takes the largest size with its own proportions that fits in them. The space it takes is the size it is drawn at. */
  Contain,
};

struct ImageOptions {
  ImageSource source = ImageSource::Path;
  std::string path;
  const uint8_t *encodedData = nullptr;
  size_t encodedSize = 0;
  const uint8_t *pixels = nullptr;
  int pixelWidth = 0;
  int pixelHeight = 0;
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  Rounding rounding = Rounding::styleDefault();
  /** Makes the image clickable when set. */
  std::function<void()> onClick = nullptr;
  /** Like onClick, but told where in the image it was clicked: x and y each run from 0 (left/top) to 1 (right/bottom). Used instead of onClick where the toolkit knows the spot; elsewhere it is called for the middle. */
  std::function<void(float x, float y)> onClickAt = nullptr;
  /** Pinch (trackpad or touch) and Ctrl+wheel zoom over the image, where the toolkit has them. `factor` is the change since the last call (above 1 zooms in); x and y are where it is centered, 0 to 1. */
  std::function<void(float factor, float x, float y)> onZoom = nullptr;
  /** Dragging over the image, for panning: the change in position since the last call, in pixels (x right, y down). Where the toolkit can drag, a drag is not also a click. */
  std::function<void(float dx, float dy)> onDrag = nullptr;
  ImageFit fit = ImageFit::Stretch;
  /** With ImageFit::Contain, lets the image grow past its own size to fill the limits; otherwise it only shrinks. */
  bool upscale = false;
};

struct VideoOptions {
  /** A file path, or a URL (anything with a scheme, like https://). */
  std::string source;
  /** Videos have no size of their own here, so a size is needed. Fit means 480x270. */
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  Rounding rounding = Rounding::styleDefault();
  bool autoplay = false;
  bool loop = false;
  bool muted = false;
  bool controls = true;
  /**
   * Keeps the player across frames when the tree around it changes, even when the video moves to a different parent (into a
   * fullscreen layout, say): a video with the same id as one that was just removed carries on from where it was.
   */
  std::string id;
  /**
   * Adds a fullscreen button to the controls and calls this when it is pressed, with true to enter fullscreen and false to
   * leave it. n8v changes nothing itself: the application decides what fullscreen means for its layout (and what to overlay).
   * Without this there is no fullscreen button.
   */
  std::function<void(bool)> fullscreen = nullptr;
  /** Whether the application is showing this video fullscreen right now, so the button offers the right action and icon. */
  bool isFullscreen = false;
};

struct AudioOptions {
  /** A file path, or a URL (anything with a scheme, like https://). */
  std::string source;
  /** A player bar: play/pause, a seek bar and the time. Fit means 320 wide. */
  Sizing width = Sizing::fit();
  bool autoplay = false;
  bool loop = false;
  bool muted = false;
  /** Keeps the player (and its position) across frames when the tree around it changes. */
  std::string id;
};

struct DividerOptions {
  /** A zero alpha (the default) means the style's own divider color. */
  Color color = {0, 0, 0, 0};
  std::string_view id = {};
};

/** A small icon button in a sidebar's header, beside the title. */
struct SidebarButton {
  /** The icon's name, as for ButtonOptions. */
  std::string icon;
  /** Shown on hover. */
  std::string tooltip;
  std::function<void()> onClick = nullptr;
};

struct SidebarOptions {
  std::string_view title = {};
  int *selected = nullptr;
  std::function<void(int)> onChange = nullptr;
  Sizing width = Sizing::fixed(240.0f);
  /** 0 = style/backend default. Only affects backends with a resizable sidebar (e.g. GTK4/Adwaita). */
  float minWidth = 0.0f;
  /** 0 = unbounded. Only affects backends with a resizable sidebar (e.g. GTK4/Adwaita). */
  float maxWidth = 0.0f;
  /** Only affects backends with a native sidebar list (e.g. GTK4/Adwaita). */
  bool compact = false;
  /**
   * Makes the sidebar collapsible: an arrow button beside the title folds it to a narrow strip showing only each page's icon or
   * image (names become tooltips, badges are hidden). The initial state is read from this variable and every toggle is written
   * back to it, so it can be saved and restored. Backends with a native sidebar list (GTK4, Qt) only.
   */
  bool *collapsed = nullptr;
  std::function<void(bool)> onCollapse = nullptr;
  /**
   * Buttons in the header, one slot on each side of the title (neither shows while the sidebar is collapsed). The collapse arrow
   * of `collapsed` takes the right slot, so setting `rightButton` together with `collapsed` is an error: it is reported on stderr
   * and the button is not shown. (n8v has no exceptions to throw: this is called from inside toolkit callbacks.)
   */
  std::optional<SidebarButton> leftButton = std::nullopt;
  std::optional<SidebarButton> rightButton = std::nullopt;
};

struct PageOptions {
  std::string_view name = {};
  /** Mutually exclusive with `image`. */
  std::string_view icon = {};
  /** Mutually exclusive with `icon`. */
  std::string_view image = {};
  /** Only affects `.image`; ignored when `.icon` is used. */
  Rounding imageRounding = Rounding::styleDefault();
  /** How big `.image` is in the row, in pixels. 0 is the usual size, for a picture; a small one (about the height of the text) makes it sit in the line like an emoji. */
  float imageSize = 0.0f;
  /** Draws attention to the row: a marker on its left and an emphasised name. */
  bool notify = false;
  /** Short text shown in a pill on the right of the row (e.g. a count). Empty shows nothing. */
  std::string_view badge = {};
  BadgeColor badgeColor = BadgeColor::Default;
  /**
   * Names the page, so it stays the same page when others around it come and go. Without one, pages are told apart by their order: a page
   * inserted above takes over what the ones below showed, content and scroll position included. Unique among the sidebar's pages.
   */
  std::string_view id = {};
  /** Extra space before the row's content, in pixels, to set it in under the rows above (a server inside a folder, say). Not every backend draws it. */
  float indent = 0.0f;
};

struct LinkStyle {
  Color foreground = {0, 0, 0, 0};
  Color background = {0, 0, 0, 0};
  bool bold = false;
  /** Keeps the link clickable. A styled link is otherwise plain text, which suits mentions. */
  bool clickable = false;
};

struct DocumentOptions {
  std::string_view markdown = {};
  Sizing width = Sizing::grow();
  Sizing height = Sizing::grow();
  std::string_view id = {};
  std::function<std::optional<LinkStyle>(std::string_view url)> linkStyle = nullptr;
  std::function<std::string(std::string_view src)> imageResolver = nullptr;
};

/**
 * Layers a child over the currently-open element without affecting its size or the position of its other children
 */
struct FloatingOptions {
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  AttachPoint elementAttachPoint = AttachPoint::RightTop;
  AttachPoint parentAttachPoint = AttachPoint::RightTop;
  float offsetX = 0.0f;
  float offsetY = 0.0f;
  bool opaque = false;
  std::function<void()> onDismiss = nullptr;
  bool keepOnScreen = false;
  float screenMargin = 0.0f;
  std::string_view id = {};
};

/**
 * A titled card centred over the window, above a dimmed backdrop that blocks the rest of the UI until it is closed. It is a layer in
 * the same window (not a window of its own), so it works on every backend. Draw it only while it should be open.
 */
struct ModalOptions {
  std::string_view title = {};
  Sizing width = Sizing::fixed(480.0f);
  Sizing height = Sizing::fit();
  /** Fired by Escape, a click on the dimmed area and the close button: stop drawing the modal in answer. */
  std::function<void()> onClose = nullptr;
  std::string_view id = {};
};

enum class PopoverSide { Below, Above, Right, Left };

struct PopoverOptions {
  PopoverSide side = PopoverSide::Below;
  bool alignEnd = false;
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  float gap = 8.0f;
  float screenMargin = 12.0f;
  std::function<void()> onDismiss = nullptr;
  std::string_view id = {};
};

struct IconOptions {
  std::string name;
  IconVariant variant = IconVariant::Outline;
  Sizing width = Sizing::fit();
  Sizing height = Sizing::fit();
  /** Zero-alpha (default) means "use default icon tint". */
  Color tint = {0, 0, 0, 0};
};

struct FileFilter {
  std::string name;
  std::vector<std::string> patterns;
};

struct FileDialogOptions {
  std::string title = {};
  /** Directory the dialog starts in. */
  std::string initialDir = {};
  /** Pre-filled file name (save dialogs only). */
  std::string defaultName = {};
  /** The first filter is selected initially. Empty means all files. */
  std::vector<FileFilter> filters = {};
  /** Allow selecting several files/folders (open dialogs only). */
  bool multiple = false;
};

enum class MessageKind {
  Info,
  Warning,
  Error,
};

struct MessageButton {
  std::string label;
  /** Styled as a destructive action (e.g. red) where the toolkit supports it. */
  bool destructive = false;

  MessageButton(std::string label, bool destructive = false) : label(std::move(label)), destructive(destructive) {}
  MessageButton(const char *label, bool destructive = false) : label(label), destructive(destructive) {}
};

enum class NotificationUrgency { Low, Normal, Critical };

struct NotificationOptions {
  std::string title;
  std::string body;
  /** The path of an image file to show with it (not a URL). */
  std::string icon;
  /** Notifications with the same id replace each other (one per conversation, say); closeNotification(id) takes it back. */
  std::string id;
  NotificationUrgency urgency = NotificationUrgency::Normal;
  /** Shown without a sound, where the system lets it be. */
  bool silent = false;
  /** Called when the user activates the notification (not when it is dismissed or expires). */
  std::function<void()> onClick = nullptr;
};

struct MessageDialogOptions {
  std::string title = {};
  std::string message = {};
  MessageKind kind = MessageKind::Info;
  /** The first is the default. Empty shows a single "OK". */
  std::vector<MessageButton> buttons = {};
};

} // namespace n8v
