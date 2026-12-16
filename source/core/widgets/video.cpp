#include <n8v/n8v_c.h>

#include "core/audio/player.hpp"
#include "core/backend.hpp"
#include "core/clay_convert.hpp"
#include "core/image_loader.hpp"
#include "core/media/ffmpeg_video.hpp"
#include "core/media/mpv_player.hpp"
#include "core/native_widget_meta.hpp"
#include "core/tree/emit.hpp"
#include "core/ui_core_internal.hpp"

#include <clay.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unordered_map>

namespace {

using namespace n8v::detail;
using namespace n8v::detail::ui_internal;
using Clock = std::chrono::steady_clock;

constexpr float kDefaultVideoWidth = 480.0f;
constexpr float kDefaultAudioWidth = 320.0f;

struct Status {
  bool loaded = false;
  bool playing = false;
  bool ended = false;
  bool failed = false;
  double position = 0.0;
  double duration = 0.0;
};

struct Media {
  int ordinal = 0;
  std::string source;
  bool video = false;
  bool muted = false;
  bool loop = false;
  std::unique_ptr<audio::Player> sound;
  std::unique_ptr<MpvPlayer> mpv;
  std::unique_ptr<FfmpegVideo> ffmpeg;
  DecodedImage frame;
  float seekFraction = 0.0f;
  Clock::time_point seekedAt{};
  int maxWidth = 0, maxHeight = 0;
  n8v_bool_change_fn onFullscreen = nullptr;
  void *onFullscreenUserdata = nullptr;
  bool fullscreen = false;

  ~Media() {
    if (frame.serial) n8v::activeBackend().forgetImage(&frame);
  }

  Status status() const {
    Status s;
    if (sound) {
      const audio::PlayerStatus a = sound->status();
      s = {a.loaded, a.playing, a.ended, a.failed, a.position, a.duration};
    } else if (mpv) {
      const MpvStatus m = mpv->status();
      s = {m.loaded, m.playing, m.ended, m.failed, m.position, m.duration};
    } else if (ffmpeg) {
      const FfmpegVideoStatus f = ffmpeg->status();
      s = {f.loaded, f.playing, f.ended, f.failed, f.position, f.duration};
    } else {
      s.failed = true;
    }
    return s;
  }

  void togglePlay() {
    const Status s = status();
    if (sound) s.playing ? sound->pause() : sound->play();
    else if (mpv) {
      if (s.playing) mpv->pause();
      else {
        if (s.ended) mpv->seek(0.0);
        mpv->play();
      }
    } else if (ffmpeg) s.playing ? ffmpeg->pause() : ffmpeg->play();
  }

  void seekTo(double seconds) {
    seekedAt = Clock::now();
    if (sound) sound->seek(seconds);
    else if (mpv) mpv->seek(seconds);
    else if (ffmpeg) ffmpeg->seek(seconds);
  }

  void setMuted(bool on) {
    muted = on;
    if (sound) sound->setMuted(on);
    else if (mpv) mpv->setMuted(on);
    else if (ffmpeg) ffmpeg->setMuted(on);
  }

  void pullFrame() {
    VideoFrame next;
    if (ffmpeg) ffmpeg->update();
    const bool got = mpv ? mpv->takeFrame(next) : ffmpeg ? ffmpeg->takeFrame(next) : false;
    if (!got || next.width <= 0 || next.height <= 0) return;
    frame.owned = std::move(next.rgba);
    frame.rgba = frame.owned.data();
    frame.width = next.width;
    frame.height = next.height;
    ++frame.serial;
  }
};

std::unordered_map<int, std::unique_ptr<Media>> g_media;

int partOrdinal(int ordinal, int part) { return (int)(0x40000000u + (unsigned)ordinal * 8u + (unsigned)part); }

enum Part { kBar, kPlay, kSeek, kMute, kFullscreen, kTime, kPicture, kSurface };

Media &mediaFor(int ordinal, const std::string &source, bool video, bool loop, bool autoplay, bool muted) {
  std::unique_ptr<Media> &slot = g_media[ordinal];
  if (slot && slot->source == source && slot->video == video) {
    if (slot->loop != loop) {
      slot->loop = loop;
      if (slot->sound) slot->sound->setLoop(loop);
      else if (slot->mpv) slot->mpv->setLoop(loop);
      else if (slot->ffmpeg) slot->ffmpeg->setLoop(loop);
    }
    return *slot;
  }
  slot = std::make_unique<Media>();
  Media &m = *slot;
  m.ordinal = ordinal;
  m.source = source;
  m.video = video;
  m.loop = loop;
  m.muted = muted;
  if (source.empty()) return m;
  if (!video) {
    audio::PlayerOptions options;
    options.source = source;
    options.loop = loop;
    options.autoplay = autoplay;
    options.muted = muted;
    m.sound = audio::Player::open(options);
  } else if (MpvPlayer::available()) {
    MpvPlayerOptions options;
    options.source = source;
    options.loop = loop;
    options.autoplay = autoplay;
    options.muted = muted;
    m.mpv = MpvPlayer::open(options);
  } else if (FfmpegVideo::available()) {
    FfmpegVideoOptions options;
    options.source = source;
    options.loop = loop;
    options.autoplay = autoplay;
    options.muted = muted;
    m.ffmpeg = FfmpegVideo::open(options);
  }
  return m;
}

std::string clockText(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
  const long total = (long)seconds;
  char text[32];
  if (total >= 3600) std::snprintf(text, sizeof text, "%ld:%02ld:%02ld", total / 3600, (total / 60) % 60, total % 60);
  else std::snprintf(text, sizeof text, "%ld:%02ld", total / 60, total % 60);
  return text;
}

void onPlay(void *userdata) { static_cast<Media *>(userdata)->togglePlay(); }

void onMute(void *userdata) {
  Media &m = *static_cast<Media *>(userdata);
  m.setMuted(!m.muted);
}

void onSeek(float fraction, void *userdata) {
  Media &m = *static_cast<Media *>(userdata);
  const Status s = m.status();
  if (s.duration > 0.0) m.seekTo((double)fraction * s.duration);
}

void onFullscreen(void *userdata) {
  Media &m = *static_cast<Media *>(userdata);
  if (m.onFullscreen) m.onFullscreen(!m.fullscreen, m.onFullscreenUserdata);
}

void onVideoPointer(Clay_ElementId, Clay_PointerData pointer, void *userdata) {
  if (pointer.state == CLAY_POINTER_DATA_RELEASED_THIS_FRAME) static_cast<Media *>(userdata)->togglePlay();
}

void iconButton(Media &m, int part, const char *icon, n8v_click_fn click) {
  n8v_button_options button{};
  button.style = N8V_BUTTON_STYLE_GHOST;
  button.icon = icon;
  button.on_click = click;
  button.on_click_userdata = &m;
  n8v::detail::emit::button(button, "", partOrdinal(m.ordinal, part));
}

void controlBar(Media &m, n8v_sizing width) {
  const Status s = m.status();
  const bool seeking = Clock::now() - m.seekedAt < std::chrono::milliseconds(400);
  if (!seeking) m.seekFraction = s.duration > 0.0 ? (float)std::clamp(s.position / s.duration, 0.0, 1.0) : 0.0f;

  n8v_panel_options bar{};
  bar.role = N8V_PANEL_ROLE_CARD;
  bar.direction = N8V_DIRECTION_HORIZONTAL;
  bar.gap = 6;
  bar.has_padding = true;
  bar.padding = {6, 10, 4, 4};
  bar.v_align = N8V_ALIGN_CENTER;
  bar.width = width;
  n8v::detail::emit::openPanel(bar, partOrdinal(m.ordinal, kBar));

  iconButton(m, kPlay, s.playing ? "pause" : "play", onPlay);

  if (s.failed) {
    n8v_text_options note{};
    note.small = true;
    note.darken = true;
    n8v::detail::emit::text(note, m.video ? "Can't play this video" : "Can't play this audio", partOrdinal(m.ordinal, kTime));
  } else {
    Clay__OpenElement();
    Clay_ElementDeclaration grow{};
    grow.layout.sizing.width = CLAY_SIZING_GROW(0);
    grow.layout.padding = {8, 8, 0, 0};
    grow.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
    Clay__ConfigureOpenElement(grow);
    n8v_slider_options seek{};
    seek.value = &m.seekFraction;
    seek.min = 0.0f;
    seek.max = 1.0f;
    seek.on_change = onSeek;
    seek.on_change_userdata = &m;
    n8v::detail::emit::slider(seek, partOrdinal(m.ordinal, kSeek));
    Clay__CloseElement();

    n8v_text_options time{};
    time.small = true;
    time.darken = true;
    const std::string label = s.duration > 0.0 ? clockText(s.position) + " / " + clockText(s.duration) : clockText(s.position);
    n8v::detail::emit::text(time, label, partOrdinal(m.ordinal, kTime));
  }

  if (!s.failed && (m.sound || m.mpv || (m.ffmpeg && m.ffmpeg->hasAudio()))) iconButton(m, kMute, m.muted ? "mute" : "volume", onMute);
  if (m.onFullscreen) iconButton(m, kFullscreen, m.fullscreen ? "fullscreen-exit" : "fullscreen", ::onFullscreen);

  n8v::detail::emit::closePanel();
}

void videoSurface(Media &m, const n8v_video_options &options) {
  const float aspect = m.frame.width > 0 && m.frame.height > 0 ? (float)m.frame.width / (float)m.frame.height : 16.0f / 9.0f;
  const n8v::Sizing width = toSizing(options.width);
  const n8v::Sizing height = toSizing(options.height);
  const bool fitWidth = width.mode == n8v::SizingMode::Fit && width.min <= 0.0f && width.max <= 0.0f;
  const bool fitHeight = height.mode == n8v::SizingMode::Fit && height.min <= 0.0f && height.max <= 0.0f;

  n8v::CornerRadius radius;
  const n8v::Rounding rounding = toRounding(options.rounding);
  if (rounding.mode == n8v::RoundingMode::StyleDefault) radius = n8v::activePaint().image().cornerRadius;
  else if (rounding.mode == n8v::RoundingMode::Fixed) radius = rounding.radius;

  const Clay_ElementId surfaceId = Clay_GetElementIdWithIndex(CLAY_STRING("n8v-video"), (uint32_t)partOrdinal(m.ordinal, kSurface));
  const Clay_ElementData last = Clay_GetElementData(surfaceId);

  Clay__OpenElementWithId(surfaceId);
  Clay_ElementDeclaration box{};
  box.layout.sizing.width = fitWidth ? CLAY_SIZING_FIXED(kDefaultVideoWidth) : n8v::detail::toClay(width);
  box.layout.sizing.height = fitHeight ? CLAY_SIZING_FIT(0) : n8v::detail::toClay(height);
  if (fitHeight) box.aspectRatio.aspectRatio = aspect;
  box.layout.childAlignment = {CLAY_ALIGN_X_CENTER, CLAY_ALIGN_Y_CENTER};
  box.backgroundColor = {0, 0, 0, 255};
  box.cornerRadius = n8v::detail::toClay(radius);
  Clay__ConfigureOpenElement(box);
  Clay_OnHover(onVideoPointer, &m);
  if (Clay_Hovered()) pendingCursor = n8v::CursorKind::Pointer;

  if (last.found && last.boundingBox.width > 0.0f && last.boundingBox.height > 0.0f) {
    const float scale = 2.0f;
    const int wantW = (int)std::lround(last.boundingBox.width * scale), wantH = (int)std::lround(last.boundingBox.height * scale);
    if ((m.mpv || m.ffmpeg) && (wantW != m.maxWidth || wantH != m.maxHeight)) {
      m.maxWidth = wantW;
      m.maxHeight = wantH;
      if (m.mpv) m.mpv->setMaxSize(wantW, wantH);
      else m.ffmpeg->setMaxSize(wantW, wantH);
    }
  }

  if (m.frame.serial) {
    float w = 0.0f, h = 0.0f;
    if (last.found && last.boundingBox.width > 0.0f && last.boundingBox.height > 0.0f) {
      w = last.boundingBox.width;
      h = w / aspect;
      if (h > last.boundingBox.height) {
        h = last.boundingBox.height;
        w = h * aspect;
      }
    }
    widgetMetaStorage.push_back(NativeWidgetMeta{});
    NativeWidgetMeta &meta = widgetMetaStorage.back();
    meta.kind = n8v::NativeWidgetKind::Image;
    meta.ordinal = partOrdinal(m.ordinal, kPicture);
    meta.image = &m.frame;
    Clay__OpenElement();
    Clay_ElementDeclaration picture{};
    picture.layout.sizing.width = w > 0.0f ? CLAY_SIZING_FIXED(std::floor(w)) : CLAY_SIZING_GROW(0);
    picture.layout.sizing.height = h > 0.0f ? CLAY_SIZING_FIXED(std::floor(h)) : CLAY_SIZING_GROW(0);
    picture.image.imageData = &m.frame;
    picture.cornerRadius = n8v::detail::toClay(radius);
    picture.userData = &meta;
    Clay__ConfigureOpenElement(picture);
    Clay__CloseElement();
  } else if (m.status().failed) {
    n8v_text_options note{};
    note.small = true;
    note.color = {200, 200, 200, 255};
    n8v::detail::emit::text(note, "Can't play this video", partOrdinal(m.ordinal, kTime));
  }
  Clay__CloseElement();
}

} // namespace

namespace n8v::detail::ui_internal {

void releaseMediaState(int ordinal) {
  if (g_media.erase(ordinal) == 0) return;
  releaseSliderState(partOrdinal(ordinal, kSeek));
}

} // namespace n8v::detail::ui_internal

namespace n8v::detail::emit {

void video(const n8v_video_options &options, int ordinal) {
  Media &m = mediaFor(ordinal, options.source ? options.source : "", true, options.loop, options.autoplay, options.muted);
  m.onFullscreen = options.on_fullscreen;
  m.onFullscreenUserdata = options.on_fullscreen_userdata;
  m.fullscreen = options.is_fullscreen;
  m.pullFrame();

  if (!m.mpv && !m.ffmpeg) {
    n8v_text_options link{};
    link.url = options.source;
    text(link, "\xE2\x96\xB6 Play video", ordinal);
    return;
  }

  const n8v::Sizing width = toSizing(options.width);
  const bool fitWidth = width.mode == n8v::SizingMode::Fit && width.min <= 0.0f && width.max <= 0.0f;
  Clay__OpenElement();
  Clay_ElementDeclaration column{};
  column.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
  column.layout.childGap = 6;
  column.layout.sizing.width = fitWidth ? CLAY_SIZING_FIT(0) : n8v::detail::toClay(width);
  column.layout.sizing.height = n8v::detail::toClay(toSizing(options.height));
  Clay__ConfigureOpenElement(column);
  n8v_video_options surface = options;
  if (options.controls && surface.height.mode != N8V_SIZING_FIT) surface.height = n8v_sizing{N8V_SIZING_GROW, 0, 0, 0};
  videoSurface(m, surface);
  if (options.controls) controlBar(m, n8v_sizing{N8V_SIZING_GROW, 0, 0, 0});
  Clay__CloseElement();
}

void audio(const n8v_audio_options &options, int ordinal) {
  Media &m = mediaFor(ordinal, options.source ? options.source : "", false, options.loop, options.autoplay, options.muted);
  n8v_sizing width = options.width;
  const n8v::Sizing w = toSizing(width);
  if (w.mode == n8v::SizingMode::Fit && w.min <= 0.0f && w.max <= 0.0f) width = n8v_sizing{N8V_SIZING_FIXED, kDefaultAudioWidth, 0, 0};
  controlBar(m, width);
}

} // namespace n8v::detail::emit
