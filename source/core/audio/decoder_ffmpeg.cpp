#include "core/audio/decoder.hpp"

#ifdef N8V_HAVE_FFMPEG
#include "n8v_ffmpeg_names.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
#include <libavutil/log.h>
#include <libavutil/samplefmt.h>

int lzy_n8v_avutil_lazy_is_available(void);
int lzy_n8v_avcodec_lazy_is_available(void);
int lzy_n8v_avformat_lazy_is_available(void);
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace n8v::detail::audio {

namespace {

int channelCount(const AVCodecContext *codec) {
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
  return codec->ch_layout.nb_channels;
#else
  return codec->channels;
#endif
}

float sampleAt(const uint8_t *data, AVSampleFormat format, size_t index) {
  switch (format) {
  case AV_SAMPLE_FMT_U8:
  case AV_SAMPLE_FMT_U8P:
    return ((float)data[index] - 128.0f) / 128.0f;
  case AV_SAMPLE_FMT_S16:
  case AV_SAMPLE_FMT_S16P:
    return (float)reinterpret_cast<const int16_t *>(data)[index] / 32768.0f;
  case AV_SAMPLE_FMT_S32:
  case AV_SAMPLE_FMT_S32P:
    return (float)((double)reinterpret_cast<const int32_t *>(data)[index] / 2147483648.0);
  case AV_SAMPLE_FMT_S64:
  case AV_SAMPLE_FMT_S64P:
    return (float)((double)reinterpret_cast<const int64_t *>(data)[index] / 9223372036854775808.0);
  case AV_SAMPLE_FMT_FLT:
  case AV_SAMPLE_FMT_FLTP:
    return reinterpret_cast<const float *>(data)[index];
  case AV_SAMPLE_FMT_DBL:
  case AV_SAMPLE_FMT_DBLP:
    return (float)reinterpret_cast<const double *>(data)[index];
  default:
    return 0.0f;
  }
}

bool planar(AVSampleFormat format) {
  switch (format) {
  case AV_SAMPLE_FMT_U8P:
  case AV_SAMPLE_FMT_S16P:
  case AV_SAMPLE_FMT_S32P:
  case AV_SAMPLE_FMT_S64P:
  case AV_SAMPLE_FMT_FLTP:
  case AV_SAMPLE_FMT_DBLP:
    return true;
  default:
    return false;
  }
}

class FfmpegDecoder final : public Decoder {
public:
  AVFormatContext *format = nullptr;
  AVCodecContext *codec = nullptr;
  AVPacket *packet = nullptr;
  AVFrame *frame = nullptr;
  int stream = -1;
  int channels_ = 0;
  std::vector<float> pending;
  size_t pendingAt = 0;
  bool drained = false;
  double skipUntil = -1.0;

  ~FfmpegDecoder() override {
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
  }

  int channels() const override { return channels_; }
  int rate() const override { return codec->sample_rate; }
  double duration() const override {
    const AVStream *st = format->streams[stream];
    if (st->duration > 0) return (double)st->duration * st->time_base.num / st->time_base.den;
    return format->duration > 0 ? (double)format->duration / AV_TIME_BASE : 0.0;
  }

  void take(const AVFrame *f) {
    const auto fmt = (AVSampleFormat)f->format;
    const AVStream *st = format->streams[stream];
    size_t first = 0;
    if (skipUntil >= 0.0) {
      const int64_t pts = f->best_effort_timestamp;
      if (pts != AV_NOPTS_VALUE) {
        const double start = (double)pts * st->time_base.num / st->time_base.den;
        const double lead = (skipUntil - start) * codec->sample_rate;
        if (lead >= f->nb_samples) return;
        first = lead > 0 ? (size_t)lead : 0;
      }
      skipUntil = -1.0;
    }
    const size_t count = (size_t)f->nb_samples;
    pending.reserve(pending.size() + (count - first) * channels_);
    for (size_t i = first; i < count; ++i)
      for (int c = 0; c < channels_; ++c) pending.push_back(planar(fmt) ? sampleAt(f->extended_data[c], fmt, i) : sampleAt(f->extended_data[0], fmt, i * channels_ + c));
  }

  bool fill() {
    while (pendingAt >= pending.size()) {
      pending.clear();
      pendingAt = 0;
      const int got = avcodec_receive_frame(codec, frame);
      if (got == 0) {
        take(frame);
        av_frame_unref(frame);
        continue;
      }
      if (got == AVERROR_EOF) return false;
      if (got != AVERROR(EAGAIN)) return false;
      if (drained) return false;
      const int read = av_read_frame(format, packet);
      if (read < 0) {
        drained = true;
        avcodec_send_packet(codec, nullptr);
        continue;
      }
      if (packet->stream_index == stream) avcodec_send_packet(codec, packet);
      av_packet_unref(packet);
    }
    return true;
  }

  int read(float *out, int frames) override {
    int done = 0;
    while (done < frames && fill()) {
      const size_t available = (pending.size() - pendingAt) / channels_;
      const size_t take = std::min<size_t>(available, (size_t)(frames - done));
      std::memcpy(out + (size_t)done * channels_, pending.data() + pendingAt, take * channels_ * sizeof(float));
      pendingAt += take * channels_;
      done += (int)take;
    }
    return done;
  }

  bool seek(double seconds) override {
    const AVStream *st = format->streams[stream];
    const int64_t target = (int64_t)(std::max(0.0, seconds) * st->time_base.den / st->time_base.num);
    if (av_seek_frame(format, stream, target, AVSEEK_FLAG_BACKWARD) < 0) return false;
    avcodec_flush_buffers(codec);
    pending.clear();
    pendingAt = 0;
    drained = false;
    skipUntil = seconds;
    return true;
  }
};

std::unique_ptr<Decoder> openFfmpeg(const std::string &source, std::string &error) {
  if (!lzy_n8v_avutil_lazy_is_available() || !lzy_n8v_avcodec_lazy_is_available() || !lzy_n8v_avformat_lazy_is_available()) {
    error = "FFmpeg isn't installed";
    return nullptr;
  }
  av_log_set_level(AV_LOG_QUIET);
  auto d = std::make_unique<FfmpegDecoder>();
  if (avformat_open_input(&d->format, source.c_str(), nullptr, nullptr) < 0) {
    error = "can't open it";
    return nullptr;
  }
  if (avformat_find_stream_info(d->format, nullptr) < 0) {
    error = "can't read its streams";
    return nullptr;
  }
  const AVCodec *decoder = nullptr;
  d->stream = av_find_best_stream(d->format, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
  if (d->stream < 0 || !decoder) {
    error = "it has no audio it can decode";
    return nullptr;
  }
  d->codec = avcodec_alloc_context3(decoder);
  if (!d->codec || avcodec_parameters_to_context(d->codec, d->format->streams[d->stream]->codecpar) < 0 || avcodec_open2(d->codec, decoder, nullptr) < 0) {
    error = "can't start its decoder";
    return nullptr;
  }
  d->channels_ = channelCount(d->codec);
  d->packet = av_packet_alloc();
  d->frame = av_frame_alloc();
  if (d->channels_ <= 0 || d->codec->sample_rate <= 0 || !d->packet || !d->frame) {
    error = "its audio format isn't supported";
    return nullptr;
  }
  return d;
}

} // namespace

const DecoderModule kFfmpegModule{"ffmpeg", nullptr, openFfmpeg};

} // namespace n8v::detail::audio

#endif
