#include "qt_tree_backend.hpp"

#include "qt_icons.hpp"

#include "core/entry_lines.hpp"
#include "core/freedesktop_icon_theme.hpp"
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
#ifdef N8V_HAVE_BUNDLED_EMOJI
#include "bundle.hpp"
#include "bundle_n8v_emoji.h"
#endif
#include "core/tree/dispatch.hpp"
#include "core/tree/persistent.hpp"
#include "core/tree/props.hpp"
#include "core/tree/reconcile.hpp"
#include "core/widgets/page_badge.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRawFont>
#include <QScrollArea>
#include <QScrollBar>
#include <QSizePolicy>
#include <QSlider>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>
#ifdef N8V_HAVE_QT_MULTIMEDIA
#include <QAudioOutput>

#include "qt6multimedia_lazy_vars.h"
#include "qt6multimediawidgets_lazy_vars.h"
#include <QMediaPlayer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#endif
#include <QWidget>

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

const char qt_version_tag = 0;

namespace n8v::detail {
namespace {

bool drawsColorEmoji(const QRawFont &font) { return !font.fontTable("COLR").isEmpty() || !font.fontTable("CBDT").isEmpty() || !font.fontTable("sbix").isEmpty(); }

QString installedEmojiFamily() {
  const QStringList families = QFontDatabase::families();
  for (const QString &family : families) {
    if (!family.contains(QLatin1String("emoji"), Qt::CaseInsensitive)) continue;
    QFont font(family);
    font.setPixelSize(16);
    if (drawsColorEmoji(QRawFont::fromFont(font))) return family;
  }
  return QString();
}

QString bundledEmojiFamily() {
#ifdef N8V_HAVE_BUNDLED_EMOJI
  static const bundle::archive archive(bundle_n8v_emoji_archive());
  const auto entry = archive.find("Twemoji.Mozilla.ttf");
  if (!entry) return QString();
  const std::vector<std::byte> bytes = archive.load(*entry);
  const int id = QFontDatabase::addApplicationFontFromData(QByteArray(reinterpret_cast<const char *>(bytes.data()), (qsizetype)bytes.size()));
  if (id < 0) return QString();
  const QStringList families = QFontDatabase::applicationFontFamilies(id);
  return families.isEmpty() ? QString() : families.first();
#else
  return QString();
#endif
}

void installEmojiFallback() {
  QString family = installedEmojiFamily();
  if (family.isEmpty()) family = bundledEmojiFamily();
  if (family.isEmpty()) return;
  QFont font = QApplication::font();
  QStringList families = font.families();
  if (families.isEmpty()) families << font.family();
  const QString real = QFontInfo(font).family();
  if (!families.contains(real)) families << real;
  families << family;
  font.setFamilies(families);
  QApplication::setFont(font);
}

bool onDarkBackground(const QWidget *widget) { return widget->palette().color(QPalette::Window).lightness() < 128; }

} // namespace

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

constexpr std::chrono::milliseconds kScrollSettleTime{50};
constexpr std::chrono::milliseconds kScrollRequestTimeout{2000};
constexpr int kStickyBottomEpsilonPx = 24;
constexpr int kDefaultIconSize = 16;
constexpr int kSliderSteps = 1000;

QString qstr(std::string_view s) { return QString::fromUtf8(s.data(), (qsizetype)s.size()); }
QString qstr(const char *s) { return s ? QString::fromUtf8(s) : QString(); }

void warnOnce(bool &flag, const char *message) {
  if (flag) return;
  flag = true;
  std::fprintf(stderr, "[n8v] qt: %s\n", message);
}

Qt::Alignment hAlignFlag(n8v_align a) {
  switch (a) {
  case N8V_ALIGN_CENTER:
    return Qt::AlignHCenter;
  case N8V_ALIGN_END:
    return Qt::AlignRight;
  case N8V_ALIGN_START:
    break;
  }
  return Qt::AlignLeft;
}

Qt::Alignment vAlignFlag(n8v_align a) {
  switch (a) {
  case N8V_ALIGN_CENTER:
    return Qt::AlignVCenter;
  case N8V_ALIGN_END:
    return Qt::AlignBottom;
  case N8V_ALIGN_START:
    break;
  }
  return Qt::AlignTop;
}

struct ChildContext {
  Qt::Orientation orientation = Qt::Vertical;
  n8v_align hAlign = N8V_ALIGN_START;
  n8v_align vAlign = N8V_ALIGN_START;
};

class IdleTicker {
public:
  explicit IdleTicker(std::function<void()> onTimeout) : onTimeout_(std::move(onTimeout)), thread_([this] { run(); }) {}
  ~IdleTicker() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
  }

  void arm(int ms) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      deadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
      armed_ = true;
      fired_ = false;
    }
    cv_.notify_all();
  }

  bool disarm() {
    std::lock_guard<std::mutex> lock(mutex_);
    armed_ = false;
    return fired_;
  }

private:
  void run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!quit_) {
      if (!armed_) {
        cv_.wait(lock);
      } else if (cv_.wait_until(lock, deadline_) == std::cv_status::timeout && armed_ && std::chrono::steady_clock::now() >= deadline_) {
        armed_ = false;
        fired_ = true;
        lock.unlock();
        onTimeout_();
        lock.lock();
      }
    }
  }

  std::function<void()> onTimeout_;
  std::mutex mutex_;
  std::condition_variable cv_;
  std::chrono::steady_clock::time_point deadline_;
  bool armed_ = false, fired_ = false, quit_ = false;
  std::thread thread_;
};

class N8VFlowLayout final : public QBoxLayout {
public:
  explicit N8VFlowLayout(QWidget *parent) : QBoxLayout(LeftToRight, parent) {}

  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return lay(QRect(0, 0, width, 0), true); }
  QSize sizeHint() const override {
    QSize size;
    int n = 0;
    for (int i = 0; i < count(); ++i) {
      QLayoutItem *item = itemAt(i);
      if (item->isEmpty()) continue;
      const QSize hint = item->sizeHint();
      size.setWidth(size.width() + hint.width() + (n++ ? spacing() : 0));
      size.setHeight(qMax(size.height(), hint.height()));
    }
    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
  }
  QSize minimumSize() const override {
    QSize size;
    for (int i = 0; i < count(); ++i) {
      QLayoutItem *item = itemAt(i);
      if (item->isEmpty()) continue;
      size = size.expandedTo(item->minimumSize());
    }
    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
  }
  void setGeometry(const QRect &rect) override {
    QLayout::setGeometry(rect);
    lay(rect, false);
  }

private:
  int lay(const QRect &rect, bool measureOnly) const {
    const QMargins m = contentsMargins();
    const QRect area = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
    int x = area.x(), y = area.y(), lineHeight = 0;
    for (int i = 0; i < count(); ++i) {
      QLayoutItem *item = itemAt(i);
      if (item->isEmpty()) continue;
      const QSize hint = item->sizeHint();
      if (x > area.x() && x + hint.width() > area.right() + 1) {
        x = area.x();
        y += lineHeight + spacing();
        lineHeight = 0;
      }
      if (!measureOnly) item->setGeometry(QRect(QPoint(x, y), hint));
      x += hint.width() + spacing();
      lineHeight = qMax(lineHeight, hint.height());
    }
    return y + lineHeight - rect.y() + m.bottom();
  }
};

class N8VButton final : public QPushButton {
public:
  using QPushButton::QPushButton;
  PNode *node = nullptr;

  QSize sizeHint() const override {
    const QSize styled = QPushButton::sizeHint();
    const QFontMetrics metrics(font());
    int width = text().isEmpty() ? 0 : metrics.horizontalAdvance(text());
    if (!icon().isNull()) width += iconSize().width() + (text().isEmpty() ? 0 : 6);
    const int padding = isFlat() ? 16 : 24;
    return QSize(std::min(styled.width(), width + padding), styled.height());
  }
  QSize minimumSizeHint() const override { return sizeHint(); }

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    const bool wasDown = isDown();
    QPushButton::mouseReleaseEvent(event);
    if (wasDown && node && rect().contains(event->position().toPoint())) dispatch::activate(*node);
  }
  void keyReleaseEvent(QKeyEvent *event) override {
    const bool wasDown = isDown();
    QPushButton::keyReleaseEvent(event);
    if (wasDown && node && event->key() == Qt::Key_Space) dispatch::activate(*node);
  }
};

class N8VPanel final : public QFrame {
public:
  using QFrame::QFrame;
  bool card = false;

protected:
  void paintEvent(QPaintEvent *event) override {
    if (card) {
      QPainter painter(this);
      painter.setRenderHint(QPainter::Antialiasing);
      QColor fill = palette().color(QPalette::Base);
      QColor edge = palette().color(QPalette::Mid);
      const QColor window = palette().color(QPalette::Window);
      if (fill == window) fill = window.lightness() < 128 ? window.lighter(115) : window.darker(103);
      painter.setBrush(fill);
      painter.setPen(QPen(edge, 1));
      painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    }
    QFrame::paintEvent(event);
  }
};

class N8VRule final : public QFrame {
public:
  explicit N8VRule(QWidget *parent = nullptr) : QFrame(parent) { setFixedHeight(3); }
  QColor color;

protected:
  void paintEvent(QPaintEvent *) override {
    QColor line = color;
    if (!line.isValid()) {
      line = palette().color(QPalette::Text);
      line.setAlphaF(0.25);
    }
    QPainter painter(this);
    painter.fillRect(0, height() / 2, width(), 1, line);
  }
};

class N8VCollapseButton final : public QPushButton {
public:
  using QPushButton::QPushButton;
  std::function<void()> onClick;

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    const bool wasDown = isDown();
    QPushButton::mouseReleaseEvent(event);
    if (wasDown && onClick && rect().contains(event->position().toPoint())) onClick();
  }
};

class N8VSidebarDelegate final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  bool centered = false;

  int iconExtent = 40;

  void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
    if (!centered) {
      QStyledItemDelegate::paint(painter, option, index);
      return;
    }
    QStyleOptionViewItem plain = option;
    initStyleOption(&plain, index);
    const QIcon icon = plain.icon;
    plain.icon = QIcon();
    plain.text.clear();
    const QWidget *widget = option.widget;
    (widget ? widget->style() : QApplication::style())->drawControl(QStyle::CE_ItemViewItem, &plain, painter, widget);
    if (icon.isNull()) return;
    const QSize size = icon.actualSize(QSize(iconExtent, iconExtent)); // a small glyph stays small rather than being stretched
    const QRect target(QPoint(option.rect.center().x() - size.width() / 2, option.rect.center().y() - size.height() / 2), size);
    icon.paint(painter, target, Qt::AlignCenter, (option.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled);
  }
};

class N8VDocumentLabel final : public QLabel {
public:
  using QLabel::QLabel;

  void invalidateHint() {
    hintDirty_ = true;
    updateGeometry();
  }

  QSize sizeHint() const override {
    if (!wordWrap()) return QLabel::sizeHint();
    if (hintDirty_) {
      QTextDocument doc;
      doc.setDefaultFont(font());
      if (textFormat() == Qt::MarkdownText) doc.setMarkdown(text());
      else doc.setHtml(text());
      doc.setTextWidth(-1);
      idealHint_ = QSize((int)std::ceil(doc.idealWidth()) + 2, (int)std::ceil(doc.size().height()));
      hintDirty_ = false;
    }
    const QMargins m = contentsMargins();
    return idealHint_ + QSize(m.left() + m.right() + 2 * frameWidth(), m.top() + m.bottom() + 2 * frameWidth());
  }

protected:
  void changeEvent(QEvent *event) override {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange) hintDirty_ = true;
  }
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (event->button() == Qt::LeftButton) {
      const QString href = linkAt(event->position().toPoint());
      if (!href.isEmpty()) {
        openUrl(href.toStdString());
        event->accept();
        return;
      }
    }
    QLabel::mouseReleaseEvent(event);
  }

private:
  QString linkAt(const QPoint &point) const {
    QTextDocument doc;
    doc.setDefaultFont(font());
    doc.setTextWidth(contentsRect().width());
    if (textFormat() == Qt::MarkdownText) doc.setMarkdown(text());
    else doc.setHtml(text());
    return doc.documentLayout()->anchorAt(QPointF(point - contentsRect().topLeft()));
  }

  mutable bool hintDirty_ = true;
  mutable QSize idealHint_;
};

class N8VLabel final : public QLabel {
public:
  using QLabel::QLabel;
  PNode *node = nullptr;
  bool clickable = false;

  void invalidateHint() {
    hintDirty_ = true;
    updateGeometry();
  }

  QSize sizeHint() const override {
    if (!wordWrap()) return QLabel::sizeHint();
    if (hintDirty_) {
      QTextDocument doc;
      doc.setDefaultFont(font());
      doc.setHtml(text());
      doc.setTextWidth(-1);
      idealHint_ = QSize((int)std::ceil(doc.idealWidth()) + 2, (int)std::ceil(doc.size().height()));
      hintDirty_ = false;
    }
    const QMargins m = contentsMargins();
    return idealHint_ + QSize(m.left() + m.right() + 2 * frameWidth(), m.top() + m.bottom() + 2 * frameWidth());
  }

protected:
  void changeEvent(QEvent *event) override {
    QLabel::changeEvent(event);
    if (event->type() == QEvent::FontChange) hintDirty_ = true;
  }
  void mousePressEvent(QMouseEvent *event) override {
    QLabel::mousePressEvent(event);
    dragFrom_ = event->position().toPoint();
    dragLast_ = dragFrom_;
    dragged_ = false;
  }
  void mouseMoveEvent(QMouseEvent *event) override {
    QLabel::mouseMoveEvent(event);
    const auto *image = node ? propsOf<n8v_image_options>(*node) : nullptr;
    if (!image || !image->on_drag || !(event->buttons() & Qt::LeftButton)) return;
    const QPoint here = event->position().toPoint();
    if (!dragged_ && (here - dragFrom_).manhattanLength() < 4) return;
    dragged_ = true;
    dispatch::drag(*node, (float)(here.x() - dragLast_.x()), (float)(here.y() - dragLast_.y()));
    dragLast_ = here;
  }
  void mouseReleaseEvent(QMouseEvent *event) override {
    QLabel::mouseReleaseEvent(event);
    if (dragged_) {
      dragged_ = false;
      return;
    }
    if (clickable && node && event->button() == Qt::LeftButton) {
      if (width() > 0 && height() > 0) dispatch::activateAt(*node, (float)event->position().x() / (float)width(), (float)event->position().y() / (float)height());
      else dispatch::activate(*node);
    }
  }

private:
  QPoint dragFrom_, dragLast_;
  bool dragged_ = false;
  mutable bool hintDirty_ = true;
  mutable QSize idealHint_;
};

#ifdef N8V_HAVE_QT_MULTIMEDIA
class N8VVideoSurface final : public QWidget {
public:
  using QWidget::QWidget;
  QMediaPlayer *player = nullptr;
  QVideoSink *sink = nullptr;
  float radius = 0.0f;

  QSize sizeHint() const override { return QSize(480, 270); }

  bool pull() {
    if (!sink) return false;
    const QVideoFrame next = sink->videoFrame();
    if (!next.isValid() || (next.startTime() == lastStart_ && next.endTime() == lastEnd_)) return false;
    lastStart_ = next.startTime();
    lastEnd_ = next.endTime();
    const QImage image = next.toImage();
    if (image.isNull()) return false;
    frame_ = image;
    update();
    return true;
  }

protected:
  void paintEvent(QPaintEvent *) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()), radius, radius);
    painter.setClipPath(clip);
    painter.fillRect(rect(), Qt::black);
    if (frame_.isNull()) return;
    const QSize shown = frame_.size().scaled(size(), Qt::KeepAspectRatio);
    painter.drawImage(QRect(QPoint((width() - shown.width()) / 2, (height() - shown.height()) / 2), shown), frame_);
  }
  void mouseReleaseEvent(QMouseEvent *event) override {
    if (player && event->button() == Qt::LeftButton) {
      if (player->playbackState() == QMediaPlayer::PlayingState) player->pause();
      else player->play();
    }
    QWidget::mouseReleaseEvent(event);
  }

private:
  QImage frame_;
  qint64 lastStart_ = -2, lastEnd_ = -2;
};

bool multimediaAvailable() { return lzy_qt6multimedia_lazy_is_available() && lzy_qt6multimediawidgets_lazy_is_available(); }
#endif

#ifdef N8V_HAVE_QT_MULTIMEDIA
class N8VPlayButton final : public QPushButton {
public:
  using QPushButton::QPushButton;
  QMediaPlayer *player = nullptr;

protected:
  void mouseReleaseEvent(QMouseEvent *event) override {
    const bool wasDown = isDown();
    QPushButton::mouseReleaseEvent(event);
    if (wasDown && player && rect().contains(event->position().toPoint())) {
      if (player->playbackState() == QMediaPlayer::PlayingState) player->pause();
      else player->play();
    }
  }
};

QString clockText(qint64 milliseconds) {
  const qint64 seconds = milliseconds / 1000;
  return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
#endif

class N8VLineEdit final : public QLineEdit {
public:
  using QLineEdit::QLineEdit;
  PNode *node = nullptr;

protected:
  void keyPressEvent(QKeyEvent *event) override {
    QLineEdit::keyPressEvent(event);
    if (node && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) dispatch::submit(*node);
  }
};

class N8VPlainTextEdit final : public QPlainTextEdit {
public:
  using QPlainTextEdit::QPlainTextEdit;
  PNode *node = nullptr;

protected:
  void keyPressEvent(QKeyEvent *event) override {
    if (node) {
      int key = -1;
      if (event->key() == Qt::Key_Up) key = N8V_KEY_UP;
      else if (event->key() == Qt::Key_Down) key = N8V_KEY_DOWN;
      else if (event->key() == Qt::Key_Escape) key = N8V_KEY_ESCAPE;
      if (key >= 0) {
        const Qt::KeyboardModifiers m = event->modifiers();
        const unsigned mods = ((m & Qt::ShiftModifier) ? N8V_MOD_SHIFT : 0u) | ((m & Qt::ControlModifier) ? N8V_MOD_CTRL : 0u) | ((m & Qt::AltModifier) ? N8V_MOD_ALT : 0u);
        if (dispatch::key(*node, (n8v_key)key, mods)) {
          event->accept();
          return;
        }
      }
    }
    if (node && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
      const auto *o = propsOf<n8v_entry_options>(*node);
      if (o && enterSubmits(o->submit_mode, event->modifiers() & Qt::ControlModifier, event->modifiers() & Qt::ShiftModifier)) {
        dispatch::submit(*node);
        event->accept();
        return;
      }
    }
    QPlainTextEdit::keyPressEvent(event);
  }

  bool wantsPastedFiles(const QMimeData *source) const {
    const auto *o = node ? propsOf<n8v_entry_options>(*node) : nullptr;
    if (!o || !o->on_paste_files || !source) return false;
    if (source->hasUrls()) {
      for (const QUrl &url : source->urls())
        if (url.isLocalFile()) return true;
    }
    return !source->hasText() && pastedImageFormat(source) != nullptr;
  }
  static const char *pastedImageFormat(const QMimeData *source) {
    for (const char *format : {"image/png", "image/jpeg", "image/gif", "image/webp", "image/bmp"})
      if (source->hasFormat(QString::fromLatin1(format))) return format;
    return nullptr;
  }
  bool canInsertFromMimeData(const QMimeData *source) const override { return wantsPastedFiles(source) || QPlainTextEdit::canInsertFromMimeData(source); }
  void insertFromMimeData(const QMimeData *source) override {
    if (wantsPastedFiles(source)) {
      std::vector<std::string> paths;
      if (source->hasUrls()) {
        for (const QUrl &url : source->urls())
          if (url.isLocalFile()) paths.push_back(url.toLocalFile().toStdString());
      }
      if (paths.empty()) {
        const char *format = pastedImageFormat(source);
        const QByteArray bytes = format ? source->data(QString::fromLatin1(format)) : QByteArray();
        const std::string path = newPastedImagePath(format ? (std::strcmp(format, "image/jpeg") == 0 ? "jpg" : format + 6) : "png");
        QFile file(QString::fromStdString(path));
        if (!bytes.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()) paths.push_back(path);
      }
      if (!paths.empty()) {
        dispatch::pasteFiles(*node, paths);
        return;
      }
    }
    QPlainTextEdit::insertFromMimeData(source);
  }
};

class N8VRootWidget final : public QWidget {
public:
  using QWidget::QWidget;
  std::function<void(QObject *, bool)> onHover;
  std::function<void(QWidget *, bool)> onClickAway;

private:
  ulong lastPress_ = 0;

public:
  bool eventFilter(QObject *object, QEvent *event) override {
    if (onClickAway) {
      if (event->type() == QEvent::MouseButtonPress) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->timestamp() != lastPress_) {
          lastPress_ = mouse->timestamp();
          onClickAway(QApplication::widgetAt(mouse->globalPosition().toPoint()), false);
        }
      } else if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->timestamp() != lastPress_) {
          lastPress_ = key->timestamp();
          onClickAway(nullptr, true);
        }
      }
    }
    if (onHover) {
      if (event->type() == QEvent::Enter) onHover(object, true);
      else if (event->type() == QEvent::Leave) onHover(object, false);
    }
    return false;
  }
};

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
  QWidget *outer = nullptr;
  QWidget *content = nullptr;
  QBoxLayout *layout = nullptr;
  QScrollArea *scroll = nullptr;
  QWidget *widget = nullptr;
  int entryHeight = 0;

  // sidebar
  QWidget *panelRoot = nullptr;
  QLabel *titleLabel = nullptr;
  N8VCollapseButton *collapseButton = nullptr;
  N8VCollapseButton *collapseButtonBottom = nullptr;
  N8VSidebarDelegate *sidebarDelegate = nullptr;
  QWidget *titleRow = nullptr;
  QWidget *titleSpacer = nullptr;
  QWidget *rightSpacer = nullptr;
  N8VCollapseButton *headerButtons[2] = {nullptr, nullptr}; // left, right
  QListWidget *list = nullptr;
  QWidget *contentArea = nullptr;
  QBoxLayout *contentLayout = nullptr;
  // page
  QListWidgetItem *item = nullptr;

  bool floating = false;
  bool startStretch = false;
  bool endStretch = false;
  bool stickyBottom = false;
  bool stickyAtBottom = true;
  int stickyLastMax = 0;
  double percentW = 0.0;
  double percentH = 0.0;
  std::string lastItemsKey;
  std::string iconKey;
  const void *pixmapSource = nullptr;
#ifdef N8V_HAVE_QT_MULTIMEDIA
  QMediaPlayer *player = nullptr;
  bool autoPaused = false;
  QAudioOutput *audio = nullptr;
  QSlider *seek = nullptr;
  int seekSet = 0;
  QPushButton *playButton = nullptr;
  QLabel *timeLabel = nullptr;
#endif
  std::string videoSource;
  std::string registeredId;

  BoundValue lastValue;

  std::vector<NativeNode *> kids;
  ChildContext ctx;
};

struct PendingScroll {
  NativeScrollRequest request;
  std::chrono::steady_clock::time_point requestedAt = std::chrono::steady_clock::now();
};

n8v_sizing fitSizing() { return n8v_sizing_fit(0.0f, 0.0f); }
n8v_sizing growSizing() { return n8v_sizing_grow(0.0f, 0.0f); }

n8v_sizing sizingFor(const NativeNode &nn, bool horizontal) {
  return std::visit(
    Overloaded{
      [&](const n8v_flex_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_panel_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_floating_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_document_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_icon_options &o) { return horizontal ? o.width : o.height; },
      [&](const n8v_image_options &o) { return horizontal ? o.width : o.height; },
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
      [&](const n8v_entry_options &o) {
        if (horizontal) return growSizing();
        return o.multiline && nn.entryHeight > 0 ? n8v_sizing_fixed((float)nn.entryHeight) : fitSizing();
      },
      [&](const n8v_dropdown_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const n8v_tabs_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const n8v_slider_options &) { return horizontal ? growSizing() : fitSizing(); },
      [&](const auto &) { return fitSizing(); },
    },
    nn.node->current.props
  );
}

ChildContext contextFor(const NativeNode &parent) {
  ChildContext c;
  if (!parent.node) return c;
  std::visit(
    Overloaded{
      [&](const n8v_flex_options &o) {
        c.orientation = o.direction == N8V_DIRECTION_HORIZONTAL ? Qt::Horizontal : Qt::Vertical;
        c.hAlign = o.h_align;
        c.vAlign = o.v_align;
      },
      [&](const n8v_panel_options &o) {
        c.orientation = o.direction == N8V_DIRECTION_HORIZONTAL ? Qt::Horizontal : Qt::Vertical;
        c.hAlign = o.h_align;
        c.vAlign = o.v_align;
      },
      [](const auto &) {},
    },
    parent.node->current.props
  );
  return c;
}

void attachFraction(n8v_attach_point p, double &fx, double &fy) {
  switch (p) {
  case N8V_ATTACH_POINT_LEFT_TOP:
    fx = 0.0, fy = 0.0;
    break;
  case N8V_ATTACH_POINT_LEFT_CENTER:
    fx = 0.0, fy = 0.5;
    break;
  case N8V_ATTACH_POINT_LEFT_BOTTOM:
    fx = 0.0, fy = 1.0;
    break;
  case N8V_ATTACH_POINT_CENTER_TOP:
    fx = 0.5, fy = 0.0;
    break;
  case N8V_ATTACH_POINT_CENTER_CENTER:
    fx = 0.5, fy = 0.5;
    break;
  case N8V_ATTACH_POINT_CENTER_BOTTOM:
    fx = 0.5, fy = 1.0;
    break;
  case N8V_ATTACH_POINT_RIGHT_TOP:
    fx = 1.0, fy = 0.0;
    break;
  case N8V_ATTACH_POINT_RIGHT_CENTER:
    fx = 1.0, fy = 0.5;
    break;
  case N8V_ATTACH_POINT_RIGHT_BOTTOM:
    fx = 1.0, fy = 1.0;
    break;
  }
}

QString escapeHtml(std::string_view text) { return qstr(text).toHtmlEscaped(); }

QPixmap pixmapFromDecoded(const DecodedImage *image) {
  QImage qImage(image->rgba, image->width, image->height, image->width * 4, QImage::Format_RGBA8888);
  return QPixmap::fromImage(qImage);
}

class QtTreeBackend final : public Backend, public tree::TreeOps {
public:
  ~QtTreeBackend() override { shutdown(); }

  bool supportsFlexWrap() const override { return true; }

  bool initialize(int width, int height, std::string_view title) override {
    static int argc = 0;
    static char *argv[] = {nullptr};
    app_ = std::make_unique<QApplication>(argc, argv);
    idleTicker_ = std::make_unique<IdleTicker>([this] { wake(); });
    installEmojiFallback();

    window_ = new N8VRootWidget();
    window_->setWindowTitle(qstr(title));
    window_->resize(width, height);
    rootLayout_ = new QVBoxLayout(window_);
    rootLayout_->setContentsMargins(0, 0, 0, 0);
    rootLayout_->setSpacing(0);
    window_->onHover = [this](QObject *object, bool entered) {
      auto it = watched_.find(object);
      if (it != watched_.end()) setHover(*it->second, entered);
    };
    window_->onClickAway = [this](QWidget *under, bool escape) { dismissFloating(under, escape); };
    app_->installEventFilter(window_);

    root_.outer = window_;
    root_.content = window_;
    root_.layout = rootLayout_;
    window_->show();
    return true;
  }

  bool pumpEvents() override {
    const bool busy = settleFrames_ > 0 || popoverOpen_ || videoPlaying_ || !pendingScrolls_.empty() || !pendingFocus_.empty();
    idleTicker_->arm(busy ? kBusyFrameMs : kIdleFrameMs);
    QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    const bool timedOut = idleTicker_->disarm();
    QCoreApplication::processEvents(QEventLoop::AllEvents);
    bool activity = !timedOut;
    if (activity) settleFrames_ = kSettleFrames;
    else if (settleFrames_ > 0) --settleFrames_;
    return window_->isVisible();
  }

  bool prefersDark() const override { return window_ && window_->palette().color(QPalette::Window).lightness() < 128; }

  void wake() override {
    if (app_) QMetaObject::invokeMethod(app_.get(), [] {}, Qt::QueuedConnection);
  }

  bool windowFocused() const override { return window_ && window_->isActiveWindow(); }

  void raiseWindow() override {
    if (!window_) return;
    window_->setWindowState(window_->windowState() & ~Qt::WindowMinimized);
    window_->show();
    window_->raise();
    window_->activateWindow();
  }

  bool pointerDown() const override { return false; }
  Clay_Dimensions windowSize() const override { return {(float)window_->width(), (float)window_->height()}; }
  Clay_Dimensions measureText(std::string_view, FontFamily, uint16_t, bool, bool) const override { return {0, 0}; }

  bool rendersFromClay() const override { return false; }
  bool rendersNativeChrome() const override { return true; }
  tree::TreeOps *treeOps() override { return this; }
  void present(Clay_RenderCommandArray) override {}
  void setCursor(CursorKind) override {}

  void beginFrame() override { pollNative(); }

  void commitFrame() override {
    if (++frames_ == 30 && std::getenv("N8V_QT_DUMP")) dumpWidget(window_, 0);
    updatePercentSizes();
    updateFloating();
    applyStickyBottom();
    resolvePendingScrolls();
    resolvePendingFocus();
  }

  bool isHovered(std::string_view id) const override { return hovered_.count(std::string(id)) != 0; }

  bool visibleChildren(std::string_view containerId, float margin, const std::function<void(std::string_view, float, float)> &visit) const override {
    auto container = byId_.find(std::string(containerId));
    if (container == byId_.end() || !container->second->scroll || !container->second->content) return false;
    const NativeNode &c = *container->second;
    const double viewTop = c.scroll->verticalScrollBar()->value();
    const double viewHeight = c.scroll->viewport()->height();
    if (viewHeight <= 0.0) return false;
    for (const NativeNode *kid : c.kids) {
      if (kid->floating || !kid->outer) continue;
      const char *id = tree::idOf(kid->node->current.props);
      if (!id || !*id) continue;
      const double top = (double)kid->outer->mapTo(c.content, QPoint(0, 0)).y() - viewTop;
      const double height = kid->outer->height();
      if (top + height >= -margin && top <= viewHeight + margin) visit(id, (float)top, (float)height);
    }
    return true;
  }

  bool scrollState(std::string_view containerId, float &offsetX, float &offsetY, float &viewWidth, float &viewHeight) const override {
    auto container = byId_.find(std::string(containerId));
    if (container == byId_.end() || !container->second->scroll) return false;
    const NativeNode &c = *container->second;
    offsetX = (float)c.scroll->horizontalScrollBar()->value();
    offsetY = (float)c.scroll->verticalScrollBar()->value();
    viewWidth = (float)c.scroll->viewport()->width();
    viewHeight = (float)c.scroll->viewport()->height();
    return viewWidth > 0.0f && viewHeight > 0.0f;
  }

  void requestScroll(const NativeScrollRequest &request) override { pendingScrolls_.push_back(PendingScroll{request, std::chrono::steady_clock::now()}); }

  void requestFocus(std::string_view id) override { pendingFocus_.push_back(PendingFocus{std::string(id), 0}); }

  bool showMessageDialog(const MessageDialogRequest &request, MessageDialogDone done) override {
    if (!window_) return false;
    QMessageBox::Icon icon = request.kind == N8V_MESSAGE_DIALOG_ERROR     ? QMessageBox::Critical
                             : request.kind == N8V_MESSAGE_DIALOG_WARNING ? QMessageBox::Warning
                                                                          : QMessageBox::Information;
    QMessageBox box(icon, qstr(request.title), qstr(request.message), QMessageBox::NoButton, window_);
    std::vector<QPushButton *> buttons;
    for (const MessageDialogButton &b : request.buttons)
      buttons.push_back(box.addButton(qstr(b.label), b.destructive ? QMessageBox::DestructiveRole : QMessageBox::ActionRole));
    box.setDefaultButton(buttons.front());
    box.exec();
    int pressed = -1;
    for (size_t i = 0; i < buttons.size(); ++i) {
      if (box.clickedButton() == buttons[i]) pressed = static_cast<int>(i);
    }
    done(pressed);
    return true;
  }

  bool showFileDialog(const FileDialogRequest &request, FileDialogDone done) override {
    if (!window_) return false;
    const QString title = request.title.empty() ? QString() : qstr(request.title);
    const QString filter = request.filters.empty() ? QString() : qstr(joinFilters(request.filters));
    QString dir = qstr(request.initialDir);
    FileDialogResult result;

    switch (request.kind) {
    case N8V_FILE_DIALOG_OPEN_FILE:
      if (request.multiple) {
        for (const QString &p : QFileDialog::getOpenFileNames(window_, title, dir, filter)) result.paths.push_back(p.toStdString());
      } else {
        const QString p = QFileDialog::getOpenFileName(window_, title, dir, filter);
        if (!p.isEmpty()) result.paths.push_back(p.toStdString());
      }
      break;
    case N8V_FILE_DIALOG_SAVE_FILE: {
      if (!request.defaultName.empty()) dir = dir.isEmpty() ? qstr(request.defaultName) : QDir(dir).filePath(qstr(request.defaultName));
      const QString p = QFileDialog::getSaveFileName(window_, title, dir, filter);
      if (!p.isEmpty()) result.paths.push_back(p.toStdString());
      break;
    }
    case N8V_FILE_DIALOG_OPEN_FOLDER: {
      const QString p = QFileDialog::getExistingDirectory(window_, title, dir);
      if (!p.isEmpty()) result.paths.push_back(p.toStdString());
      break;
    }
    }
    result.status = result.paths.empty() ? FileDialogResult::Status::Cancelled : FileDialogResult::Status::Done;
    done(std::move(result));
    return true;
  }

  void shutdown() override {
    if (window_) {
      delete window_;
      window_ = nullptr;
    }
    app_.reset();
  }

  void create(PNode &node) override {
    auto *nn = new NativeNode;
    nn->node = &node;
    node.handle = nn;
    live_.insert(&node);
    build(*nn);
    apply(*nn);
    registerId(*nn);
  }

  void update(PNode &node, const OwnedProps &, unsigned) override {
    NativeNode &nn = *native(node);
    apply(nn);
    registerId(nn);
    if (nn.parentNode && nn.kind() != Kind::Page && !isSidebarDecoration(nn.kind())) layoutChild(nn);
    for (NativeNode *kid : nn.kids) refreshChild(nn, *kid);
    updateStretches(nn);
    if (nn.kind() == Kind::Sidebar) {
      for (NativeNode *kid : nn.kids)
        if (kid->kind() == Kind::Page) apply(*kid);
      syncSidebarSelection(nn);
    }
  }

  void insert(PNode &parent, PNode &child, size_t index) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    c.parentNode = &p;
    p.kids.insert(p.kids.begin() + (ptrdiff_t)index, &c);
    attach(p, c, index);
    refreshChild(p, c);
    updateStretches(p);
    afterKidsChanged(p);
  }

  void move(PNode &parent, PNode &child, size_t index) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    detach(p, c);
    p.kids.erase(std::find(p.kids.begin(), p.kids.end(), &c));
    p.kids.insert(p.kids.begin() + (ptrdiff_t)index, &c);
    attach(p, c, index);
    refreshChild(p, c);
    updateStretches(p);
    afterKidsChanged(p);
  }

  void remove(PNode &parent, PNode &child) override {
    NativeNode &p = nativeOrRoot(parent);
    NativeNode &c = *native(child);
    detach(p, c);
    p.kids.erase(std::find(p.kids.begin(), p.kids.end(), &c));
    c.parentNode = nullptr;
    updateStretches(p);
    afterKidsChanged(p);
  }

  void destroy(PNode &node) override {
    NativeNode *nn = native(node);
    if (!nn) return;
    unregisterId(*nn);
    live_.erase(&node);
    delete nn->item;
    if (nn->kind() == Kind::Page) delete nn->content;
    else delete nn->outer;
    delete nn;
    node.handle = nullptr;
  }

private:
  using Kind = NativeKind;

  NativeNode *native(PNode &node) const { return static_cast<NativeNode *>(node.handle); }
  NativeNode &nativeOrRoot(PNode &node) { return node.parent ? *native(node) : root_; }

  void build(NativeNode &nn);
  void apply(NativeNode &nn);
  void applyFlex(NativeNode &nn, const n8v_flex_options &o);
  void applyPanel(NativeNode &nn, const n8v_panel_options &o);
  void applyButton(NativeNode &nn, const n8v_button_options &o);
  void applyText(NativeNode &nn, const n8v_text_options &o);
  void applySidebar(NativeNode &nn, const n8v_sidebar_options &o);
  void applyPage(NativeNode &nn, const n8v_page_options &o);

  void attach(NativeNode &parent, NativeNode &child, size_t index);
  void detach(NativeNode &parent, NativeNode &child);
  QBoxLayout *layoutFor(NativeNode &parent);
  int layoutIndex(NativeNode &parent, size_t kidIndex) const;
  size_t pageIndex(NativeNode &sidebar, NativeNode &page) const;
  void refreshChild(NativeNode &parent, NativeNode &child);
  void layoutChild(NativeNode &child);
  void updateStretches(NativeNode &container);
  void afterKidsChanged(NativeNode &container);
  void syncSidebarSelection(NativeNode &sidebar);
  void setScrolled(NativeNode &nn, bool wantScrolled, bool horizontal, bool vertical);

  void registerId(NativeNode &nn);
  void unregisterId(NativeNode &nn);
  void setHover(NativeNode &nn, bool hovered);

  static void dumpWidget(QWidget *w, int depth) {
    const QRect g = w->geometry();
    std::fprintf(stderr, "%*s%s @%d,%d %dx%d%s\n", depth * 2, "", w->metaObject()->className(), g.x(), g.y(), g.width(), g.height(), w->isVisible() ? "" : " (hidden)");
    for (QObject *child : w->children())
      if (auto *cw = qobject_cast<QWidget *>(child)) dumpWidget(cw, depth + 1);
  }

  BoundValue readWidget(NativeNode &nn);

  static bool isSidebarDecoration(NativeKind kind) { return kind == NativeKind::SidebarSection || kind == NativeKind::SidebarDivider; }
  static bool isActionPage(const NativeNode &node) {
    const auto *o = node.node ? std::get_if<n8v_page_options>(&node.node->current.props) : nullptr;
    return o && o->action;
  }
  size_t rowIndex(NativeNode &sidebar, NativeNode &child) const;
  void pollNative();
  void updateMultilineHeight(NativeNode &nn);
  void updatePercentSizes();
  void updateFloating();
  void dismissFloating(QWidget *under, bool escape) {
    std::vector<PNode *> dismissed;
    for (PNode *pn : live_) {
      const auto *o = propsOf<n8v_floating_options>(*pn);
      if (!o || !o->on_dismiss) continue;
      NativeNode &nn = *native(*pn);
      if (!nn.outer) continue;
      if (!escape) {
        auto inside = [&](QWidget *w) { return w && under && (under == w || w->isAncestorOf(under)); };
        const bool atTop = !nn.parentNode || nn.parentNode->kind() == Kind::Root;
        QWidget *host = atTop ? nullptr : (nn.parentNode->outer ? nn.parentNode->outer : nn.parentNode->content);
        if (inside(nn.outer) || inside(host)) continue;
      }
      dismissed.push_back(pn);
    }
    for (PNode *pn : dismissed)
      if (live_.count(pn)) dispatch::dismiss(*pn);
  }
  void applyStickyBottom();
  void resolvePendingScrolls();
  void resolvePendingFocus();

  QIcon iconFor(const char *name, int pixelSize, QWidget *reference, n8v::Color tint);

  std::unique_ptr<QApplication> app_;
  std::unique_ptr<IdleTicker> idleTicker_;
  static constexpr int kBusyFrameMs = 16, kIdleFrameMs = 250, kSettleFrames = 4;
  int settleFrames_ = 0;
  bool popoverOpen_ = false;
  bool videoPlaying_ = false;
  N8VRootWidget *window_ = nullptr;
  QVBoxLayout *rootLayout_ = nullptr;
  NativeNode root_;
  std::unordered_set<PNode *> live_;
  std::unordered_map<std::string, NativeNode *> byId_;
  struct PendingFocus {
    std::string id;
    int framesWaited;
  };
  std::vector<PendingFocus> pendingFocus_;
  std::unordered_map<QObject *, NativeNode *> watched_;
  std::unordered_set<std::string> hovered_;
  std::vector<PendingScroll> pendingScrolls_;
  bool warnedPercent_ = false;
  int frames_ = 0;
};

QBoxLayout *QtTreeBackend::layoutFor(NativeNode &parent) { return parent.kind() == Kind::Sidebar ? parent.contentLayout : parent.layout; }

int QtTreeBackend::layoutIndex(NativeNode &parent, size_t kidIndex) const {
  int index = parent.startStretch ? 1 : 0;
  for (size_t i = 0; i < kidIndex; ++i)
    if (!parent.kids[i]->floating) ++index;
  return index;
}

size_t QtTreeBackend::rowIndex(NativeNode &sidebar, NativeNode &child) const {
  size_t index = 0;
  for (NativeNode *kid : sidebar.kids) {
    if (kid == &child) break;
    if (kid->kind() == Kind::Page || isSidebarDecoration(kid->kind())) ++index;
  }
  return index;
}

size_t QtTreeBackend::pageIndex(NativeNode &sidebar, NativeNode &page) const {
  size_t index = 0;
  for (NativeNode *kid : sidebar.kids) {
    if (kid == &page) break;
    if (kid->kind() == Kind::Page && !isActionPage(*kid)) ++index;
  }
  return index;
}

void QtTreeBackend::attach(NativeNode &parent, NativeNode &child, size_t index) {
  if (parent.kind() == Kind::Sidebar && child.kind() == Kind::Page) {
    parent.list->insertItem((int)rowIndex(parent, child), child.item);
    parent.contentLayout->addWidget(child.content);
    return;
  }
  if (parent.kind() == Kind::Sidebar && isSidebarDecoration(child.kind())) {
    parent.list->insertItem((int)rowIndex(parent, child), child.item);
    if (child.kind() == Kind::SidebarDivider) {
      auto *line = new N8VRule();
      parent.list->setItemWidget(child.item, line);
    } else {
      auto *heading = new QLabel(child.item->data(Qt::UserRole).toString());
      QColor faint = parent.list->palette().color(QPalette::Text);
      faint.setAlphaF(0.6);
      heading->setStyleSheet(QString("font-weight: bold; color: rgba(%1,%2,%3,%4); padding: 12px 12px 4px 12px; background: transparent;")
                               .arg(faint.red())
                               .arg(faint.green())
                               .arg(faint.blue())
                               .arg(faint.alphaF(), 0, 'f', 3));
      heading->setAttribute(Qt::WA_TransparentForMouseEvents);
      parent.list->setItemWidget(child.item, heading);
    }
    return;
  }
  if (child.floating) return;
  layoutFor(parent)->insertWidget(layoutIndex(parent, index), child.outer);
  child.outer->show();
}

void QtTreeBackend::detach(NativeNode &parent, NativeNode &child) {
  if (parent.kind() == Kind::Sidebar && child.kind() == Kind::Page) {
    parent.list->takeItem(parent.list->row(child.item));
    parent.contentLayout->removeWidget(child.content);
    child.content->hide();
    child.content->setParent(nullptr);
    return;
  }
  if (parent.kind() == Kind::Sidebar && isSidebarDecoration(child.kind())) {
    parent.list->removeItemWidget(child.item);
    parent.list->takeItem(parent.list->row(child.item));
    return;
  }
  QWidget *w = child.outer;
  w->hide();
  if (!child.floating) layoutFor(parent)->removeWidget(w);
  w->setParent(nullptr);
}

void QtTreeBackend::refreshChild(NativeNode &parent, NativeNode &child) {
  child.ctx = contextFor(parent);
  if (child.kind() != Kind::Page && !isSidebarDecoration(child.kind())) layoutChild(child);
}

void QtTreeBackend::layoutChild(NativeNode &c) {
  if (!c.node || !c.outer || c.floating || !c.parentNode) return;
  const bool horizontalMain = c.ctx.orientation == Qt::Horizontal;
  QWidget *w = c.outer;

  struct Axis {
    QSizePolicy::Policy policy = QSizePolicy::Preferred;
    int minimum = 0;
    int maximum = QWIDGETSIZE_MAX;
    bool grow = false;
    double percent = 0.0;
  };
  auto resolve = [&](const n8v_sizing &s) {
    Axis a;
    switch (s.mode) {
    case N8V_SIZING_FIT:
      if (s.min > 0.0f) a.minimum = (int)s.min;
      if (s.max > 0.0f) a.maximum = (int)s.max;
      break;
    case N8V_SIZING_GROW:
      a.policy = QSizePolicy::Expanding;
      a.grow = true;
      if (s.min > 0.0f) a.minimum = (int)s.min;
      if (s.max > 0.0f) a.maximum = (int)s.max;
      break;
    case N8V_SIZING_FIXED:
      a.policy = QSizePolicy::Fixed;
      a.minimum = a.maximum = std::max(0, (int)s.value);
      break;
    case N8V_SIZING_PERCENT:
      a.policy = QSizePolicy::Expanding;
      a.percent = s.value;
      break;
    }
    return a;
  };
  const Axis ax = resolve(sizingFor(c, true));
  const Axis ay = resolve(sizingFor(c, false));

  w->setMinimumWidth(ax.minimum);
  w->setMaximumWidth(ax.maximum);
  w->setMinimumHeight(ay.minimum);
  w->setMaximumHeight(ay.maximum);
  QSizePolicy policy = w->sizePolicy();
  policy.setHorizontalPolicy(ax.policy);
  policy.setVerticalPolicy(ay.policy);
  w->setSizePolicy(policy);
  c.percentW = ax.percent;
  c.percentH = ay.percent;

  QBoxLayout *layout = layoutFor(*c.parentNode);
  if (!layout) return;
  Qt::Alignment flags;
  if (horizontalMain && !ay.grow) flags |= vAlignFlag(c.ctx.vAlign);
  if (!horizontalMain && !ax.grow) flags |= hAlignFlag(c.ctx.hAlign);
  layout->setAlignment(w, flags);
  layout->setStretchFactor(w, (horizontalMain ? ax.grow : ay.grow) ? 1 : 0);

  if (c.scroll) {
    const bool fit = sizingFor(c, true).mode == N8V_SIZING_FIT || sizingFor(c, false).mode == N8V_SIZING_FIT;
    c.scroll->setSizeAdjustPolicy(fit ? QAbstractScrollArea::AdjustToContents : QAbstractScrollArea::AdjustIgnored);
  }
}

void QtTreeBackend::updateStretches(NativeNode &container) {
  const Kind kind = container.kind();
  if (kind != Kind::Root && kind != Kind::Flex && kind != Kind::Panel && kind != Kind::Floating && kind != Kind::Page) return;
  QBoxLayout *layout = container.layout;

  if (container.endStretch) delete layout->takeAt(layout->count() - 1);
  if (container.startStretch) delete layout->takeAt(0);
  container.startStretch = container.endStretch = false;

  const ChildContext cc = contextFor(container);
  const bool horizontal = cc.orientation == Qt::Horizontal;
  const n8v_align mainAlign = horizontal ? cc.hAlign : cc.vAlign;
  bool anyGrow = false;
  for (NativeNode *kid : container.kids) {
    if (kid->floating) continue;
    const n8v_sizing s = sizingFor(*kid, horizontal);
    if (s.mode == N8V_SIZING_GROW || s.mode == N8V_SIZING_PERCENT) anyGrow = true;
  }
  if (anyGrow) return;
  if (mainAlign == N8V_ALIGN_CENTER || mainAlign == N8V_ALIGN_END) {
    layout->insertStretch(0, 1);
    container.startStretch = true;
  }
  if (mainAlign == N8V_ALIGN_START || mainAlign == N8V_ALIGN_CENTER) {
    layout->addStretch(1);
    container.endStretch = true;
  }
}

void QtTreeBackend::afterKidsChanged(NativeNode &container) {
  if (container.kind() == Kind::Sidebar) {
    for (NativeNode *kid : container.kids)
      if (kid->kind() == Kind::Page) kid->content->setVisible(!kid->kids.empty());
    syncSidebarSelection(container);
  } else if (container.kind() == Kind::Page) {
    container.content->setVisible(!container.kids.empty());
  }
}

void QtTreeBackend::syncSidebarSelection(NativeNode &sidebar) {
  if (!sidebar.list) return;
  int selected = 0;
  if (const int *bound = std::get_if<int>(&sidebar.node->bound)) selected = *bound;
  int pageNumber = 0;
  for (NativeNode *kid : sidebar.kids) {
    if (kid->kind() != Kind::Page || isActionPage(*kid)) continue;
    if (pageNumber++ == selected) {
      sidebar.list->setCurrentItem(kid->item);
      break;
    }
  }
  sidebar.lastValue = readWidget(sidebar);
  for (NativeNode *kid : sidebar.kids)
    if (kid->kind() == Kind::Page) kid->content->setVisible(!kid->kids.empty());
}

void QtTreeBackend::setScrolled(NativeNode &nn, bool want, bool horizontal, bool vertical) {
  auto replaceOuter = [&](QWidget *replacement) {
    QWidget *old = nn.outer;
    if (nn.parentNode && layoutFor(*nn.parentNode)) {
      QBoxLayout *layout = layoutFor(*nn.parentNode);
      const int index = layout->indexOf(old);
      layout->removeWidget(old);
      old->setParent(nullptr);
      layout->insertWidget(index, replacement);
      replacement->show();
    }
    watched_.erase(old);
    nn.outer = replacement;
  };
  if (want && !nn.scroll) {
    auto *scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget *inner = nn.outer;
    replaceOuter(scroll);
    scroll->setWidget(inner);
    nn.scroll = scroll;
  } else if (!want && nn.scroll) {
    QScrollArea *scroll = nn.scroll;
    QWidget *inner = scroll->takeWidget();
    replaceOuter(inner);
    delete scroll;
    nn.scroll = nullptr;
  }
  if (nn.scroll) {
    if (QWidget *content = nn.scroll->widget()) content->setSizePolicy(horizontal ? QSizePolicy::Preferred : QSizePolicy::Ignored, content->sizePolicy().verticalPolicy());
    nn.scroll->setHorizontalScrollBarPolicy(horizontal ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    nn.scroll->setVerticalScrollBarPolicy(vertical ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
  }
}

void QtTreeBackend::unregisterId(NativeNode &nn) {
  if (nn.outer) watched_.erase(nn.outer);
  if (nn.registeredId.empty()) return;
  auto it = byId_.find(nn.registeredId);
  if (it != byId_.end() && it->second == &nn) byId_.erase(it);
  hovered_.erase(nn.registeredId);
  nn.registeredId.clear();
}

void QtTreeBackend::registerId(NativeNode &nn) {
  const char *id = tree::idOf(nn.node->current.props);
  const std::string wanted = id ? id : "";
  if (wanted != nn.registeredId) {
    if (!nn.registeredId.empty()) {
      auto it = byId_.find(nn.registeredId);
      if (it != byId_.end() && it->second == &nn) byId_.erase(it);
      hovered_.erase(nn.registeredId);
    }
    nn.registeredId = wanted;
    if (!wanted.empty()) byId_[wanted] = &nn;
  }
  const auto *flex = propsOf<n8v_flex_options>(*nn.node);
  if (nn.outer && (!wanted.empty() || (flex && flex->on_hover))) {
    watched_.erase(nn.outer);
    watched_[nn.outer] = &nn;
    if (nn.content && nn.content != nn.outer) watched_[nn.content] = &nn;
  }
}

void QtTreeBackend::setHover(NativeNode &nn, bool hovered) {
  if (!live_.count(nn.node)) return;
  if (!nn.registeredId.empty()) {
    if (hovered) hovered_.insert(nn.registeredId);
    else hovered_.erase(nn.registeredId);
  }
  dispatch::hover(*nn.node, hovered);
}

BoundValue QtTreeBackend::readWidget(NativeNode &nn) {
  switch (nn.kind()) {
  case Kind::Checkbox:
    return static_cast<QCheckBox *>(nn.widget)->isChecked();
  case Kind::Toggle:
    return static_cast<QPushButton *>(nn.widget)->isChecked();
  case Kind::Radio:
    return static_cast<QRadioButton *>(nn.widget)->isChecked();
  case Kind::Entry:
    if (const auto *entry = propsOf<n8v_entry_options>(*nn.node); entry && entry->multiline) return static_cast<QPlainTextEdit *>(nn.widget)->toPlainText().toStdString();
    return static_cast<QLineEdit *>(nn.widget)->text().toStdString();
  case Kind::Dropdown:
    return static_cast<QComboBox *>(nn.widget)->currentIndex();
  case Kind::Tabs:
    return static_cast<QTabBar *>(nn.widget)->currentIndex();
  case Kind::Slider:
    return (float)static_cast<QSlider *>(nn.widget)->value();
  case Kind::Sidebar: {
    if (!nn.list) return 0;
    int pageNumber = 0;
    for (NativeNode *kid : nn.kids) {
      if (kid->kind() != Kind::Page || isActionPage(*kid)) continue;
      if (kid->item == nn.list->currentItem()) return pageNumber;
      ++pageNumber;
    }
    return 0;
  }
  default:
    return {};
  }
}

void QtTreeBackend::updateMultilineHeight(NativeNode &nn) {
  const auto *o = propsOf<n8v_entry_options>(*nn.node);
  if (!o || !o->multiline) return;
  auto *edit = static_cast<QPlainTextEdit *>(nn.widget);
  const EntryLines lines = entryLines(*o);
  int count = lines.min;
  if (!lines.fixed) count = std::clamp((int)std::ceil(edit->document()->size().height()), lines.min, lines.max);
  const int chrome = 2 * edit->frameWidth() + (int)std::ceil(2 * edit->document()->documentMargin()) + 2;
  const int height = chrome + count * edit->fontMetrics().lineSpacing();
  const bool overflowing = (int)std::ceil(edit->document()->size().height()) > lines.max;
  edit->setVerticalScrollBarPolicy(lines.fixed || overflowing ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
  if (height == nn.entryHeight) return;
  nn.entryHeight = height;
  if (nn.parentNode) layoutChild(nn);
}

void QtTreeBackend::pollNative() {
  const std::vector<PNode *> nodes(live_.begin(), live_.end());
  videoPlaying_ = false;
  for (PNode *pn : nodes) {
    NativeNode &nn = *native(*pn);
#ifdef N8V_HAVE_QT_MULTIMEDIA
    if (nn.kind() == Kind::Video && nn.player && nn.widget) {
      auto *surface = static_cast<N8VVideoSurface *>(nn.widget);
      const bool seen = surface->isVisible() && !surface->visibleRegion().isEmpty();
      const bool playing = nn.player->playbackState() == QMediaPlayer::PlayingState;
      if (!seen && playing) {
        nn.player->pause();
        nn.autoPaused = true;
      } else if (seen && nn.autoPaused) {
        nn.player->play();
        nn.autoPaused = false;
      }
      if (seen && playing) videoPlaying_ = true;
      if (seen) surface->pull();
    }
#endif
#ifdef N8V_HAVE_QT_MULTIMEDIA
    if ((nn.kind() == Kind::Video || nn.kind() == Kind::Audio) && nn.player && nn.seek) {
      const qint64 duration = nn.player->duration();
      if (nn.seek->value() != nn.seekSet) {
        if (duration > 0) nn.player->setPosition(duration * nn.seek->value() / 1000);
        nn.seekSet = nn.seek->value();
      } else if (duration > 0 && !nn.seek->isSliderDown()) {
        nn.seekSet = (int)(nn.player->position() * 1000 / duration);
        nn.seek->setValue(nn.seekSet);
      }
      if (nn.playButton) nn.playButton->setText(QString::fromUtf8(nn.player->playbackState() == QMediaPlayer::PlayingState ? "\xE2\x8F\xB8" : "\xE2\x96\xB6"));
      if (nn.timeLabel) nn.timeLabel->setText(clockText(nn.player->position()) + QStringLiteral(" / ") + clockText(duration));
      continue;
    }
#endif
    switch (nn.kind()) {
    case Kind::Checkbox:
    case Kind::Toggle:
    case Kind::Radio:
    case Kind::Entry:
    case Kind::Dropdown:
    case Kind::Tabs:
    case Kind::Slider:
    case Kind::Sidebar:
      break;
    default:
      continue;
    }
    if (nn.kind() == Kind::Entry) updateMultilineHeight(nn);
    if (nn.kind() == Kind::Sidebar && nn.list) {
      bool clicked = false;
      for (NativeNode *kid : nn.kids)
        if (kid->kind() == Kind::Page && isActionPage(*kid) && kid->item == nn.list->currentItem()) {
          clicked = true;
          dispatch::selectPage(*kid->node);
          break;
        }
      if (clicked) {
        if (live_.count(pn)) syncSidebarSelection(nn);
        continue;
      }
    }
    BoundValue current = readWidget(nn);
    if (current == nn.lastValue) continue;
    nn.lastValue = current;

    switch (nn.kind()) {
    case Kind::Checkbox:
    case Kind::Toggle:
      dispatch::setChecked(*pn, std::get<bool>(current));
      break;
    case Kind::Radio:
      if (std::get<bool>(current)) {
        dispatch::select(*pn, 0);
      } else {
        static_cast<QRadioButton *>(nn.widget)->setChecked(true);
        nn.lastValue = readWidget(nn);
      }
      break;
    case Kind::Entry:
      dispatch::setText(*pn, std::get<std::string>(current));
      break;
    case Kind::Dropdown:
    case Kind::Tabs:
      if (std::get<int>(current) >= 0) dispatch::select(*pn, std::get<int>(current));
      break;
    case Kind::Slider: {
      const auto *o = propsOf<n8v_slider_options>(*pn);
      if (o) dispatch::setSlider(*pn, o->min + (std::get<float>(current) / (float)kSliderSteps) * (o->max - o->min));
      break;
    }
    case Kind::Sidebar: {
      const int row = std::get<int>(current);
      int index = 0;
      for (NativeNode *kid : nn.kids) {
        if (kid->kind() != Kind::Page || isActionPage(*kid)) continue;
        if (index++ == row) {
          dispatch::selectPage(*kid->node);
          break;
        }
      }
      break;
    }
    default:
      break;
    }
  }
}

void QtTreeBackend::updatePercentSizes() {
  for (PNode *pn : live_) {
    NativeNode &nn = *native(*pn);
    if ((nn.percentW <= 0.0 && nn.percentH <= 0.0) || !nn.outer || !nn.parentNode) continue;
    warnOnce(warnedPercent_, "Sizing::percent is approximated by resizing against the parent each frame");
    QWidget *parentWidget = nn.parentNode->content ? nn.parentNode->content : nn.parentNode->outer;
    if (!parentWidget) continue;
    const QMargins m = nn.parentNode->layout ? nn.parentNode->layout->contentsMargins() : QMargins();
    if (nn.percentW > 0.0) nn.outer->setFixedWidth(std::max(0, (int)((parentWidget->width() - m.left() - m.right()) * nn.percentW)));
    if (nn.percentH > 0.0) nn.outer->setFixedHeight(std::max(0, (int)((parentWidget->height() - m.top() - m.bottom()) * nn.percentH)));
  }
}

void QtTreeBackend::updateFloating() {
  popoverOpen_ = false;
  for (PNode *pn : live_) {
    NativeNode &nn = *native(*pn);
    if (!nn.floating || !nn.parentNode || !nn.outer) continue;
    const auto *o = propsOf<n8v_floating_options>(*pn);
    if (!o) continue;
    if (o->keep_on_screen) popoverOpen_ = true;

    NativeNode &host = *nn.parentNode;
    QWidget *hostWidget = host.outer ? host.outer : host.content;
    QWidget *container = hostWidget == window_ ? window_ : hostWidget->parentWidget();
    if (o->keep_on_screen && hostWidget != window_) container = window_;
    else if (hostWidget != window_) {
      for (NativeNode *ancestor = nn.parentNode ? nn.parentNode->parentNode : nullptr; ancestor; ancestor = ancestor->parentNode) {
        if (ancestor->scroll && ancestor->content) {
          container = ancestor->content;
          break;
        }
      }
    }
    if (!container) container = window_;
    const QRect hostRect = hostWidget == window_ ? window_->rect() : QRect(hostWidget->mapTo(container, QPoint(0, 0)), hostWidget->size());
    if (nn.outer->parentWidget() != container) {
      nn.outer->setParent(container);
      nn.outer->show();
    }

    const QSize hint = nn.outer->sizeHint();
    int w = o->width.mode == N8V_SIZING_FIXED     ? (int)o->width.value
            : o->width.mode == N8V_SIZING_GROW    ? hostRect.width()
            : o->width.mode == N8V_SIZING_PERCENT ? (int)(o->width.value * hostRect.width())
                                                  : hint.width();
    if (o->width.mode == N8V_SIZING_GROW || o->width.mode == N8V_SIZING_PERCENT) {
      if (o->width.max > 0.0f) w = std::min(w, (int)o->width.max);
      if (o->width.min > 0.0f) w = std::max(w, (int)o->width.min);
    }
    int h = o->height.mode == N8V_SIZING_FIXED     ? (int)o->height.value
            : o->height.mode == N8V_SIZING_GROW    ? hostRect.height()
            : o->height.mode == N8V_SIZING_PERCENT ? (int)(o->height.value * hostRect.height())
                                                   : hint.height();
    if (o->height.mode == N8V_SIZING_GROW || o->height.mode == N8V_SIZING_PERCENT) {
      if (o->height.max > 0.0f) h = std::min(h, (int)o->height.max);
      if (o->height.min > 0.0f) h = std::max(h, (int)o->height.min);
    }
    if (nn.outer->layout() && nn.outer->layout()->hasHeightForWidth() && o->height.mode != N8V_SIZING_FIXED) h = nn.outer->layout()->heightForWidth(w);

    double pfx = 0, pfy = 0, efx = 0, efy = 0;
    attachFraction(o->parent_attach_point, pfx, pfy);
    attachFraction(o->element_attach_point, efx, efy);
    const int x = hostRect.x() + (int)(pfx * hostRect.width() - efx * w + o->offset_x);
    const int y = hostRect.y() + (int)(pfy * hostRect.height() - efy * h + o->offset_y);
    int placedX = x, placedY = y;
    if (o->keep_on_screen) {
      const int margin = (int)o->screen_margin;
      placedX = std::max(margin, std::min(x, window_->width() - w - margin));
      placedY = std::max(margin, std::min(y, window_->height() - h - margin));
    }
    nn.outer->setGeometry(placedX, placedY, w, h);
    if (o->keep_on_screen && window_->isVisible()) nn.outer->setVisible(hostWidget->isVisible());
    nn.outer->raise();
  }
  for (PNode *pn : live_) {
    const auto *o = propsOf<n8v_floating_options>(*pn);
    if (!o || o->scrim) continue;
    NativeNode &nn = *native(*pn);
    if (nn.floating && nn.outer && o->keep_on_screen) nn.outer->raise();
  }
}

void QtTreeBackend::applyStickyBottom() {
  for (auto &[id, nn] : byId_) {
    if (!nn->stickyBottom || !nn->scroll) continue;
    QScrollBar *bar = nn->scroll->verticalScrollBar();
    const int max = bar->maximum();
    if (max != nn->stickyLastMax) {
      if (nn->stickyAtBottom) bar->setValue(max);
      nn->stickyLastMax = max;
    }
    nn->stickyAtBottom = bar->value() >= max - kStickyBottomEpsilonPx;
  }
}

void QtTreeBackend::resolvePendingFocus() {
  for (auto it = pendingFocus_.begin(); it != pendingFocus_.end();) {
    auto found = byId_.find(it->id);
    if (found != byId_.end() && found->second->widget) {
      found->second->widget->setFocus(Qt::OtherFocusReason);
      it = pendingFocus_.erase(it);
    } else if (++it->framesWaited > 10) {
      it = pendingFocus_.erase(it);
    } else {
      ++it;
    }
  }
}

void QtTreeBackend::resolvePendingScrolls() {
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
      QScrollBar *hbar = c.scroll->horizontalScrollBar();
      QScrollBar *vbar = c.scroll->verticalScrollBar();
      resolved = true;
      switch (req.kind) {
      case NativeScrollRequest::Kind::Bottom:
        vbar->setValue(vbar->maximum());
        break;
      case NativeScrollRequest::Kind::Top:
        vbar->setValue(0);
        break;
      case NativeScrollRequest::Kind::Left:
        hbar->setValue(0);
        break;
      case NativeScrollRequest::Kind::Right:
        hbar->setValue(hbar->maximum());
        break;
      case NativeScrollRequest::Kind::Offset:
        hbar->setValue(std::clamp((int)req.x, 0, hbar->maximum()));
        vbar->setValue(std::clamp((int)req.y, 0, vbar->maximum()));
        break;
      case NativeScrollRequest::Kind::Element: {
        auto element = byId_.find(req.elementId);
        if (element == byId_.end() || !element->second->outer) {
          resolved = false;
          break;
        }
        const QPoint p = element->second->outer->mapTo(c.content, QPoint(0, 0));
        vbar->setValue(std::clamp(p.y() - (int)req.paddingTop, 0, vbar->maximum()));
        hbar->setValue(std::clamp(p.x() - (int)req.paddingLeft, 0, hbar->maximum()));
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

QIcon QtTreeBackend::iconFor(const char *name, int pixelSize, QWidget *reference, n8v::Color tint) {
  if (!name || !*name) return {};
  const char *freedesktopName = resolveFreedesktopIconName(name);

  const bool explicitTint = tint.a > 0.0f;
  const QColor text = reference->palette().color(reference->foregroundRole());
  const QColor highlighted = reference->palette().color(QPalette::HighlightedText);
  const n8v::Color normalTint = explicitTint ? tint : n8v::Color{(float)text.red(), (float)text.green(), (float)text.blue(), 255.0f};
  const n8v::Color selectedTint = explicitTint ? tint : n8v::Color{(float)highlighted.red(), (float)highlighted.green(), (float)highlighted.blue(), 255.0f};

  QIcon icon;
  if (const DecodedImage *decoded = getOrDecodeIcon(name, (uint16_t)pixelSize, normalTint)) {
    icon.addPixmap(pixmapFromDecoded(decoded), QIcon::Normal);
    if (const DecodedImage *onSelection = getOrDecodeIcon(name, (uint16_t)pixelSize, selectedTint)) icon.addPixmap(pixmapFromDecoded(onSelection), QIcon::Selected);
    return icon;
  }
  if (freedesktopName) {
    icon = QIcon::fromTheme(qstr(freedesktopName));
    if (!icon.isNull()) return icon;
    const std::string path = findFreedesktopIconFile(freedesktopName);
    if (!path.empty()) {
      if (const DecodedImage *themed = getOrDecodeIconFromFile(path, (uint16_t)pixelSize, normalTint)) return QIcon(pixmapFromDecoded(themed));
    }
  }
  QStyle::StandardPixmap standard;
  if (qt_icons::resolveStandardPixmap(name, standard)) return reference->style()->standardIcon(standard);
  return {};
}

void QtTreeBackend::build(NativeNode &nn) {
  PNode &pn = *nn.node;
  switch (nn.kind()) {
  case Kind::Flex:
  case Kind::Floating: {
    auto *box = new QWidget();
    const auto *flex = propsOf<n8v_flex_options>(pn);
    if (flex && flex->wrap && flex->direction == N8V_DIRECTION_HORIZONTAL) nn.layout = new N8VFlowLayout(box);
    else nn.layout = new QBoxLayout(QBoxLayout::TopToBottom, box);
    nn.layout->setContentsMargins(0, 0, 0, 0);
    nn.layout->setSpacing(0);
    nn.outer = nn.content = box;
    nn.floating = nn.kind() == Kind::Floating;
    break;
  }
  case Kind::Panel: {
    auto *frame = new N8VPanel();
    nn.layout = new QBoxLayout(QBoxLayout::TopToBottom, frame);
    nn.outer = nn.content = frame;
    break;
  }
  case Kind::Text: {
    auto *label = new N8VLabel();
    label->node = &pn;
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Button: {
    auto *button = new N8VButton();
    button->node = &pn;
    button->setAutoDefault(false);
    nn.outer = nn.widget = button;
    break;
  }
  case Kind::Checkbox:
    nn.outer = nn.widget = new QCheckBox();
    break;
  case Kind::Radio: {
    auto *radio = new QRadioButton();
    radio->setAutoExclusive(false);
    nn.outer = nn.widget = radio;
    break;
  }
  case Kind::Toggle: {
    auto *toggle = new QPushButton();
    toggle->setCheckable(true);
    nn.outer = nn.widget = toggle;
    break;
  }
  case Kind::Entry: {
    if (const auto *entry = propsOf<n8v_entry_options>(pn); entry && entry->multiline) {
      auto *edit = new N8VPlainTextEdit();
      edit->node = &pn;
      edit->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
      nn.outer = nn.widget = edit;
      break;
    }
    auto *edit = new N8VLineEdit();
    edit->node = &pn;
    nn.outer = nn.widget = edit;
    break;
  }
  case Kind::Dropdown:
    nn.outer = nn.widget = new QComboBox();
    break;
  case Kind::Tabs: {
    auto *bar = new QTabBar();
    bar->setExpanding(false);
    bar->setDrawBase(true);
    bar->setFocusPolicy(Qt::TabFocus);
    nn.outer = nn.widget = bar;
    break;
  }
  case Kind::Slider: {
    auto *slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, kSliderSteps);
    nn.outer = nn.widget = slider;
    break;
  }
  case Kind::Image:
  case Kind::Icon: {
    auto *label = new N8VLabel();
    label->node = &pn;
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Divider: {
    auto *line = new N8VRule();
    nn.outer = nn.widget = line;
    break;
  }
  case Kind::Audio: {
#ifdef N8V_HAVE_QT_MULTIMEDIA
    if (multimediaAvailable()) {
      nn.outer = nn.widget = new QWidget();
      auto *row = new QHBoxLayout(nn.outer);
      row->setContentsMargins(0, 0, 0, 0);
      row->setSpacing(8);
      nn.player = new QMediaPlayer(nn.outer);
      nn.audio = new QAudioOutput(nn.outer);
      nn.player->setAudioOutput(nn.audio);
      auto *button = new N8VPlayButton(QString::fromUtf8("\xE2\x96\xB6"));
      button->setFixedWidth(36);
      button->player = nn.player;
      nn.playButton = button;
      nn.seek = new QSlider(Qt::Horizontal);
      nn.seek->setRange(0, 1000);
      nn.timeLabel = new QLabel(QStringLiteral("0:00"));
      row->addWidget(button);
      row->addWidget(nn.seek, 1);
      row->addWidget(nn.timeLabel);
      break;
    }
#endif
    auto *label = new QLabel("Audio playback needs Qt Multimedia");
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Video: {
    const n8v_video_options *o = propsOf<n8v_video_options>(pn);
#ifdef N8V_HAVE_QT_MULTIMEDIA
    if (multimediaAvailable()) {
      nn.outer = new QWidget();
      auto *box = new QVBoxLayout(nn.outer);
      box->setContentsMargins(0, 0, 0, 0);
      box->setSpacing(4);
      auto *surface = new N8VVideoSurface();
      nn.player = new QMediaPlayer(nn.outer);
      nn.audio = new QAudioOutput(nn.outer);
      nn.player->setAudioOutput(nn.audio);
      surface->sink = new QVideoSink(nn.outer);
      nn.player->setVideoSink(surface->sink);
      surface->player = nn.player;
      box->addWidget(surface, 1);
      if (o && o->controls) {
        nn.seek = new QSlider(Qt::Horizontal);
        nn.seek->setRange(0, 1000);
        box->addWidget(nn.seek);
      }
      nn.widget = surface;
      break;
    }
#endif
    (void)o;
    auto *label = new QLabel("Video playback needs Qt Multimedia");
    label->setAlignment(Qt::AlignCenter);
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Document: {
    auto *label = new N8VDocumentLabel();
    label->setTextFormat(Qt::MarkdownText);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    label->setOpenExternalLinks(false);
    nn.outer = nn.widget = label;
    break;
  }
  case Kind::Sidebar: {
    nn.outer = new QWidget();
    auto *hbox = new QHBoxLayout(nn.outer);
    hbox->setContentsMargins(0, 0, 0, 0);
    hbox->setSpacing(0);

    nn.panelRoot = new QWidget();
    nn.panelRoot->setAutoFillBackground(true);
    QPalette panelPalette = nn.panelRoot->palette();
    panelPalette.setColor(QPalette::Window, panelPalette.color(QPalette::Base));
    nn.panelRoot->setPalette(panelPalette);
    auto *panelLayout = new QVBoxLayout(nn.panelRoot);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(0);
    nn.titleLabel = new QLabel();
    nn.titleLabel->setAlignment(Qt::AlignCenter);
    nn.titleLabel->setWordWrap(true);
    nn.titleLabel->setContentsMargins(0, 12, 0, 12);
    QFont titleFont = nn.titleLabel->font();
    titleFont.setBold(true);
    nn.titleLabel->setFont(titleFont);
    nn.list = new QListWidget();
    nn.list->setFrameShape(QFrame::NoFrame);
    nn.list->setSelectionMode(QAbstractItemView::SingleSelection);
    nn.list->setIconSize(QSize(kDefaultIconSize, kDefaultIconSize));
    nn.collapseButton = new N8VCollapseButton();
    nn.collapseButton->setFlat(true);
    nn.collapseButton->setFixedSize(28, 28);
    nn.collapseButton->setVisible(false);
    nn.collapseButton->onClick = [this, node = &pn] {
      const auto *o = propsOf<n8v_sidebar_options>(*node);
      NativeNode *self = native(*node);
      if (!o || !o->collapsed || !self) return;
      *o->collapsed = !*o->collapsed;
      if (o->on_collapse) o->on_collapse(*o->collapsed, o->on_collapse_userdata);
      applySidebar(*self, *o);
    };
    nn.collapseButtonBottom = new N8VCollapseButton();
    nn.collapseButtonBottom->setFlat(true);
    nn.collapseButtonBottom->setFixedSize(28, 28);
    nn.collapseButtonBottom->setVisible(false);
    nn.collapseButtonBottom->onClick = nn.collapseButton->onClick;
    nn.titleRow = new QWidget();
    auto *titleLayout = new QHBoxLayout(nn.titleRow);
    titleLayout->setContentsMargins(0, 0, 0, 0);
    titleLayout->setSpacing(0);
    nn.titleSpacer = new QWidget(); // as wide as the button, so the title stays centred
    nn.titleSpacer->setFixedWidth(28);
    nn.rightSpacer = new QWidget();
    nn.rightSpacer->setFixedWidth(28);
    nn.rightSpacer->setVisible(false);
    for (int right = 0; right < 2; ++right) {
      nn.headerButtons[right] = new N8VCollapseButton();
      nn.headerButtons[right]->setFlat(true);
      nn.headerButtons[right]->setFixedSize(28, 28);
      nn.headerButtons[right]->setVisible(false);
      nn.headerButtons[right]->onClick = [node = &pn, right] {
        const auto *o = propsOf<n8v_sidebar_options>(*node);
        if (!o) return;
        const n8v_sidebar_button &b = right ? o->right_button : o->left_button;
        if (b.on_click) b.on_click(b.on_click_userdata);
      };
    }
    titleLayout->addWidget(nn.headerButtons[0], 0, Qt::AlignVCenter);
    titleLayout->addWidget(nn.titleSpacer);
    titleLayout->addWidget(nn.titleLabel, 1);
    titleLayout->addWidget(nn.collapseButton, 0, Qt::AlignVCenter);
    titleLayout->addWidget(nn.headerButtons[1], 0, Qt::AlignVCenter);
    titleLayout->addWidget(nn.rightSpacer);
    nn.sidebarDelegate = new N8VSidebarDelegate(nn.list);
    nn.list->setItemDelegate(nn.sidebarDelegate);
    panelLayout->addWidget(nn.titleRow);
    panelLayout->addWidget(nn.list, 1);
    panelLayout->addSpacing(10);
    panelLayout->addWidget(nn.collapseButtonBottom, 0, Qt::AlignHCenter);
    panelLayout->addSpacing(10);

    nn.contentArea = new QWidget();
    nn.contentLayout = new QVBoxLayout(nn.contentArea);
    nn.contentLayout->setContentsMargins(0, 0, 0, 0);
    nn.contentLayout->setSpacing(0);

    hbox->addWidget(nn.panelRoot, 0);
    hbox->addWidget(nn.contentArea, 1);
    nn.layout = hbox;
    break;
  }
  case Kind::Page: {
    nn.content = new QWidget();
    nn.layout = new QBoxLayout(QBoxLayout::TopToBottom, nn.content);
    nn.layout->setContentsMargins(0, 0, 0, 0);
    nn.layout->setSpacing(0);
    nn.content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    nn.content->setVisible(false);
    nn.item = new QListWidgetItem();
    break;
  }
  case Kind::SidebarSection: {
    nn.item = new QListWidgetItem();
    nn.item->setFlags(Qt::NoItemFlags);
    break;
  }
  case Kind::SidebarDivider: {
    nn.item = new QListWidgetItem();
    nn.item->setFlags(Qt::NoItemFlags);
    nn.item->setSizeHint(QSize(0, 13));
    break;
  }
  case Kind::Root:
    break;
  }
}

void QtTreeBackend::applyFlex(NativeNode &nn, const n8v_flex_options &o) {
  nn.layout->setDirection(o.direction == N8V_DIRECTION_HORIZONTAL ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
  nn.layout->setSpacing(o.gap);
  nn.layout->setContentsMargins(o.padding.left, o.padding.top, o.padding.right, o.padding.bottom);
  setScrolled(nn, o.clip_horizontal || o.clip_vertical, o.clip_horizontal, o.clip_vertical);
  nn.stickyBottom = o.stick_to_bottom && o.clip_vertical;
}

void QtTreeBackend::applyPanel(NativeNode &nn, const n8v_panel_options &o) {
  auto *frame = static_cast<QFrame *>(nn.outer);
  nn.layout->setDirection(o.direction == N8V_DIRECTION_HORIZONTAL ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
  nn.layout->setSpacing(o.gap);
  const bool card = o.role == N8V_PANEL_ROLE_CARD;
  const int vpad = card ? 10 : 6, hpad = card ? 12 : 10;
  if (o.has_padding) nn.layout->setContentsMargins(o.padding.left, o.padding.top, o.padding.right, o.padding.bottom);
  else nn.layout->setContentsMargins(hpad, vpad, hpad, vpad);
  frame->setFrameShape(QFrame::NoFrame);
  if (static_cast<N8VPanel *>(frame)->card != card) {
    static_cast<N8VPanel *>(frame)->card = card;
    frame->update();
  }
  const n8v_color accent = resolveThemeColor(o.accent, onDarkBackground(frame));
  if (accent.a > 0.0f) {
    frame->setObjectName("n8vAccent");
    frame->setStyleSheet(
      QString("QFrame#n8vAccent { border: 1px solid palette(mid); border-left: 4px solid rgb(%1, %2, %3); }").arg((int)accent.r).arg((int)accent.g).arg((int)accent.b)
    );
  } else if (!frame->styleSheet().isEmpty()) {
    frame->setStyleSheet(QString());
  }
}

void QtTreeBackend::applyButton(NativeNode &nn, const n8v_button_options &o) {
  auto *button = static_cast<N8VButton *>(nn.widget);
  button->setText(qstr(nn.node->current.label));
  const bool hasIcon = o.icon && *o.icon;
  const bool hasImage = !hasIcon && o.image && *o.image;
  if (hasIcon) {
    const std::string key = std::string(o.icon) + (o.icon_variant == N8V_ICON_VARIANT_FILLED ? "#filled" : "");
    if (key != nn.iconKey) {
      button->setIcon(iconFor(o.icon, kDefaultIconSize, button, n8v::Color{0, 0, 0, 0}));
      button->setIconSize(QSize(kDefaultIconSize, kDefaultIconSize));
      nn.iconKey = key;
    }
  } else if (hasImage) {
    n8v_image_options imageOptions{};
    imageOptions.source_kind = N8V_IMAGE_SOURCE_PATH;
    imageOptions.path = o.image;
    const n8v::detail::DecodedImage *decoded = n8v::detail::getOrDecodeImage(imageOptions);
    const std::string key = std::string("image:") + o.image + "@" + std::to_string(o.image_height);
    if (decoded && decoded->width > 0 && decoded->height > 0 && key != nn.iconKey) {
      const int height = o.image_height > 0 ? o.image_height : (int)(kDefaultIconSize * 1.15f);
      const int width = std::max(1, (int)std::lround((double)decoded->width * height / decoded->height));
      const QImage picture(decoded->rgba, decoded->width, decoded->height, decoded->width * 4, QImage::Format_RGBA8888);
      button->setIcon(QIcon(QPixmap::fromImage(picture.copy())));
      button->setIconSize(QSize(width, height));
      nn.iconKey = key;
    }
  } else if (!nn.iconKey.empty()) {
    button->setIcon(QIcon());
    nn.iconKey.clear();
  }
  button->setLayoutDirection(o.icon_position == N8V_ICON_POSITION_TRAILING ? Qt::RightToLeft : Qt::LeftToRight);
  button->setFlat(o.style == N8V_BUTTON_STYLE_GHOST);
  button->setCheckable(o.checked != nullptr);
  if (o.checked && button->isChecked() != *o.checked) {
    const QSignalBlocker blocker(button);
    button->setChecked(*o.checked);
  }
  QFont font = button->font();
  font.setBold(o.style == N8V_BUTTON_STYLE_PRIMARY);
  button->setFont(font);
}

void QtTreeBackend::applyText(NativeNode &nn, const n8v_text_options &original) {
  auto *label = static_cast<N8VLabel *>(nn.widget);
  n8v_text_options o = original;
  o.color = resolveThemeColor(o.color, onDarkBackground(label));
  QString html = escapeHtml(nn.node->current.label);
  if (o.strikethrough) html = "<s>" + html + "</s>";
  if (o.italic) html = "<i>" + html + "</i>";
  if (o.bold) html = "<b>" + html + "</b>";
  if (o.small) html = "<span style=\"font-size:smaller\">" + html + "</span>";
  if (o.large) html = QString("<span style=\"font-size:%1px\">").arg((int)std::lround(label->fontInfo().pixelSize() * 2.6)) + html + "</span>";
  const bool isDefaultColor = o.color.a <= 0.0f || (o.color.r == 0.0f && o.color.g == 0.0f && o.color.b == 0.0f && o.color.a == 255.0f);
  if (!isDefaultColor || o.darken) {
    const QColor base = isDefaultColor ? label->palette().color(QPalette::WindowText) : QColor((int)o.color.r, (int)o.color.g, (int)o.color.b);
    const double alpha = (isDefaultColor ? 1.0 : o.color.a / 255.0) * (o.darken ? 0.6 : 1.0);
    html = QString("<span style=\"color:rgba(%1,%2,%3,%4)\">").arg(base.red()).arg(base.green()).arg(base.blue()).arg(alpha, 0, 'f', 3) + html + "</span>";
  }
  const bool link = (o.url && *o.url) || (o.on_click && !o.click_unstyled);
  if (link) html = "<a href=\"#\">" + html + "</a>";
  label->setText(html);
  label->invalidateHint();
  label->clickable = link || o.on_click;
  label->setTextInteractionFlags(o.selectable ? Qt::TextSelectableByMouse : Qt::NoTextInteraction);
  label->setCursor(label->clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void QtTreeBackend::applySidebar(NativeNode &nn, const n8v_sidebar_options &o) {
  const std::string title = o.title ? o.title : "";
  const bool collapsed = o.collapsed && *o.collapsed;
  nn.titleLabel->setText(qstr(title));
  nn.titleLabel->setVisible(!title.empty() && !collapsed);
  nn.titleRow->setVisible(!collapsed);
  const bool hasLeft = o.left_button.icon && *o.left_button.icon;
  const bool hasRight = !o.collapsed && o.right_button.icon && *o.right_button.icon;
  const bool anySlot = o.collapsed != nullptr || hasLeft || hasRight;
  nn.titleSpacer->setVisible(anySlot && !hasLeft);
  nn.rightSpacer->setVisible(anySlot && !o.collapsed && !hasRight);
  for (int right = 0; right < 2; ++right) {
    const n8v_sidebar_button &b = right ? o.right_button : o.left_button;
    const bool used = right ? hasRight : hasLeft;
    nn.headerButtons[right]->setVisible(used);
    if (!used) continue;
    nn.headerButtons[right]->setIcon(iconFor(b.icon, kDefaultIconSize, nn.headerButtons[right], n8v::Color{0, 0, 0, 0}));
    nn.headerButtons[right]->setToolTip(b.tooltip ? qstr(b.tooltip) : QString());
  }
  nn.collapseButton->setVisible(o.collapsed != nullptr && !collapsed);
  nn.collapseButtonBottom->setVisible(o.collapsed != nullptr && collapsed);
  nn.collapseButton->setIcon(iconFor("chevron-left", kDefaultIconSize, nn.collapseButton, n8v::Color{0, 0, 0, 0}));
  nn.collapseButton->setToolTip("Collapse");
  nn.collapseButtonBottom->setIcon(iconFor("chevron-right", kDefaultIconSize, nn.collapseButtonBottom, n8v::Color{0, 0, 0, 0}));
  nn.collapseButtonBottom->setToolTip("Expand");
  nn.titleRow->layout()->setAlignment(nn.collapseButton, Qt::AlignRight | Qt::AlignVCenter);
  static_cast<QBoxLayout *>(nn.titleRow->layout())->setContentsMargins(0, title.empty() ? 6 : 0, 0, 0);
  nn.sidebarDelegate->centered = collapsed;
  nn.sidebarDelegate->iconExtent = 40;
  nn.list->viewport()->update();
  const int width = collapsed ? 72 : o.width.mode == N8V_SIZING_FIXED ? (int)o.width.value : 0;
  for (NativeNode *kid : nn.kids)
    if (kid->kind() == Kind::Page)
      if (const auto *pageOptions = propsOf<n8v_page_options>(*kid->node)) applyPage(*kid, *pageOptions);
  if (width > 0) nn.panelRoot->setFixedWidth(width);
  else {
    nn.panelRoot->setMinimumWidth(0);
    nn.panelRoot->setMaximumWidth(QWIDGETSIZE_MAX);
  }
  if (o.min_width > 0.0f) nn.panelRoot->setMinimumWidth((int)o.min_width);
  if (o.max_width > 0.0f) nn.panelRoot->setMaximumWidth((int)o.max_width);
}

void QtTreeBackend::applyPage(NativeNode &nn, const n8v_page_options &o) {
  if (!nn.item) return;
  nn.item->setFlags(o.action ? (nn.item->flags() & ~Qt::ItemIsSelectable) : (nn.item->flags() | Qt::ItemIsSelectable));
  NativeNode *sidebar = nn.node->parent ? native(*nn.node->parent) : nullptr;
  const auto *sidebarProps = sidebar && sidebar->node ? propsOf<n8v_sidebar_options>(*sidebar->node) : nullptr;
  const bool compact = sidebarProps && sidebarProps->compact;
  const bool collapsed = sidebarProps && sidebarProps->collapsed && *sidebarProps->collapsed;
  const QString shown = qstr(n8v::detail::pageLabelWithBadges(o.name ? o.name : "", o.notify, o.badge));
  nn.item->setText(collapsed ? QString() : shown);
  nn.item->setToolTip(collapsed ? shown : QString());
  nn.item->setSizeHint(QSize(0, collapsed ? 60 : compact ? 26 : 38));
  if (o.image && *o.image && !(o.icon && *o.icon)) {
    const int kPageSlotSize = collapsed ? 40 : 28;
    const bool small = !collapsed && o.image_size > 0.0f;
    const int kPageImageSize = small ? std::max(8, (int)std::lround(o.image_size)) : kPageSlotSize;
    n8v_image_options imageOptions{};
    imageOptions.source_kind = N8V_IMAGE_SOURCE_PATH;
    imageOptions.path = o.image;
    const DecodedImage *decoded = getOrFitImageInSquare(getOrDecodeImage(imageOptions), kPageImageSize);
    if (decoded) {
      CornerRadius radius;
      switch (o.image_rounding.mode) {
      case N8V_ROUNDING_STYLE_DEFAULT:
        radius = activePaint().image().cornerRadius;
        break;
      case N8V_ROUNDING_NONE:
        radius = {};
        break;
      case N8V_ROUNDING_FIXED:
        radius = {o.image_rounding.radius.top_left, o.image_rounding.radius.top_right, o.image_rounding.radius.bottom_left, o.image_rounding.radius.bottom_right};
        break;
      }
      const DecodedImage *baked = getOrBakeRoundedImage(decoded, decoded->width, decoded->height, radius.topLeft, radius.topRight, radius.bottomLeft, radius.bottomRight);
      const std::string key = std::string("page-image:") + o.image + "@" + std::to_string(kPageImageSize) + "@" + std::to_string(reinterpret_cast<uintptr_t>(baked));
      if (nn.iconKey != key) {
        QPixmap picture = pixmapFromDecoded(baked);
        if (small) {
          QPixmap slot(kPageSlotSize, kPageSlotSize);
          slot.fill(Qt::transparent);
          QPainter painter(&slot);
          painter.drawPixmap((kPageSlotSize - picture.width()) / 2, (kPageSlotSize - picture.height()) / 2, picture);
          painter.end();
          picture = slot;
        }
        nn.item->setIcon(QIcon(picture));
        nn.iconKey = key;
        if (sidebar && sidebar->list) sidebar->list->setIconSize(QSize(kPageSlotSize, kPageSlotSize));
      }
    }
  } else if (o.icon && *o.icon) {
    if (nn.iconKey != o.icon) {
      nn.item->setIcon(iconFor(o.icon, kDefaultIconSize, sidebar && sidebar->list ? static_cast<QWidget *>(sidebar->list) : window_, n8v::Color{0, 0, 0, 0}));
      nn.iconKey = o.icon;
    }
  } else if (!nn.iconKey.empty()) {
    nn.item->setIcon(QIcon());
    nn.iconKey.clear();
  }
}

void QtTreeBackend::apply(NativeNode &nn) {
  PNode &pn = *nn.node;
  const std::string &label = pn.current.label;
  std::visit(
    Overloaded{
      [&](const std::monostate &) {},
      [&](const n8v_flex_options &o) { applyFlex(nn, o); },
      [&](const n8v_panel_options &o) { applyPanel(nn, o); },
      [&](const n8v_floating_options &o) {
        if (nn.outer) nn.outer->setAutoFillBackground(o.opaque);
        if (nn.outer && o.scrim) {
          nn.outer->setAttribute(Qt::WA_StyledBackground, true);
          nn.outer->setStyleSheet("background-color: rgba(0, 0, 0, 115);");
        }
      },
      [&](const n8v_sidebar_options &o) { applySidebar(nn, o); },
      [&](const n8v_page_options &o) { applyPage(nn, o); },
      [&](const n8v_button_options &o) { applyButton(nn, o); },
      [&](const n8v_text_options &o) { applyText(nn, o); },
      [&](const n8v_checkbox_options &) {
        auto *box = static_cast<QCheckBox *>(nn.widget);
        box->setText(qstr(label));
        if (const bool *checked = std::get_if<bool>(&pn.bound)) box->setChecked(*checked);
      },
      [&](const n8v_toggle_options &) {
        auto *toggle = static_cast<QPushButton *>(nn.widget);
        toggle->setText(qstr(label));
        if (const bool *checked = std::get_if<bool>(&pn.bound)) toggle->setChecked(*checked);
      },
      [&](const n8v_radio_options &o) {
        auto *radio = static_cast<QRadioButton *>(nn.widget);
        radio->setText(qstr(label));
        if (const int *selected = std::get_if<int>(&pn.bound)) radio->setChecked(*selected == o.value);
      },
      [&](const n8v_entry_options &o) {
        if (o.multiline) {
          auto *edit = static_cast<QPlainTextEdit *>(nn.widget);
          edit->setPlaceholderText(qstr(o.placeholder));
          if (const std::string *text = std::get_if<std::string>(&pn.bound)) {
            const QString want = qstr(*text);
            if (edit->toPlainText() != want) edit->setPlainText(want);
          }
          updateMultilineHeight(nn);
          return;
        }
        auto *edit = static_cast<QLineEdit *>(nn.widget);
        edit->setPlaceholderText(qstr(o.placeholder));
        edit->setEchoMode(o.password ? QLineEdit::Password : QLineEdit::Normal);
        if (const std::string *text = std::get_if<std::string>(&pn.bound)) {
          const QString want = qstr(*text);
          if (edit->text() != want) edit->setText(want);
        }
      },
      [&](const n8v_dropdown_options &o) {
        auto *combo = static_cast<QComboBox *>(nn.widget);
        std::string key = std::string(o.placeholder ? o.placeholder : "") + '\n';
        QStringList items;
        for (size_t i = 0; i < o.item_count; ++i) {
          items << qstr(o.items[i]);
          key += std::string(o.items[i] ? o.items[i] : "") + '\n';
        }
        if (key != nn.lastItemsKey) {
          combo->clear();
          combo->addItems(items);
          combo->setPlaceholderText(qstr(o.placeholder));
          nn.lastItemsKey = key;
        }
        const int *selected = std::get_if<int>(&pn.bound);
        const int want = selected && *selected >= 0 && (size_t)*selected < o.item_count ? *selected : -1;
        if (combo->currentIndex() != want) combo->setCurrentIndex(want);
      },
      [&](const n8v_tabs_options &o) {
        auto *bar = static_cast<QTabBar *>(nn.widget);
        std::string key;
        for (size_t i = 0; i < o.item_count; ++i) key += std::string(o.items[i] ? o.items[i] : "") + '\n';
        if (key != nn.lastItemsKey) {
          while (bar->count() > 0) bar->removeTab(0);
          for (size_t i = 0; i < o.item_count; ++i) bar->addTab(qstr(o.items[i]));
          nn.lastItemsKey = key;
        }
        const int *selected = std::get_if<int>(&pn.bound);
        if (selected && *selected >= 0 && (size_t)*selected < o.item_count && bar->currentIndex() != *selected) bar->setCurrentIndex(*selected);
      },
      [&](const n8v_slider_options &o) {
        auto *slider = static_cast<QSlider *>(nn.widget);
        if (const float *value = std::get_if<float>(&pn.bound)) {
          const float span = o.max - o.min;
          const int want = span > 0.0f ? (int)(((*value - o.min) / span) * (float)kSliderSteps + 0.5f) : 0;
          if (slider->value() != want) slider->setValue(want);
        }
      },
      [&](const n8v_image_options &o) {
        auto *labelWidget = static_cast<N8VLabel *>(nn.widget);
        labelWidget->clickable = o.on_click != nullptr || o.on_click_at != nullptr;
        labelWidget->setCursor(o.on_drag ? Qt::OpenHandCursor : labelWidget->clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        const DecodedImage *decoded = getOrDecodeImage(o);
        if (!decoded) {
          labelWidget->clear();
          nn.pixmapSource = nullptr;
          return;
        }
        CornerRadius radius;
        switch (o.rounding.mode) {
        case N8V_ROUNDING_STYLE_DEFAULT:
          radius = activePaint().image().cornerRadius;
          break;
        case N8V_ROUNDING_NONE:
          radius = {};
          break;
        case N8V_ROUNDING_FIXED:
          radius = {o.rounding.radius.top_left, o.rounding.radius.top_right, o.rounding.radius.bottom_left, o.rounding.radius.bottom_right};
          break;
        }
        const int targetW = o.width.mode == N8V_SIZING_FIXED ? std::max(1, (int)o.width.value) : decoded->width;
        const int targetH = o.height.mode == N8V_SIZING_FIXED ? std::max(1, (int)o.height.value) : decoded->height;
        const DecodedImage *baked = getOrBakeRoundedImage(decoded, targetW, targetH, radius.topLeft, radius.topRight, radius.bottomLeft, radius.bottomRight);
        if (nn.pixmapSource != baked) {
          labelWidget->setPixmap(pixmapFromDecoded(baked));
          nn.pixmapSource = baked;
        }
      },
      [&](const n8v_divider_options &original) {
        n8v_divider_options o = original;
        o.color = resolveThemeColor(o.color, onDarkBackground(nn.widget));
        auto *rule = static_cast<N8VRule *>(nn.widget);
        rule->color = o.color.a > 0.0f ? QColor((int)o.color.r, (int)o.color.g, (int)o.color.b, (int)o.color.a) : QColor();
        rule->update();
      },
      [&](const n8v_audio_options &o) {
#ifdef N8V_HAVE_QT_MULTIMEDIA
        if (nn.player) {
          const std::string source = o.source ? o.source : "";
          if (source != nn.videoSource) {
            nn.videoSource = source;
            if (source.empty()) {
              nn.player->setSource(QUrl());
            } else if (source.find("://") != std::string::npos) {
              nn.player->setSource(QUrl(QString::fromStdString(source)));
            } else {
              nn.player->setSource(QUrl::fromLocalFile(QString::fromStdString(source)));
            }
            if (o.autoplay && !source.empty()) nn.player->play();
          }
          nn.player->setLoops(o.loop ? QMediaPlayer::Infinite : QMediaPlayer::Once);
          nn.audio->setMuted(o.muted);
        }
#else
        (void)o;
#endif
      },
      [&](const n8v_video_options &o) {
#ifdef N8V_HAVE_QT_MULTIMEDIA
        if (nn.player) {
          float radius = activePaint().image().cornerRadius.topLeft;
          if (o.rounding.mode == N8V_ROUNDING_NONE) radius = 0.0f;
          else if (o.rounding.mode == N8V_ROUNDING_FIXED) radius = o.rounding.radius.top_left;
          static_cast<N8VVideoSurface *>(nn.widget)->radius = radius;
          const std::string source = o.source ? o.source : "";
          if (source != nn.videoSource) {
            nn.videoSource = source;
            if (source.empty()) {
              nn.player->setSource(QUrl());
            } else if (source.find("://") != std::string::npos) {
              nn.player->setSource(QUrl(QString::fromStdString(source)));
            } else {
              nn.player->setSource(QUrl::fromLocalFile(QString::fromStdString(source)));
            }
            if (o.autoplay && !source.empty()) nn.player->play();
          }
          nn.player->setLoops(o.loop ? QMediaPlayer::Infinite : QMediaPlayer::Once);
          nn.audio->setMuted(o.muted);
        }
#else
        (void)o;
#endif
      },
      [&](const n8v_icon_options &o) {
        auto *labelWidget = static_cast<QLabel *>(nn.widget);
        const int size = o.width.mode == N8V_SIZING_FIXED ? (int)o.width.value : kDefaultIconSize;
        const std::string key = std::string(o.name ? o.name : "") + "@" + std::to_string(size);
        if (key != nn.iconKey) {
          labelWidget->setPixmap(iconFor(o.name, size, labelWidget, n8v::Color{o.tint.r, o.tint.g, o.tint.b, o.tint.a}).pixmap(size, size));
          nn.iconKey = key;
        }
      },
      [&](const n8v_sidebar_section_options &o) {
        nn.item->setData(Qt::UserRole, qstr(o.title ? o.title : ""));
        nn.item->setSizeHint(QSize(0, 34));
        if (QListWidget *list = nn.item->listWidget()) {
          if (QWidget *heading = list->itemWidget(nn.item)) static_cast<QLabel *>(heading)->setText(qstr(o.title ? o.title : ""));
        }
      },
      [&](const n8v_sidebar_divider_options &) {},
      [&](const n8v_document_options &o) {
        auto *label = static_cast<QLabel *>(nn.widget);
        if (!o.link_style && !o.image_resolver) {
          label->setText(qstr(o.markdown));
          static_cast<N8VDocumentLabel *>(label)->invalidateHint();
          return;
        }
        const n8v::detail::markdown::CachedDocument cached = n8v::detail::markdown::getOrParse(o.markdown ? o.markdown : "");
        n8v::detail::markdown::HtmlOptions htmlOptions;
        htmlOptions.flavor = n8v::detail::markdown::HtmlFlavor::QtRichText;
        htmlOptions.linkStyler = n8v::detail::markdown::makeLinkStyler(o.link_style, o.link_style_userdata);
        if (o.image_resolver) {
          htmlOptions.imageResolver = [&o](const std::string &src) { return n8v::detail::markdown::lookupImage(o.image_state, src); };
        }
        htmlOptions.defaultImageHeight = (int)(QFontMetrics(label->font()).height() * 1.2);
        const QColor backdrop = label->palette().color(QPalette::Window);
        htmlOptions.backdrop = {(float)backdrop.red(), (float)backdrop.green(), (float)backdrop.blue(), 255.0f};
        label->setTextFormat(Qt::RichText);
        label->setText(QString::fromStdString(n8v::detail::markdown::toHtml(*cached.document, htmlOptions)));
        static_cast<N8VDocumentLabel *>(label)->invalidateHint();
      },
    },
    pn.current.props
  );
  nn.lastValue = readWidget(nn);
}

} // namespace

std::unique_ptr<Backend> makeQtTreeBackend() { return std::make_unique<QtTreeBackend>(); }

} // namespace n8v::detail
