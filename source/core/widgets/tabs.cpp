#include <n8v/n8v_c.h>

#include "core/backend.hpp"
#include "core/style.hpp"

#include "core/clay_convert.hpp"
#include "core/native_widget_meta.hpp"
#include "core/text_style_flags.hpp"
#include "core/tree/emit.hpp"
#include "core/ui_core_internal.hpp"

#include <clay.h>

#include <deque>
#include <string>
#include <string_view>

namespace {

using namespace n8v::detail::ui_internal;

struct TabClick {
  int *selected;
  n8v_int_change_fn onChange;
  void *userdata;
  int index;
};

std::deque<TabClick> tabClickStorage;

void dispatchTabSelect(Clay_ElementId /*elementId*/, Clay_PointerData pointerData, void *userData) {
  if (pointerData.state != CLAY_POINTER_DATA_PRESSED_THIS_FRAME) return;
  auto *click = static_cast<TabClick *>(userData);
  if (!click || !click->selected || *click->selected == click->index) return;
  *click->selected = click->index;
  if (click->onChange) click->onChange(click->index, click->userdata);
}

} // namespace

namespace n8v::detail::ui_internal {

void resetTabsFrameState() { tabClickStorage.clear(); }

} // namespace n8v::detail::ui_internal

namespace n8v::detail::emit {

void tabs(const n8v_tabs_options &options, int ordinal) {
  Clay__OpenElement();
  Clay_ElementDeclaration row = {};
  row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
  row.layout.sizing.width = CLAY_SIZING_GROW(0);
  row.layout.childGap = 4;
  Clay__ConfigureOpenElement(row);

  const n8v::TextPaint labelPaint = n8v::activePaint().text({});
  const n8v::ButtonPaint accent = n8v::activePaint().button(n8v::ButtonStyle::Primary, false, false);
  for (size_t i = 0; i < options.item_count; ++i) {
    const bool chosen = options.selected && *options.selected == (int)i;
    tabClickStorage.push_back({options.selected, options.on_change, options.on_change_userdata, (int)i});

    Clay__OpenElement();
    Clay_ElementDeclaration tab = {};
    tab.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
    tab.layout.padding = {12, 12, 6, 0};
    tab.layout.childGap = 4;
    Clay__ConfigureOpenElement(tab);
    Clay_OnHover(dispatchTabSelect, &tabClickStorage.back());

    textStyleStorage.push_back(n8v::detail::TextStyleFlags{labelPaint.font, chosen, false, false, true, ordinal});
    Clay_TextElementConfig textConfig = {};
    n8v::Color color = labelPaint.color;
    if (!chosen) color.a *= 0.7f;
    textConfig.textColor = n8v::detail::toClay(color);
    textConfig.fontSize = labelPaint.fontSize;
    textConfig.fontId = n8v::detail::textFontId(labelPaint.font, chosen, false);
    textConfig.wrapMode = CLAY_TEXT_WRAP_NONE;
    textConfig.userData = &textStyleStorage.back();
    CLAY_TEXT(internString(options.items[i] ? std::string_view(options.items[i]) : std::string_view()), textConfig);

    Clay__OpenElement();
    Clay_ElementDeclaration underline = {};
    underline.layout.sizing.width = CLAY_SIZING_GROW(0);
    underline.layout.sizing.height = CLAY_SIZING_FIXED(2);
    underline.backgroundColor = chosen ? n8v::detail::toClay(accent.background) : Clay_Color{0, 0, 0, 0};
    Clay__ConfigureOpenElement(underline);
    Clay__CloseElement();

    Clay__CloseElement();
  }
  Clay__CloseElement();
}

} // namespace n8v::detail::emit
