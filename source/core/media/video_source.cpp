#include "core/media/video_source.hpp"

#ifdef N8V_HAVE_FFMPEG

#include "n8v_ffmpeg_names.h"

#include <algorithm>
#include <cerrno>
#include <cmath>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/rational.h>
#include <libswscale/swscale.h>
}

namespace n8v::detail {

namespace {

int interruptCallback(void *opaque) { return static_cast<const std::atomic<bool> *>(opaque)->load() ? 1 : 0; }

} // namespace

struct VideoSource::Impl {
  const std::atomic<bool> &stop;
  std::string url;
  AVFormatContext *fmt = nullptr;
  AVCodecContext *codec = nullptr;
  AVPacket *pkt = nullptr;
  AVFrame *frame = nullptr;
  SwsContext *sws = nullptr;
  int stream = -1;
  AVRational timeBase{1, 1000};
  double fallbackDuration = 0.1;
  double synthPts = 0.0;
  double duration = 0.0;
  bool draining = false;

  explicit Impl(const std::atomic<bool> &s) : stop(s) {}
};

VideoSource::VideoSource(const std::atomic<bool> &stop) : impl_(std::make_unique<Impl>(stop)) {}

VideoSource::~VideoSource() { close(); }

bool VideoSource::open(const std::string &url) {
  close();
  Impl &d = *impl_;
  d.url = url;

  d.fmt = avformat_alloc_context();
  if (!d.fmt) return false;
  d.fmt->interrupt_callback.callback = interruptCallback;
  d.fmt->interrupt_callback.opaque = const_cast<std::atomic<bool> *>(&d.stop);

  AVDictionary *options = nullptr;
  av_dict_set(&options, "rw_timeout", "15000000", 0);
  const int opened = avformat_open_input(&d.fmt, url.c_str(), nullptr, &options);
  av_dict_free(&options);
  if (opened < 0) return false;

  if (avformat_find_stream_info(d.fmt, nullptr) < 0) return false;
  d.stream = av_find_best_stream(d.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (d.stream < 0) return false;
  for (unsigned i = 0; i < d.fmt->nb_streams; ++i) {
    if ((int)i != d.stream) d.fmt->streams[i]->discard = AVDISCARD_ALL;
  }

  AVStream *st = d.fmt->streams[d.stream];
  const AVCodec *decoder = avcodec_find_decoder(st->codecpar->codec_id);
  if (!decoder) return false;
  d.codec = avcodec_alloc_context3(decoder);
  if (!d.codec) return false;
  if (avcodec_parameters_to_context(d.codec, st->codecpar) < 0) return false;
  d.codec->thread_count = 1;
  if (avcodec_open2(d.codec, decoder, nullptr) < 0) return false;

  d.pkt = av_packet_alloc();
  d.frame = av_frame_alloc();
  if (!d.pkt || !d.frame) return false;

  d.timeBase = st->time_base;
  if (d.timeBase.num <= 0 || d.timeBase.den <= 0) d.timeBase = AVRational{1, 1000};
  d.fallbackDuration = 0.1;
  if (st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0) {
    d.fallbackDuration = std::clamp(1.0 / av_q2d(st->avg_frame_rate), 0.01, 1.0);
  }
  d.duration = 0.0;
  if (d.fmt->duration > 0) d.duration = (double)d.fmt->duration / AV_TIME_BASE;
  else if (st->duration > 0) d.duration = (double)st->duration * av_q2d(d.timeBase);
  d.draining = false;
  d.synthPts = 0.0;
  return true;
}

void VideoSource::close() {
  Impl &d = *impl_;
  if (d.sws) sws_freeContext(d.sws);
  d.sws = nullptr;
  if (d.frame) av_frame_free(&d.frame);
  if (d.pkt) av_packet_free(&d.pkt);
  if (d.codec) avcodec_free_context(&d.codec);
  if (d.fmt) avformat_close_input(&d.fmt);
  d.stream = -1;
}

bool VideoSource::reopen() { return open(impl_->url); }

bool VideoSource::rewind() { return seek(0.0); }

bool VideoSource::seek(double seconds) {
  Impl &d = *impl_;
  if (!d.fmt || d.stream < 0) return false;
  const int64_t ts = seconds <= 0.0 ? 0 : (int64_t)std::llround(seconds / av_q2d(d.timeBase));
  if (av_seek_frame(d.fmt, d.stream, ts, AVSEEK_FLAG_BACKWARD) < 0 && av_seek_frame(d.fmt, -1, 0, AVSEEK_FLAG_BACKWARD) < 0) return false;
  avcodec_flush_buffers(d.codec);
  d.draining = false;
  d.synthPts = std::max(0.0, seconds);
  return true;
}

VideoSource::Step VideoSource::next() {
  Impl &d = *impl_;
  for (;;) {
    const int received = avcodec_receive_frame(d.codec, d.frame);
    if (received == 0) return Step::Frame;
    if (received == AVERROR_EOF) return Step::Eof;
    if (received != AVERROR(EAGAIN)) return Step::Error;
    if (d.draining) return Step::Eof;

    const int read = av_read_frame(d.fmt, d.pkt);
    if (read < 0) {
      if (read != AVERROR_EOF) return Step::Error;
      avcodec_send_packet(d.codec, nullptr);
      d.draining = true;
      continue;
    }
    if (d.pkt->stream_index == d.stream) avcodec_send_packet(d.codec, d.pkt);
    av_packet_unref(d.pkt);
  }
}

void VideoSource::timing(double &pts, double &duration) {
  Impl &d = *impl_;
  const int64_t ts = d.frame->best_effort_timestamp;
  pts = ts == AV_NOPTS_VALUE ? d.synthPts : (double)ts * av_q2d(d.timeBase);
#if LIBAVUTIL_VERSION_MAJOR >= 58
  const int64_t length = d.frame->duration;
#else
  const int64_t length = d.frame->pkt_duration;
#endif
  duration = length > 0 ? (double)length * av_q2d(d.timeBase) : 0.0;
  d.synthPts = pts + (duration > 0 ? duration : d.fallbackDuration);
}

double VideoSource::fallbackDuration() const { return impl_->fallbackDuration; }

double VideoSource::duration() const { return impl_->duration; }

bool VideoSource::convert(VideoFrame &out, int maxWidth, int maxHeight) {
  Impl &d = *impl_;
  const int w = d.frame->width, h = d.frame->height;
  if (w <= 0 || h <= 0) return false;
  double scale = 1.0;
  if (maxWidth > 0) scale = std::min(scale, (double)maxWidth / w);
  if (maxHeight > 0) scale = std::min(scale, (double)maxHeight / h);
  const int dw = std::max(1, (int)std::lround(w * scale));
  const int dh = std::max(1, (int)std::lround(h * scale));

  d.sws = sws_getCachedContext(d.sws, w, h, (AVPixelFormat)d.frame->format, dw, dh, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!d.sws) return false;

  out.width = dw;
  out.height = dh;
  const size_t bytes = (size_t)dw * (size_t)dh * 4;
  out.rgba.resize(bytes + 64);
  uint8_t *dst[4] = {out.rgba.data(), nullptr, nullptr, nullptr};
  int dstStride[4] = {dw * 4, 0, 0, 0};
  sws_scale(d.sws, d.frame->data, d.frame->linesize, 0, h, dst, dstStride);
  out.rgba.resize(bytes);
  return true;
}

} // namespace n8v::detail

#endif
