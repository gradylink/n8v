#ifndef N8V_C_H
#define N8V_C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define N8V_API __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define N8V_API __attribute__((visibility("default")))
#else
#define N8V_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum n8v_direction {
  N8V_DIRECTION_HORIZONTAL,
  N8V_DIRECTION_VERTICAL,
} n8v_direction;

typedef enum n8v_align {
  N8V_ALIGN_START,
  N8V_ALIGN_CENTER,
  N8V_ALIGN_END,
} n8v_align;

typedef enum n8v_button_style {
  N8V_BUTTON_STYLE_SECONDARY,
  N8V_BUTTON_STYLE_PRIMARY,
  N8V_BUTTON_STYLE_GHOST,
} n8v_button_style;

typedef enum n8v_panel_role {
  N8V_PANEL_ROLE_CARD,
  N8V_PANEL_ROLE_LIST_ITEM,
} n8v_panel_role;

typedef enum n8v_sizing_mode {
  N8V_SIZING_FIT,
  N8V_SIZING_GROW,
  N8V_SIZING_FIXED,
  N8V_SIZING_PERCENT,
} n8v_sizing_mode;

typedef enum n8v_style_family {
  N8V_STYLE_FAMILY_PLAIN,
  N8V_STYLE_FAMILY_MATERIAL,
  N8V_STYLE_FAMILY_CUPERTINO,
  N8V_STYLE_FAMILY_FLUENT,
  N8V_STYLE_FAMILY_CUSTOM,
} n8v_style_family;

typedef enum n8v_font_family {
  N8V_FONT_FAMILY_DEJAVU_SANS,
  N8V_FONT_FAMILY_ROBOTO,
  N8V_FONT_FAMILY_INTER,
  N8V_FONT_FAMILY_SELAWIK,
} n8v_font_family;

typedef struct n8v_sizing {
  n8v_sizing_mode mode;
  float value;
  float min;
  float max;
} n8v_sizing;

static inline n8v_sizing n8v_sizing_fit(float min, float max) {
  n8v_sizing s;
  s.mode = N8V_SIZING_FIT;
  s.value = 0.0f;
  s.min = min;
  s.max = max;
  return s;
}

static inline n8v_sizing n8v_sizing_grow(float min, float max) {
  n8v_sizing s;
  s.mode = N8V_SIZING_GROW;
  s.value = 0.0f;
  s.min = min;
  s.max = max;
  return s;
}

static inline n8v_sizing n8v_sizing_fixed(float pixels) {
  n8v_sizing s;
  s.mode = N8V_SIZING_FIXED;
  s.value = pixels;
  s.min = 0.0f;
  s.max = 0.0f;
  return s;
}

static inline n8v_sizing n8v_sizing_percent(float fraction) {
  n8v_sizing s;
  s.mode = N8V_SIZING_PERCENT;
  s.value = fraction;
  s.min = 0.0f;
  s.max = 0.0f;
  return s;
}

typedef struct n8v_color {
  float r, g, b, a;
} n8v_color;

typedef struct n8v_padding {
  uint16_t left, right, top, bottom;
} n8v_padding;

typedef struct n8v_corner_radius {
  float top_left, top_right, bottom_left, bottom_right;
} n8v_corner_radius;

typedef enum n8v_rounding_mode {
  N8V_ROUNDING_STYLE_DEFAULT,
  N8V_ROUNDING_NONE,
  N8V_ROUNDING_FIXED,
} n8v_rounding_mode;

typedef struct n8v_rounding {
  n8v_rounding_mode mode;
  n8v_corner_radius radius; /** FIXED only */
} n8v_rounding;

static inline n8v_rounding n8v_rounding_style_default(void) {
  n8v_rounding r;
  r.mode = N8V_ROUNDING_STYLE_DEFAULT;
  r.radius.top_left = 0.0f;
  r.radius.top_right = 0.0f;
  r.radius.bottom_left = 0.0f;
  r.radius.bottom_right = 0.0f;
  return r;
}

static inline n8v_rounding n8v_rounding_none(void) {
  n8v_rounding r = n8v_rounding_style_default();
  r.mode = N8V_ROUNDING_NONE;
  return r;
}

static inline n8v_rounding n8v_rounding_fixed(float top_left, float top_right, float bottom_left, float bottom_right) {
  n8v_rounding r;
  r.mode = N8V_ROUNDING_FIXED;
  r.radius.top_left = top_left;
  r.radius.top_right = top_right;
  r.radius.bottom_left = bottom_left;
  r.radius.bottom_right = bottom_right;
  return r;
}

typedef struct n8v_string_buf {
  char *data;
  size_t length;
  size_t capacity;
} n8v_string_buf;

N8V_API void n8v_string_buf_init(n8v_string_buf *buf);
N8V_API void n8v_string_buf_free(n8v_string_buf *buf);
N8V_API const char *n8v_string_buf_cstr(const n8v_string_buf *buf);

typedef void (*n8v_click_fn)(void *userdata);
/** A position inside an element, each axis from 0 (left/top) to 1 (right/bottom). */
typedef void (*n8v_point_fn)(float x, float y, void *userdata);
/** A zoom gesture: `factor` is the change since the last call (above 1 zooms in), around the point (x, y) of the element, each axis from 0 to 1. */
typedef void (*n8v_zoom_fn)(float factor, float x, float y, void *userdata);
typedef void (*n8v_bool_change_fn)(bool value, void *userdata);
typedef void (*n8v_int_change_fn)(int value, void *userdata);
typedef void (*n8v_text_change_fn)(const char *text, size_t length, void *userdata);
typedef void (*n8v_float_change_fn)(float value, void *userdata);

typedef struct n8v_flex_options {
  n8v_direction direction;
  uint16_t gap;
  n8v_padding padding;
  n8v_align h_align;
  n8v_align v_align;
  n8v_sizing width;
  n8v_sizing height;
  bool clip_horizontal;
  bool clip_vertical;
  const char *id;
  bool stick_to_bottom;
  /** Fires on **both** hover enter/leave. Requires `id` to be set. */
  n8v_bool_change_fn on_hover;
  void *on_hover_userdata;
  /** Lay a horizontal flex's children out in lines, wrapping to a new one when the next doesn't fit. Only where `n8v_flex_wrap_supported()`. */
  bool wrap;
} n8v_flex_options;

/** Whether the active backend wraps flexes that ask for it (`wrap`); where it doesn't, the children stay on one line. */
N8V_API bool n8v_flex_wrap_supported(void);

/** Whether the pointer was over the element with this id as of the last completed frame. */
N8V_API bool n8v_is_hovered(const char *id);

typedef struct n8v_panel_options {
  n8v_panel_role role;
  n8v_direction direction;
  uint16_t gap;
  n8v_align h_align;
  n8v_align v_align;
  n8v_sizing width;
  n8v_sizing height;
  bool clip_horizontal;
  bool clip_vertical;
  const char *id;
  /** A colored bar down the panel's left edge (like a Discord embed). Alpha 0 means none. */
  n8v_color accent;
  /** Overrides the style's padding for this panel, if `has_padding`. */
  bool has_padding;
  n8v_padding padding;
} n8v_panel_options;

typedef struct n8v_text_options {
  bool bold;
  bool italic;
  bool strikethrough;
  /** Secondary text: smaller than normal, by whatever the style considers small. */
  bool small;
  /** Secondary text: fainter than normal, by whatever the style considers dimmed. */
  bool darken;
  /** Jumbo text, a few times the normal size, for things like a message that is only emoji. */
  bool large;
  const char *url;
  n8v_color color;
  /** If set, the text is painted as a link and this fires on click instead of opening `url` -
      takes priority over `url` if both are set. */
  n8v_click_fn on_click;
  void *on_click_userdata;
  /** With `on_click`, the text stays clickable but keeps its own look instead of being painted as a link. */
  bool click_unstyled;
} n8v_text_options;

typedef enum n8v_icon_variant {
  N8V_ICON_VARIANT_OUTLINE,
  N8V_ICON_VARIANT_FILLED,
} n8v_icon_variant;

typedef enum n8v_icon_position {
  N8V_ICON_POSITION_LEADING,
  N8V_ICON_POSITION_TRAILING,
} n8v_icon_position;

/** Named colors that follow the active theme where the toolkit has a palette. See n8v_color_theme. */
typedef enum n8v_named_color {
  N8V_NAMED_COLOR_DEFAULT,
  N8V_NAMED_COLOR_RED,
  N8V_NAMED_COLOR_ORANGE,
  N8V_NAMED_COLOR_YELLOW,
  N8V_NAMED_COLOR_GREEN,
  N8V_NAMED_COLOR_BLUE,
  N8V_NAMED_COLOR_PURPLE,
  N8V_NAMED_COLOR_PINK,
} n8v_named_color;

typedef struct n8v_button_options {
  n8v_button_style style;
  n8v_click_fn on_click;
  void *on_click_userdata;
  const char *icon;
  n8v_icon_variant icon_variant;
  n8v_icon_position icon_position;
  const char *id;
  /** If non-NULL the button is a toggle button: a click flips *checked (the caller's variable) and it is drawn
      pressed while true. `on_click` still fires on every click. */
  bool *checked;
  n8v_bool_change_fn on_change;
  void *on_change_userdata;
  const char *image;
  int image_height;
  /** The rest is for a button inside a sidebar, where it is a row that can be clicked but never selected, with the options a page has. */
  bool notify;
  const char *badge;
  n8v_named_color badge_color;
  n8v_rounding image_rounding;
  float indent;
} n8v_button_options;

typedef struct n8v_checkbox_options {
  bool *checked;
  n8v_bool_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_checkbox_options;

typedef struct n8v_toggle_options {
  bool *checked;
  n8v_bool_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_toggle_options;

typedef struct n8v_radio_options {
  int *selected;
  int value;
  n8v_int_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_radio_options;

typedef enum n8v_submit_mode {
  N8V_SUBMIT_ON_ENTER,
  N8V_SUBMIT_ON_CTRL_ENTER,
} n8v_submit_mode;

// TODO: support more keys
typedef enum n8v_key {
  N8V_KEY_UP,
  N8V_KEY_DOWN,
  N8V_KEY_ESCAPE,
} n8v_key;

#define N8V_MOD_SHIFT 1u
#define N8V_MOD_CTRL 2u
#define N8V_MOD_ALT 4u

/** Return true if the key was handled, which stops the entry acting on it. `mods` is a combination of N8V_MOD_*. */
typedef bool (*n8v_key_fn)(n8v_key key, unsigned mods, void *userdata);

typedef void (*n8v_paste_files_fn)(const char *const *paths, size_t count, void *userdata);

typedef struct n8v_entry_options {
  n8v_string_buf *value;
  const char *placeholder;
  bool password;
  n8v_text_change_fn on_change;
  void *on_change_userdata;
  n8v_click_fn on_submit;
  void *on_submit_userdata;
  const char *id;
  bool multiline;
  n8v_submit_mode submit_mode;
  uint16_t min_lines;
  uint16_t max_lines;
  /** GTK4 Only. */
  bool match_entry_style;
  /** Multiline entries only, so far, and not in every backend. */
  n8v_key_fn on_key;
  void *on_key_userdata;
  /** Multiline entries only, so far, and not in every backend. */
  n8v_paste_files_fn on_paste_files;
  void *on_paste_files_userdata;
} n8v_entry_options;

typedef struct n8v_dropdown_options {
  const char *const *items;
  size_t item_count;
  int *selected; /** out of range shows placeholder */
  const char *placeholder;
  n8v_int_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_dropdown_options;

/** A row of tabs (a native tab bar where the backend has one). `selected` is the chosen tab; the caller draws its content. */
typedef struct n8v_tabs_options {
  const char *const *items;
  size_t item_count;
  int *selected;
  n8v_int_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_tabs_options;

typedef struct n8v_slider_options {
  float *value;
  float min;
  float max;
  n8v_float_change_fn on_change;
  void *on_change_userdata;
  const char *id;
} n8v_slider_options;

typedef enum n8v_image_source_kind {
  N8V_IMAGE_SOURCE_PATH,
  N8V_IMAGE_SOURCE_BUNDLE,
  N8V_IMAGE_SOURCE_ENCODED,
  N8V_IMAGE_SOURCE_RGBA,
} n8v_image_source_kind;

typedef enum n8v_image_fit {
  /** The image fills the box given by width and height (the default). */
  N8V_IMAGE_FIT_STRETCH,
  /** Keeps the image's proportions: the box becomes the largest one with them that fits within width and height. */
  N8V_IMAGE_FIT_CONTAIN,
} n8v_image_fit;

typedef struct n8v_image_options {
  n8v_image_source_kind source_kind;
  const char *path;
  const uint8_t *encoded_data;
  size_t encoded_size;
  const uint8_t *pixels;
  int pixel_width;
  int pixel_height;
  n8v_sizing width;
  n8v_sizing height;
  n8v_rounding rounding;
  /** Makes the image clickable when set. */
  n8v_click_fn on_click;
  void *on_click_userdata;
  /** Like on_click, but told where in the image it was clicked. Wins over on_click where the toolkit can say where. */
  n8v_point_fn on_click_at;
  void *on_click_at_userdata;
  /** Pinch (trackpad or touch) and Ctrl+wheel zooming over the image, where the toolkit has them. */
  n8v_zoom_fn on_zoom;
  void *on_zoom_userdata;
  /** Dragging over the image, with the change in position since the last call in pixels (x right, y down), for panning. Where the toolkit can drag, a drag is not also a click. */
  n8v_point_fn on_drag;
  void *on_drag_userdata;
  /** How width and height are used: see n8v_image_fit. */
  n8v_image_fit fit;
  /** With N8V_IMAGE_FIT_CONTAIN, lets the image grow past its own size to fill the box; otherwise it only shrinks. */
  bool upscale;
} n8v_image_options;

typedef struct n8v_video_options {
  /** A file path, or a URL (anything with a scheme, like https://). */
  const char *source;
  n8v_sizing width;
  n8v_sizing height;
  n8v_rounding rounding;
  bool autoplay;
  bool loop;
  bool muted;
  /** Show play/pause and a seek bar. */
  bool controls;
  const char *id;
  /**
   * Adds a fullscreen button to the controls and calls this when it is pressed, with true to enter fullscreen and false to
   * leave it. n8v changes nothing itself: the application decides what fullscreen means for its layout (and what to overlay).
   * Without this there is no fullscreen button.
   */
  n8v_bool_change_fn on_fullscreen;
  void *on_fullscreen_userdata;
  /** Whether the application is showing this video fullscreen right now, so the button offers the right action and icon. */
  bool is_fullscreen;
} n8v_video_options;

typedef struct n8v_audio_options {
  /** A file path, or a URL (anything with a scheme, like https://). */
  const char *source;
  /** A player bar: play/pause, a seek bar and the time. Fit means 320 wide. */
  n8v_sizing width;
  bool autoplay;
  bool loop;
  bool muted;
  const char *id;
} n8v_audio_options;

typedef struct n8v_divider_options {
  /** A zero alpha (the default) means the style's own divider color. */
  n8v_color color;
  const char *id;
} n8v_divider_options;

typedef bool (*n8v_image_bundle_lookup_fn)(const char *virtual_path, const void **out_data, size_t *out_size, void *userdata);

typedef struct n8v_icon_options {
  const char *name;
  n8v_icon_variant variant;
  n8v_sizing width;
  n8v_sizing height;
  n8v_color tint;
} n8v_icon_options;

/** A small icon button in a sidebar's header, beside the title. An empty `icon` means the slot is unused. */
typedef struct n8v_sidebar_button {
  const char *icon;
  /** Shown on hover; may be NULL. */
  const char *tooltip;
  n8v_click_fn on_click;
  void *on_click_userdata;
} n8v_sidebar_button;

typedef struct n8v_sidebar_options {
  const char *title;
  int *selected;
  n8v_int_change_fn on_change;
  void *on_change_userdata;
  n8v_sizing width;
  float min_width;
  float max_width;
  bool compact;
  /** If non-NULL the sidebar is collapsible: an arrow button next to the title folds it to a narrow strip showing only each page's
      icon or image (names become tooltips, badges are hidden). The initial state is read from *collapsed and every toggle is
      written back to it, so the caller can persist it. */
  bool *collapsed;
  n8v_bool_change_fn on_collapse;
  void *on_collapse_userdata;
  /** The header has a slot on each side of the title. The collapse arrow takes the right one, so `right_button` together with
      `collapsed` is an error (reported on stderr; the button is dropped). Neither shows while the sidebar is collapsed. */
  n8v_sidebar_button left_button;
  n8v_sidebar_button right_button;
} n8v_sidebar_options;

typedef struct n8v_link_style {
  n8v_color foreground;
  n8v_color background;
  bool bold;
  /** Keeps the link clickable (a styled link is otherwise plain text). */
  bool clickable;
} n8v_link_style;

typedef bool (*n8v_link_style_fn)(const char *url, n8v_link_style *out, void *userdata);

typedef const char *(*n8v_image_resolve_fn)(const char *src, void *userdata);

typedef struct n8v_document_options {
  const char *markdown;
  n8v_sizing width;
  n8v_sizing height;
  const char *id;
  n8v_link_style_fn link_style;
  void *link_style_userdata;
  n8v_image_resolve_fn image_resolver;
  void *image_resolver_userdata;
  const char *image_state;
} n8v_document_options;

typedef enum n8v_attach_point {
  N8V_ATTACH_POINT_LEFT_TOP,
  N8V_ATTACH_POINT_LEFT_CENTER,
  N8V_ATTACH_POINT_LEFT_BOTTOM,
  N8V_ATTACH_POINT_CENTER_TOP,
  N8V_ATTACH_POINT_CENTER_CENTER,
  N8V_ATTACH_POINT_CENTER_BOTTOM,
  N8V_ATTACH_POINT_RIGHT_TOP,
  N8V_ATTACH_POINT_RIGHT_CENTER,
  N8V_ATTACH_POINT_RIGHT_BOTTOM,
} n8v_attach_point;

typedef struct n8v_floating_options {
  n8v_sizing width;
  n8v_sizing height;
  n8v_attach_point element_attach_point;
  n8v_attach_point parent_attach_point;
  float offset_x;
  float offset_y;
  bool opaque;
  const char *id;
  n8v_click_fn on_dismiss;
  void *on_dismiss_userdata;
  bool keep_on_screen;
  float screen_margin;
  /** Paints the floating element in a translucent dark and keeps pointer input from reaching what is below it (a modal's backdrop).
      Meant for n8v_open_modal; not every renderer can do it (the terminal one cannot). */
  bool scrim;
} n8v_floating_options;

/** Opens a floating child of the currently-open element; it layers on top without affecting
    that element's size or the position of its other children. Must be paired with
    n8v_close_floating(). */
N8V_API void n8v_open_floating(n8v_floating_options options);
N8V_API void n8v_close_floating(void);

typedef struct n8v_modal_options {
  const char *title;
  n8v_sizing width;
  n8v_sizing height;
  /** Fired by Escape, a click on the dimmed area outside it, and its close button. The caller stops drawing the modal in answer. */
  n8v_click_fn on_close;
  void *on_close_userdata;
  const char *id;
} n8v_modal_options;

/** Opens a modal: a titled card centred over the whole window, over a dimmed backdrop that blocks the rest of the UI until it is
    closed. It is a layer in the same window, not a window of its own, so it works wherever n8v does. Draw it only while it should
    be open. It is placed at the top of the window wherever in the tree it is opened. Must be paired with n8v_close_modal(). */
N8V_API void n8v_open_modal(n8v_modal_options options);
N8V_API void n8v_close_modal(void);

typedef enum n8v_popover_side {
  N8V_POPOVER_SIDE_BELOW,
  N8V_POPOVER_SIDE_ABOVE,
  N8V_POPOVER_SIDE_RIGHT,
  N8V_POPOVER_SIDE_LEFT,
} n8v_popover_side;

typedef struct n8v_popover_options {
  n8v_popover_side side;
  bool align_end;
  n8v_sizing width;
  n8v_sizing height;
  float gap;
  float screen_margin;
  n8v_click_fn on_dismiss;
  void *on_dismiss_userdata;
  const char *id;
} n8v_popover_options;

N8V_API void n8v_open_popover(n8v_popover_options options);
N8V_API void n8v_close_popover(void);



/** The old name, from when only badges had them. */
typedef n8v_named_color n8v_badge_color;
#define N8V_BADGE_COLOR_DEFAULT N8V_NAMED_COLOR_DEFAULT
#define N8V_BADGE_COLOR_RED N8V_NAMED_COLOR_RED
#define N8V_BADGE_COLOR_ORANGE N8V_NAMED_COLOR_ORANGE
#define N8V_BADGE_COLOR_YELLOW N8V_NAMED_COLOR_YELLOW
#define N8V_BADGE_COLOR_GREEN N8V_NAMED_COLOR_GREEN
#define N8V_BADGE_COLOR_BLUE N8V_NAMED_COLOR_BLUE
#define N8V_BADGE_COLOR_PURPLE N8V_NAMED_COLOR_PURPLE
#define N8V_BADGE_COLOR_PINK N8V_NAMED_COLOR_PINK

/** A color that follows the theme, usable anywhere an n8v_color is: a negative alpha with the name in `r`. */
static inline n8v_color n8v_color_theme(n8v_named_color name) {
  n8v_color c = {(float)name, 0.0f, 0.0f, -1.0f};
  return c;
}

typedef struct n8v_page_options {
  const char *name;
  const char *icon;
  const char *image;
  n8v_rounding image_rounding;
  /** Draws attention to the row: a marker on its left and an emphasised name. */
  bool notify;
  /** Short text shown in a pill on the right of the row (e.g. a count). NULL or empty shows nothing. */
  const char *badge;
  n8v_badge_color badge_color;
  /** Size of `image` in pixels; 0 for the usual size. Added last so bindings that zero the struct keep working. */
  float image_size;
  /** Names the page, so it stays the same page when the others around it come and go (without one, pages are told apart by their order,
      and a page inserted above takes over what the ones below showed: their content and scroll position). Unique among the sidebar's
      pages. May be NULL. */
  const char *id;
  /** Extra space before the row's content, in pixels, to set it in under the rows above (a server inside a folder, say). Not every
      backend draws it. */
  float indent;
  /** Makes the row an action: it looks like a page (and takes the same options) but it is never opened or selected, and it doesn't count
      in the numbering of the sidebar's pages. Clicking it calls `on_click`. This is what a button inside a sidebar becomes. */
  bool action;
  n8v_click_fn on_click;
  void *on_click_userdata;
} n8v_page_options;

typedef struct n8v_button_paint {
  n8v_color background;
  n8v_color text_color;
  n8v_corner_radius corner_radius;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
  float transition_seconds;
} n8v_button_paint;

typedef struct n8v_text_paint {
  n8v_color color;
  n8v_font_family font;
  uint16_t font_size;
} n8v_text_paint;

typedef struct n8v_checkbox_paint {
  n8v_color background;
  n8v_color border_color;
  float border_width;
  n8v_color check_color;
  n8v_corner_radius corner_radius;
  float indicator_size;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
  float transition_seconds;
  /** 0 = always (as `check_color` says), 1 = never, 2 = only while checked. */
  int check_mark;
} n8v_checkbox_paint;

typedef struct n8v_radio_paint {
  n8v_color background;
  n8v_color border_color;
  float border_width;
  n8v_color dot_color;
  float indicator_size;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
  float transition_seconds;
} n8v_radio_paint;

typedef struct n8v_toggle_paint {
  n8v_color track_on_color;
  n8v_color track_off_color;
  n8v_color track_border_color;
  float track_border_width;
  n8v_color knob_on_color;
  n8v_color knob_off_color;
  n8v_color knob_glyph_color;
  bool show_glyph_when_on;
  float track_width;
  float track_height;
  float knob_size_off;
  float knob_size_on;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
  float transition_seconds;
} n8v_toggle_paint;

typedef struct n8v_entry_paint {
  n8v_color background;
  n8v_color text_color;
  n8v_color placeholder_color;
  n8v_color border_color;
  float border_width;
  bool outlined;
  n8v_color label_color;
  uint16_t label_font_size;
  float transition_seconds;
  n8v_corner_radius corner_radius;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
} n8v_entry_paint;

typedef struct n8v_dropdown_paint {
  n8v_color background;
  n8v_color text_color;
  n8v_color placeholder_color;
  n8v_color popup_background;
  n8v_color item_hover_background;
  n8v_color item_selected_background;
  n8v_corner_radius corner_radius;
  n8v_padding padding;
  n8v_font_family font;
  uint16_t font_size;
  float transition_seconds;
  n8v_color label_color;
  uint16_t label_font_size;
  n8v_color indicator_color;
  float indicator_width;
} n8v_dropdown_paint;

typedef struct n8v_slider_paint {
  n8v_color track_color;
  n8v_color fill_color;
  n8v_color thumb_color;
  float track_height;
  float thumb_width;
  float thumb_height;
  n8v_color thumb_border_color;
  float thumb_border_width;
  float track_gap;
} n8v_slider_paint;

typedef struct n8v_image_paint {
  n8v_corner_radius corner_radius;
} n8v_image_paint;

typedef struct n8v_icon_paint {
  n8v_color tint;
  float default_size;
} n8v_icon_paint;

typedef struct n8v_sidebar_paint {
  n8v_color background;
  n8v_color border_color;
  float border_width;
  n8v_corner_radius corner_radius;
  n8v_padding padding;
  float row_gap;
  n8v_color row_background;
  n8v_color row_hover_background;
  n8v_color row_selected_background;
  n8v_color row_text_color;
  n8v_color row_selected_text_color;
  float row_corner_radius;
  n8v_padding row_padding;
} n8v_sidebar_paint;

typedef struct n8v_panel_paint {
  n8v_color background;
  n8v_color border_color;
  float border_width;
  n8v_corner_radius corner_radius;
  n8v_padding padding;
} n8v_panel_paint;

typedef n8v_button_paint (*n8v_paint_button_fn)(n8v_button_style style, bool hovered, bool pressed, void *userdata);
typedef n8v_text_paint (*n8v_paint_text_fn)(n8v_text_options options, void *userdata);
typedef n8v_checkbox_paint (*n8v_paint_checkbox_fn)(bool checked, bool hovered, bool pressed, void *userdata);
typedef n8v_radio_paint (*n8v_paint_radio_fn)(bool selected, bool hovered, bool pressed, void *userdata);
typedef n8v_toggle_paint (*n8v_paint_toggle_fn)(bool on, bool hovered, bool pressed, void *userdata);
typedef n8v_entry_paint (*n8v_paint_entry_fn)(bool focused, bool has_value, void *userdata);
typedef n8v_dropdown_paint (*n8v_paint_dropdown_fn)(bool open, bool has_selection, bool hovered, bool pressed, void *userdata);
typedef n8v_slider_paint (*n8v_paint_slider_fn)(bool hovered, bool pressed, void *userdata);
typedef n8v_image_paint (*n8v_paint_image_fn)(void *userdata);
typedef n8v_icon_paint (*n8v_paint_icon_fn)(void *userdata);
typedef n8v_sidebar_paint (*n8v_paint_sidebar_fn)(void *userdata);
typedef n8v_panel_paint (*n8v_paint_panel_fn)(n8v_panel_role role, bool hovered, bool pressed, void *userdata);
typedef n8v_color (*n8v_paint_window_background_fn)(void *userdata);

/** Function-pointer vtable for a custom style. Any entry may be null - see n8v_set_custom_paint. */
typedef struct n8v_custom_paint_vtable {
  n8v_paint_button_fn button;
  n8v_paint_text_fn text;
  n8v_paint_checkbox_fn checkbox;
  n8v_paint_radio_fn radio;
  n8v_paint_toggle_fn toggle;
  n8v_paint_entry_fn entry;
  n8v_paint_dropdown_fn dropdown;
  n8v_paint_slider_fn slider;
  n8v_paint_image_fn image;
  n8v_paint_icon_fn icon;
  n8v_paint_sidebar_fn sidebar;
  n8v_paint_panel_fn panel;
  /** What the window is cleared to; null keeps the Plain style's. */
  n8v_paint_window_background_fn window_background;
} n8v_custom_paint_vtable;

N8V_API bool n8v_initialize(int width, int height, const char *title);
N8V_API bool n8v_pump_events(void);

N8V_API void n8v_wake(void);

/** Brings the window to the front. Call from the UI thread. */
N8V_API void n8v_raise_window(void);

/** Whether the window has the user's focus right now (true where the backend cannot tell: the user is assumed to be there). */
N8V_API bool n8v_window_focused(void);

/** The color a named theme color has in the current theme, as an opaque RGB (the toolkit's own palette where it has one, a built-in one
    where it doesn't). Named colors in options follow the theme by themselves; this is for drawing with one yourself (an image, say). */
N8V_API n8v_color n8v_theme_color(n8v_named_color name);

typedef enum n8v_notification_urgency {
  N8V_NOTIFICATION_URGENCY_LOW,
  N8V_NOTIFICATION_URGENCY_NORMAL,
  N8V_NOTIFICATION_URGENCY_CRITICAL,
} n8v_notification_urgency;

/** Called once when a notification is over: `clicked` is true when the user activated it, false when it was dismissed, expired,
    replaced or closed. */
typedef void (*n8v_notification_done_fn)(bool clicked, void *userdata);

typedef struct n8v_notification_options {
  const char *title;
  const char *body;
  /** A picture for it: the path of an image file (not a URL). May be NULL. */
  const char *icon;
  /** A notification with the same id replaces the one shown before (one per conversation, say); n8v_close_notification takes it back. May be NULL. */
  const char *id;
  n8v_notification_urgency urgency;
  /** Shown without a sound, where the system lets it be. */
  bool silent;
  n8v_notification_done_fn on_done;
  void *on_done_userdata;
} n8v_notification_options;

/** Whether the system can show notifications at all (Linux: a notification service on the session bus; Windows: balloon notifications from
    the notification area; macOS: the notification center, for an app run from an .app bundle with a bundle identifier; the web: the
    Notification API). */
N8V_API bool n8v_notifications_available(void);

/** Names the app in the notification service. `desktop_entry` is the name of its .desktop file without the extension, which lets the
    desktop group the notifications under the app and apply its settings. Both may be NULL. macOS takes both from the app bundle instead. */
N8V_API void n8v_set_notification_app(const char *name, const char *desktop_entry);

/** Shows a system notification. Returns false (and does not call `on_done`) when none could be shown. Must be called from the UI thread;
    `on_done` is called from n8v_pump_events. */
N8V_API bool n8v_notify(n8v_notification_options options);
N8V_API void n8v_close_notification(const char *id);

/** Whether the UI currently has a dark appearance: the toolkit's theme for native backends, the active style's window color for the others. */
N8V_API bool n8v_is_dark_theme(void);

/** The window's size in logical pixels (the terminal's, in cells times 8x16, for the terminal backend). False if the backend cannot say. */
N8V_API bool n8v_window_size(float *width, float *height);

/** How far the window's own controls (the macOS traffic lights) reach into the content, from the left and from the top, in logical pixels. False when they do not overlap it. */
N8V_API bool n8v_window_controls_inset(float *left, float *top);
N8V_API void n8v_shutdown(void);

N8V_API void n8v_set_style_family(n8v_style_family family);
N8V_API n8v_style_family n8v_active_style_family(void);

N8V_API void n8v_set_custom_paint(const n8v_custom_paint_vtable *vtable, void *userdata);

/**
 * Queries one of the bundled styles' own Paint values directly, bypassing the active style
 * entirely. Useful for a custom style that wants to reuse a bundled style (typically Plain) for
 * whichever widgets it doesn't override itself. `family` must be one of PLAIN, MATERIAL,
 * CUPERTINO or FLUENT - passing CUSTOM resolves to PLAIN, since "the custom style" isn't a
 * meaningful fallback target for itself.
 */
N8V_API n8v_button_paint n8v_style_button_paint(n8v_style_family family, n8v_button_style style, bool hovered, bool pressed);
N8V_API n8v_text_paint n8v_style_text_paint(n8v_style_family family, n8v_text_options options);
N8V_API n8v_checkbox_paint n8v_style_checkbox_paint(n8v_style_family family, bool checked, bool hovered, bool pressed);
N8V_API n8v_radio_paint n8v_style_radio_paint(n8v_style_family family, bool selected, bool hovered, bool pressed);
N8V_API n8v_toggle_paint n8v_style_toggle_paint(n8v_style_family family, bool on, bool hovered, bool pressed);
N8V_API n8v_entry_paint n8v_style_entry_paint(n8v_style_family family, bool focused, bool has_value);
N8V_API n8v_dropdown_paint n8v_style_dropdown_paint(n8v_style_family family, bool open, bool has_selection, bool hovered, bool pressed);
N8V_API n8v_slider_paint n8v_style_slider_paint(n8v_style_family family, bool hovered, bool pressed);
N8V_API n8v_image_paint n8v_style_image_paint(n8v_style_family family);
N8V_API n8v_icon_paint n8v_style_icon_paint(n8v_style_family family);
N8V_API n8v_sidebar_paint n8v_style_sidebar_paint(n8v_style_family family);
N8V_API n8v_panel_paint n8v_style_panel_paint(n8v_style_family family, n8v_panel_role role, bool hovered, bool pressed);

N8V_API void n8v_begin_frame(void);
N8V_API void n8v_end_frame(void);
N8V_API void n8v_open_flex(n8v_flex_options options);
N8V_API void n8v_close_flex(void);
N8V_API void n8v_open_sidebar(n8v_sidebar_options options);
N8V_API void n8v_close_sidebar(void);

typedef struct n8v_sidebar_divider_options {
  int reserved;
} n8v_sidebar_divider_options;

typedef struct n8v_sidebar_section_options {
  const char *title;
} n8v_sidebar_section_options;

/** Only valid inside a sidebar */
N8V_API void n8v_sidebar_section(n8v_sidebar_section_options options);

/** Only valid inside a sidebar */
N8V_API void n8v_sidebar_divider(void);
/** Returns true if this page is the selected one. */
N8V_API bool n8v_open_page(n8v_page_options options);
N8V_API void n8v_close_page(void);
N8V_API void n8v_open_panel(n8v_panel_options options);
N8V_API void n8v_close_panel(void);

N8V_API void n8v_focus(const char *id);
/** Scrolls the container to the bottom of its content (vertical axis only). */
N8V_API void n8v_scroll_to_bottom(const char *container_id);
/** Scrolls the container to the top of its content (vertical axis only). */
N8V_API void n8v_scroll_to_top(const char *container_id);
/** Scrolls the container to the left edge of its content (horizontal axis only). */
N8V_API void n8v_scroll_to_left(const char *container_id);
/** Scrolls the container to the right edge of its content (horizontal axis only). */
N8V_API void n8v_scroll_to_right(const char *container_id);
/** Scrolls the container to an absolute offset in pixels from the top-left of its content, each axis clamped independently to the container's valid scroll range. */
N8V_API void n8v_scroll_to_offset(const char *container_id, float x, float y);
/** Where a scrolling container is scrolled to, and how big its view is, all in pixels. False if there is no such container or the backend cannot say. */
N8V_API bool n8v_scroll_state(const char *container_id, float *offset_x, float *offset_y, float *view_width, float *view_height);
/** Opens a link in the default application (the browser for a web address). */
N8V_API void n8v_open_url(const char *url);
/** Scrolls the container so the element tagged with `element_id` is visible at the top-left of the container's viewport, offset by `padding_left`/`padding_top` pixels. */
N8V_API void n8v_scroll_to_element(const char *container_id, const char *element_id, float padding_left, float padding_top);

typedef bool (*n8v_url_handler_fn)(const char *url, void *userdata);

N8V_API void n8v_set_url_handler(n8v_url_handler_fn handler, void *userdata);

typedef void (*n8v_visible_child_fn)(const char *id, float top, float height, void *userdata);

N8V_API bool n8v_visible_children(const char *container_id, float margin, n8v_visible_child_fn visit, void *userdata);

#define N8V_UI() for (uint8_t n8v_c_uiLatch = (n8v_begin_frame(), 0); n8v_c_uiLatch < 1; n8v_c_uiLatch = 1, n8v_end_frame())

#define n8v_flex(...) for (uint8_t n8v_c_flexLatch = (n8v_open_flex(__VA_ARGS__), 0); n8v_c_flexLatch < 1; n8v_c_flexLatch = 1, n8v_close_flex())
#define n8v_panel(...) for (uint8_t n8v_c_panelLatch = (n8v_open_panel(__VA_ARGS__), 0); n8v_c_panelLatch < 1; n8v_c_panelLatch = 1, n8v_close_panel())

#define n8v_sidebar(...) for (uint8_t n8v_c_sidebarLatch = (n8v_open_sidebar(__VA_ARGS__), 0); n8v_c_sidebarLatch < 1; n8v_c_sidebarLatch = 1, n8v_close_sidebar())

#define n8v_page(...)                                                                                                                                                         \
  for (bool n8v_c_pageOpened = n8v_open_page(__VA_ARGS__), n8v_c_pageLatch = false; n8v_c_pageOpened && !n8v_c_pageLatch; n8v_c_pageLatch = true, n8v_close_page())

N8V_API void _n8v_set_button_opts(n8v_button_options opts);
N8V_API void _n8v_button_commit(const char *label);
#define n8v_button(opts)                                                                                                                                                      \
  _n8v_set_button_opts(opts);                                                                                                                                                 \
  _n8v_button_commit

N8V_API void _n8v_set_text_opts(n8v_text_options opts);
N8V_API void _n8v_text_commit(const char *label);

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__cplusplus)
static inline void (*_n8v_text_dispatch_opts(n8v_text_options opts))(const char *) {
  _n8v_set_text_opts(opts);
  return _n8v_text_commit;
}
static inline void _n8v_text_dispatch_label(const char *label) {
  n8v_text_options opts = {0};
  _n8v_set_text_opts(opts);
  _n8v_text_commit(label);
}
#define n8v_text(x) _Generic((x), n8v_text_options: _n8v_text_dispatch_opts, default: _n8v_text_dispatch_label)(x)
#elif !defined(__cplusplus)
#define n8v_text(opts)                                                                                                                                                        \
  _n8v_set_text_opts(opts);                                                                                                                                                   \
  _n8v_text_commit
#endif

N8V_API void _n8v_set_checkbox_opts(n8v_checkbox_options opts);
N8V_API void _n8v_checkbox_commit(const char *label);
#define n8v_checkbox(opts)                                                                                                                                                    \
  _n8v_set_checkbox_opts(opts);                                                                                                                                               \
  _n8v_checkbox_commit

N8V_API void _n8v_set_toggle_opts(n8v_toggle_options opts);
N8V_API void _n8v_toggle_commit(const char *label);
#define n8v_toggle(opts)                                                                                                                                                      \
  _n8v_set_toggle_opts(opts);                                                                                                                                                 \
  _n8v_toggle_commit

N8V_API void _n8v_set_radio_opts(n8v_radio_options opts);
N8V_API void _n8v_radio_commit(const char *label);
#define n8v_radio(opts)                                                                                                                                                       \
  _n8v_set_radio_opts(opts);                                                                                                                                                  \
  _n8v_radio_commit

N8V_API void n8v_entry(n8v_entry_options options);
N8V_API void n8v_dropdown(n8v_dropdown_options options);
N8V_API void n8v_tabs(n8v_tabs_options options);
N8V_API void n8v_slider(n8v_slider_options options);
N8V_API void n8v_image(n8v_image_options options);
N8V_API void n8v_video(n8v_video_options options);
N8V_API void n8v_audio(n8v_audio_options options);
N8V_API void n8v_divider(n8v_divider_options options);
N8V_API void n8v_set_image_bundle_lookup(n8v_image_bundle_lookup_fn fn, void *userdata);
N8V_API void n8v_icon(n8v_icon_options options);
N8V_API void n8v_document(n8v_document_options options);

typedef enum n8v_file_dialog_kind {
  N8V_FILE_DIALOG_OPEN_FILE,
  N8V_FILE_DIALOG_SAVE_FILE,
  N8V_FILE_DIALOG_OPEN_FOLDER,
} n8v_file_dialog_kind;

typedef struct n8v_file_filter {
  const char *name;
  const char *const *patterns;
  size_t pattern_count;
} n8v_file_filter;

typedef void (*n8v_file_dialog_fn)(const char *const *paths, size_t path_count, void *userdata);

typedef struct n8v_file_dialog_options {
  n8v_file_dialog_kind kind;
  const char *title;
  /** Directory the dialog starts in. */
  const char *initial_dir;
  /** Pre-filled file name (save dialogs only). */
  const char *default_name;
  const n8v_file_filter *filters;
  size_t filter_count;
  /** Allow selecting several files/folders (open dialogs only). */
  bool multiple;
  n8v_file_dialog_fn on_result;
  void *on_result_userdata;
} n8v_file_dialog_options;

N8V_API void n8v_show_file_dialog(n8v_file_dialog_options options);

typedef enum n8v_message_dialog_kind {
  N8V_MESSAGE_DIALOG_INFO,
  N8V_MESSAGE_DIALOG_WARNING,
  N8V_MESSAGE_DIALOG_ERROR,
} n8v_message_dialog_kind;

typedef void (*n8v_message_dialog_fn)(int button, void *userdata);

typedef struct n8v_message_button {
  const char *label;
  /** Styled as a destructive action (e.g. red) where the toolkit supports it. */
  bool destructive;
} n8v_message_button;

typedef struct n8v_message_dialog_options {
  const char *title;
  const char *message;
  n8v_message_dialog_kind kind;
  /** First is the default. NULL or empty shows a single "OK". */
  const n8v_message_button *buttons;
  size_t button_count;
  n8v_message_dialog_fn on_result;
  void *on_result_userdata;
} n8v_message_dialog_options;

N8V_API void n8v_show_message_dialog(n8v_message_dialog_options options);

#ifdef __cplusplus
}

inline void (*n8v_text(n8v_text_options opts))(const char *) {
  _n8v_set_text_opts(opts);
  return _n8v_text_commit;
}
inline void n8v_text(const char *label) {
  n8v_text_options opts{};
  _n8v_set_text_opts(opts);
  _n8v_text_commit(label);
}
#endif

#ifdef N8V_NO_PREFIX

#define UI N8V_UI
#define flex n8v_flex
#define sidebar n8v_sidebar
#define page n8v_page
#define panel n8v_panel
#define button n8v_button
#define text n8v_text
#define checkbox n8v_checkbox
#define toggle n8v_toggle
#define radio n8v_radio
#define entry n8v_entry
#define dropdown n8v_dropdown
#define slider n8v_slider
#define image n8v_image
#define video n8v_video
#define audio n8v_audio
#define divider n8v_divider
#define set_image_bundle_lookup n8v_set_image_bundle_lookup

#define set_style_family n8v_set_style_family
#define active_style_family n8v_active_style_family
#define set_custom_paint n8v_set_custom_paint
#define style_button_paint n8v_style_button_paint
#define style_text_paint n8v_style_text_paint
#define style_checkbox_paint n8v_style_checkbox_paint
#define style_radio_paint n8v_style_radio_paint
#define style_toggle_paint n8v_style_toggle_paint
#define style_entry_paint n8v_style_entry_paint
#define style_dropdown_paint n8v_style_dropdown_paint
#define style_slider_paint n8v_style_slider_paint
#define style_image_paint n8v_style_image_paint
#define style_icon_paint n8v_style_icon_paint
#define style_sidebar_paint n8v_style_sidebar_paint
#define style_panel_paint n8v_style_panel_paint

#define sizing_fit n8v_sizing_fit
#define sizing_grow n8v_sizing_grow
#define sizing_fixed n8v_sizing_fixed
#define sizing_percent n8v_sizing_percent

#define rounding_style_default n8v_rounding_style_default
#define rounding_none n8v_rounding_none
#define rounding_fixed n8v_rounding_fixed

#define string_buf n8v_string_buf
#define string_buf_init n8v_string_buf_init
#define string_buf_free n8v_string_buf_free
#define string_buf_cstr n8v_string_buf_cstr

#define flex_options n8v_flex_options
#define sidebar_options n8v_sidebar_options
#define page_options n8v_page_options
#define panel_options n8v_panel_options
#define text_options n8v_text_options
#define button_options n8v_button_options
#define checkbox_options n8v_checkbox_options
#define toggle_options n8v_toggle_options
#define radio_options n8v_radio_options
#define entry_options n8v_entry_options
#define dropdown_options n8v_dropdown_options
#define slider_options n8v_slider_options
#define image_options n8v_image_options
#define video_options n8v_video_options
#define audio_options n8v_audio_options
#define divider_options n8v_divider_options
#define image_source_kind n8v_image_source_kind
#define icon_options n8v_icon_options

#define font_family n8v_font_family
#define button_paint n8v_button_paint
#define text_paint n8v_text_paint
#define checkbox_paint n8v_checkbox_paint
#define radio_paint n8v_radio_paint
#define toggle_paint n8v_toggle_paint
#define entry_paint n8v_entry_paint
#define dropdown_paint n8v_dropdown_paint
#define slider_paint n8v_slider_paint
#define image_paint n8v_image_paint
#define icon_paint n8v_icon_paint
#define sidebar_paint n8v_sidebar_paint
#define panel_paint n8v_panel_paint
#define custom_paint_vtable n8v_custom_paint_vtable

#endif

#endif
