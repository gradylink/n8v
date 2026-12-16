#include "line_layout.hpp"

#include "bundled_font.hpp"
#include "emoji.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cmath>

namespace n8v::detail {
namespace {

std::shared_ptr<FontAtlas> ensureAtlas(FontFamily family, bool bold, bool italic) {
  std::shared_ptr<FontAtlas> atlas = FontManager::acquire(bundledFontKey(family, bold, italic));
  if (!atlas->isValid()) {
    std::vector<unsigned char> bytes = bundledFontBytes(family, bold, italic);
    if (bytes.empty() || !atlas->loadFromMemory(std::move(bytes))) return nullptr;
  }
  return atlas;
}

std::shared_ptr<FontAtlas> fallbackAtlas(size_t index) {
  static std::vector<std::shared_ptr<FontAtlas>> atlases(bundledFallbackFontCount());
  std::shared_ptr<FontAtlas> &atlas = atlases[index];
  if (!atlas) {
    atlas = FontManager::acquire(bundledFallbackFontKey(index));
    if (!atlas->isValid()) {
      std::vector<unsigned char> bytes = bundledFallbackFontBytes(index);
      if (bytes.empty() || !atlas->loadFromMemory(std::move(bytes))) return atlas = nullptr;
    }
  }
  return atlas;
}

float lineHeightPerEm(const stbtt_fontinfo &info) { return stbtt_ScaleForMappingEmToPixels(&info, 1.0f) / stbtt_ScaleForPixelHeight(&info, 1.0f); }

bool isInvisible(uint32_t cp) {
  return cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F) ||
         (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF || (cp >= 0xE0000 && cp <= 0xE0FFF);
}

float scaleFactor = 1.0f;

} // namespace

float displayScale() { return scaleFactor; }

void setDisplayScale(float scale) { scaleFactor = scale > 0.1f ? scale : 1.0f; }

bool layoutLine(std::string_view utf8Text, FontFamily family, uint16_t pixelSize, bool bold, bool italic, LineLayoutResult &out) {
  std::shared_ptr<FontAtlas> atlas = ensureAtlas(family, bold, italic);
  if (!atlas || !atlas->isValid()) return false;

  std::vector<uint32_t> codepoints = utf8::decode(utf8Text);

  enum class Kind : uint8_t { Glyph, Emoji, Skipped };
  std::vector<Kind> kinds(codepoints.size(), Kind::Glyph);
  std::vector<uint32_t> atlasCodepoints;
  atlasCodepoints.reserve(codepoints.size());
  bool afterEmoji = false;
  for (size_t i = 0; i < codepoints.size(); ++i) {
    const uint32_t next = i + 1 < codepoints.size() ? codepoints[i + 1] : 0;
    if (isEmojiModifier(codepoints[i], afterEmoji)) {
      kinds[i] = Kind::Skipped;
    } else if (isDrawableEmoji(codepoints[i], next)) {
      kinds[i] = Kind::Emoji;
      afterEmoji = true;
    } else {
      afterEmoji = false;
      atlasCodepoints.push_back(codepoints[i]);
    }
  }

  std::vector<uint8_t> source(codepoints.size(), 0);
  std::vector<std::vector<uint32_t>> fallbackCodepoints(bundledFallbackFontCount());
  for (size_t i = 0; i < codepoints.size(); ++i) {
    const uint32_t cp = codepoints[i];
    if (kinds[i] != Kind::Glyph || isInvisible(cp) || stbtt_FindGlyphIndex(&atlas->info, (int)cp) != 0) continue;
    for (size_t face = 0; face < fallbackCodepoints.size(); ++face) {
      const std::shared_ptr<FontAtlas> candidate = fallbackAtlas(face);
      if (candidate && stbtt_FindGlyphIndex(&candidate->info, (int)cp) != 0) {
        source[i] = (uint8_t)(face + 1);
        fallbackCodepoints[face].push_back(cp);
        break;
      }
    }
  }

  float requestedPixelSize = pixelSize > 0 ? (float)pixelSize : 16.0f;
  int bucket = std::clamp((int)std::lround(requestedPixelSize * scaleFactor), 6, 256);
  FontGeneration &gen = atlas->ensureGeneration(bucket, atlasCodepoints);
  out.fallbacks.assign(fallbackCodepoints.size(), FallbackRun{});
  for (size_t face = 0; face < fallbackCodepoints.size(); ++face) {
    if (fallbackCodepoints[face].empty()) continue;
    out.fallbacks[face].atlas = fallbackAtlas(face);
    const int faceBucket = std::clamp((int)std::lround((float)bucket * lineHeightPerEm(out.fallbacks[face].atlas->info) / lineHeightPerEm(atlas->info)), 6, 512);
    out.fallbacks[face].generation = &out.fallbacks[face].atlas->ensureGeneration(faceBucket, fallbackCodepoints[face]);
  }
  float scale = requestedPixelSize / (float)gen.pixelSize;

  out.atlas = atlas;
  out.generation = &gen;
  out.scale = scale;
  out.quads.clear();
  out.emoji.clear();
  out.quads.reserve(codepoints.size());
  out.caretX.clear();
  out.caretX.reserve(codepoints.size());

  float penX = 0, penY = 0;
  for (size_t idx = 0; idx < codepoints.size(); ++idx) {
    if (kinds[idx] == Kind::Skipped) {
      out.caretX.push_back(penX * scale);
      continue;
    }
    if (kinds[idx] == Kind::Emoji) {
      out.emoji.push_back({codepoints[idx], penX, idx});
      penX += emojiAdvanceEm() * (float)gen.pixelSize;
      out.caretX.push_back(penX * scale);
      continue;
    }
    GlyphQuad q;
    if (source[idx] != 0) {
      FallbackRun &run = out.fallbacks[source[idx] - 1];
      run.atlas->getGlyphQuad(*run.generation, codepoints[idx], penX, penY, q);
      if (q.valid) {
        q.codepointIndex = idx;
        run.quads.push_back(q);
      }
      out.caretX.push_back(penX * scale);
      continue;
    }
    atlas->getGlyphQuad(gen, codepoints[idx], penX, penY, q);
    if (q.valid) {
      q.codepointIndex = idx;
      out.quads.push_back(q);
    }
    out.caretX.push_back(penX * scale);
  }

  out.width = penX * scale;
  out.height = (gen.ascent - gen.descent + gen.lineGap) * scale;
  return true;
}

Clay_Dimensions measureLine(std::string_view utf8Text, FontFamily family, uint16_t pixelSize, bool bold, bool italic) {
  LineLayoutResult result;
  if (!layoutLine(utf8Text, family, pixelSize, bold, italic, result)) {
    float size = pixelSize > 0 ? (float)pixelSize : 16.0f;
    return {(float)utf8Text.size() * size * 0.6f, size * 1.2f};
  }
  return {result.width, result.height};
}

} // namespace n8v::detail
