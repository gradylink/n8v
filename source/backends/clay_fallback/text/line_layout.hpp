#pragma once

#include "font_atlas.hpp"

#include <n8v/types.hpp>

#include <clay.h>

#include <memory>
#include <string_view>
#include <vector>

namespace n8v::detail {

struct EmojiQuad {
  uint32_t codepoint = 0;
  float x = 0;
  size_t codepointIndex = 0;
};

struct FallbackRun {
  std::shared_ptr<FontAtlas> atlas;
  FontGeneration *generation = nullptr;
  std::vector<GlyphQuad> quads;
};

struct LineLayoutResult {
  std::shared_ptr<FontAtlas> atlas;
  FontGeneration *generation = nullptr;
  std::vector<GlyphQuad> quads;
  std::vector<FallbackRun> fallbacks;
  std::vector<EmojiQuad> emoji;
  std::vector<float> caretX;
  float scale = 1.0f;
  float width = 0, height = 0;
};

float displayScale();
void setDisplayScale(float scale);

bool layoutLine(std::string_view utf8Text, FontFamily family, uint16_t pixelSize, bool bold, bool italic, LineLayoutResult &out);

Clay_Dimensions measureLine(std::string_view utf8Text, FontFamily family, uint16_t pixelSize, bool bold, bool italic);

} // namespace n8v::detail
