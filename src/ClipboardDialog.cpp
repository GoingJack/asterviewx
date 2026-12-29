#include "ClipboardDialog.h"

#include "AppMenu.h"
#include "AppStartup.h"
#include "ClipboardHistory.h"
#include "PinnedScreenshot.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDir>
#include <QFileInfo>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace {
using Kind = ClipboardEntry::Kind;
enum Filter { All, Text, Images, Files, Pinned };
enum Role { Id = Qt::UserRole, Subtitle, Pin, Thumb, Symbol };

QIcon icon(const QString& name) {
  return QIcon(":/player-icons/" + name + ".svg");
}

void describe(QPushButton* button, const QString& label) {
  button->setAccessibleName(label);
  button->setToolTip(label);
}

QPushButton* action(const char* name, const QString& glyph, const QString& label,
                    bool showText = false) {
  auto* button = new QPushButton;
  button->setObjectName(name);
  button->setAutoDefault(false);
  button->setCursor(Qt::PointingHandCursor);
  button->setIconSize({18, 18});
  if (!glyph.isEmpty()) button->setIcon(icon(glyph));
  if (showText) button->setText(label);
  describe(button, label);
  return button;
}

QString summary(const ClipboardEntry& e) {
  if (e.kind() == Kind::Image) return ClipboardDialog::tr("Clipboard image");
  if (e.kind() == Kind::Text) return e.text.left(200).simplified();
  auto label = QFileInfo(e.files.first()).fileName();
  if (label.isEmpty()) label = e.files.first();
  return e.files.size() == 1 ? label : label + QStringLiteral("  +%1").arg(e.files.size() - 1);
}

QString type(const ClipboardEntry& e) {
  if (e.kind() == Kind::Image)
    return QStringLiteral("%1 × %2").arg(e.image.width()).arg(e.image.height());
  if (e.kind() == Kind::Files) return ClipboardDialog::tr("Files (%1)").arg(e.files.size());
  return e.isLink() ? ClipboardDialog::tr("Link") : ClipboardDialog::tr("Text");
}

QString timestamp(const QDateTime& utc) {
  const auto local = utc.toLocalTime();
  return local.toString(local.date() == QDate::currentDate() ? "HH:mm:ss" : "MM-dd HH:mm");
}

class PopupDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  static constexpr int rowHeight = 34;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
    return {180, rowHeight};
  }
  void paint(QPainter* p, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    const auto row = option.rect.adjusted(0, 1, 0, -1);
    const bool selected = option.state & QStyle::State_Selected;
    p->save();
    p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    if (selected || (option.state & QStyle::State_MouseOver)) {
      p->setPen(Qt::NoPen);
      p->setBrush(selected ? QColor("#316be5") : QColor("#343a49"));
      p->drawRoundedRect(row, 7, 7);
    }
    const QRect tile(row.left() + 9, row.top() + 5, 22, 22);
    const auto image = qvariant_cast<QPixmap>(index.data(Thumb));
    if (image.isNull()) {
      p->setOpacity(selected ? 1 : .74);
      qvariant_cast<QIcon>(index.data(Symbol)).paint(p, tile.adjusted(3, 3, -3, -3));
      p->setOpacity(1);
    } else {
      QPainterPath mask;
      mask.addRoundedRect(tile, 4, 4);
      p->save();
      p->setClipPath(mask);
      p->drawPixmap(tile, image);
      p->restore();
    }
    auto text = row.adjusted(40, 0, -11, 0);
    auto font = option.font;
    if (index.row() < 9) {
      const auto key = QKeySequence(QStringLiteral("Ctrl+%1").arg(index.row() + 1))
                           .toString(QKeySequence::NativeText);
      font.setPixelSize(12);
      p->setFont(font);
      p->setPen(selected ? QColor("#edf4ff") : QColor("#a3aec3"));
      p->drawText(text, Qt::AlignRight | Qt::AlignVCenter, key);
      text.adjust(0, 0, -p->fontMetrics().horizontalAdvance(key) - 13, 0);
    }
    if (index.data(Pin).toBool()) {
      icon("shot-pin").paint(p, QRect(text.right() - 15, row.top() + 8, 16, 16));
      text.adjust(0, 0, -22, 0);
    }
    font.setPixelSize(14);
    p->setFont(font);
    p->setPen(selected ? Qt::white : QColor("#eef1f9"));
    p->drawText(text, Qt::AlignVCenter,
                p->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, text.width()));
    p->restore();
  }
};

class RecordDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
    return {180, compact ? 54 : 62};
  }
  bool compact = false;
  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    const auto row = option.rect.adjusted(3, 2, -3, -2);
    const bool selected = option.state & QStyle::State_Selected;
    const bool pinned = index.data(Pin).toBool();
    painter->save();
    painter->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter->setPen(selected ? QPen(QColor("#738aff")) : QPen(Qt::NoPen));
    painter->setBrush(selected                                 ? QColor("#2c3860")
                      : option.state & QStyle::State_MouseOver ? QColor("#292f40")
                                                               : QColor("#1b1f2b"));
    painter->drawRoundedRect(row, 7, 7);
    const QRect tile(row.left() + 10, row.center().y() - 19, 40, 40);
    const auto pixmap = qvariant_cast<QPixmap>(index.data(Thumb));
    QPainterPath clip;
    clip.addRoundedRect(tile, 6, 6);
    painter->fillPath(clip, QColor("#384365"));
    if (!pixmap.isNull()) {
      painter->save();
      painter->setClipPath(clip);
      const int side = qMin(pixmap.width(), pixmap.height());
      painter->drawPixmap(
          tile, pixmap,
          QRect((pixmap.width() - side) / 2, (pixmap.height() - side) / 2, side, side));
      painter->restore();
    } else {
      qvariant_cast<QIcon>(index.data(Symbol)).paint(painter, tile.adjusted(9, 9, -9, -9));
    }
    if (pinned || selected)
      icon(pinned ? "shot-pin" : "check")
          .paint(painter, {row.right() - 26, row.center().y() - 8, 16, 16});
    const int x = tile.right() + 11;
    const int width = row.right() - x - (pinned || selected ? 34 : 10);
    QFont font = option.font;
    font.setPixelSize(14);
    painter->setFont(font);
    painter->setPen(QColor("#f4f6ff"));
    painter->drawText(
        QRect(x, row.center().y() - 21, width, 22), Qt::AlignVCenter,
        painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, width));
    font.setPixelSize(12);
    painter->setFont(font);
    painter->setPen(QColor("#afbdd7"));
    painter->drawText(
        QRect(x, row.center().y() + 2, width, 19), Qt::AlignVCenter,
        painter->fontMetrics().elidedText(index.data(Subtitle).toString(), Qt::ElideRight, width));
    painter->restore();
  }
};
}  // namespace

class ImagePreview final : public QWidget {
 public:
  void setImage(const QImage& image) {
    image_ = image;
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    if (image_.isNull()) return;
    const auto size =
        image_.size().scaled(this->size(), Qt::KeepAspectRatio).boundedTo(image_.size());
    QRect target(QPoint(), size);
    target.moveCenter(rect().center());
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(target, image_);
  }

 private:
  QImage image_;
};

ClipboardDialog::ClipboardDialog(ClipboardHistory* history, bool popup)
    : QDialog(nullptr, popup ? Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                             : Qt::Window | Qt::WindowTitleHint | Qt::WindowCloseButtonHint |
                                   Qt::WindowMinimizeButtonHint),
      history_(history), popup_(popup) {
  setObjectName("clipboardHistory");
  setWindowTitle(tr("Clipboard history") + QStringLiteral(" — AsterViewX"));
  setAttribute(Qt::WA_QuitOnClose, false);
  compact_ = !popup_ && QSettings().value("clipboard/compact", false).toBool();
  QWidget* surface = this;
  if (popup_) {
    setProperty("quick", true);
    setAttribute(Qt::WA_TranslucentBackground);
#ifdef Q_OS_MACOS
    // Handle deactivation ourselves so AppKit won't restore a dismissed panel.
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);
#endif
    // A floating tool and the player can both report isActiveWindow() on
    // macOS. Use the actual key window when focus moves within the app.
    connect(qApp, &QGuiApplication::focusWindowChanged, this, [this](QWindow* window) {
      if (isVisible() && window != windowHandle()) dismissIfUnfocused();
    });
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    surface = new QFrame(this);
    surface->setObjectName("quickPanel");
    outer->addWidget(surface);
  }
  auto* root = new QVBoxLayout(surface);
  root->setContentsMargins(popup_ ? QMargins(7, 7, 7, 5) : QMargins(14, 12, 14, 12));
  root->setSpacing(popup_ ? 5 : 9);
  auto* header = new QWidget;
  auto* bar = new QHBoxLayout(header);
  bar->setContentsMargins(0, 0, 0, 0);
  bar->setSpacing(5);
  auto* logo = new QLabel;
  logo->setPixmap(icon("clipboard").pixmap(22, 22));
  bar->addWidget(logo);
  auto* title = new QLabel(tr("Clipboard history"));
  title->setObjectName("historyTitle");
  bar->addWidget(title, 1);
  pause_ = action("historyPause", "pause", tr("Pause"), !popup_);
  layoutButton_ = action("historyLayout", "columns", {});
  clear_ = action("historyClear", "clear", tr("Clear unpinned history"));
  auto* settings = action("historyPreferences", "record-settings", tr("Clipboard settings"));
  if (!popup_) bar->addWidget(pause_);
  bar->addWidget(layoutButton_);
  bar->addWidget(clear_);
  if (!popup_) bar->addWidget(settings);
  root->addWidget(header);
  header->setVisible(!popup_);
  connect(settings, &QPushButton::clicked, this, &ClipboardDialog::settingsRequested);
  connect(pause_, &QPushButton::clicked, this,
          [this] { history_->setPaused(!history_->paused()); });
  connect(clear_, &QPushButton::clicked, this, [this] {
    if (QMessageBox::question(this, tr("Clear history"),
                              tr("Delete all unpinned records? Pinned records and the system "
                                 "clipboard will be kept."),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) == QMessageBox::Yes)
      history_->clearUnpinned();
  });
  connect(layoutButton_, &QPushButton::clicked, this, [this] {
    compact_ = !compact_;
    QSettings().setValue("clipboard/compact", compact_);
    expand_->setChecked(false);
    updateLayout();
  });

  search_ = new QLineEdit;
  search_->setObjectName("historySearch");
  search_->setClearButtonEnabled(true);
  search_->setPlaceholderText(tr("Search text, links or file names"));
  search_->setAccessibleName(search_->placeholderText());
  search_->addAction(icon("search"), QLineEdit::LeadingPosition);
  search_->installEventFilter(this);
  if (popup_) {
    auto* top = new QHBoxLayout;
    top->addWidget(search_, 1);
    top->addWidget(settings, 0, Qt::AlignRight);
    root->addLayout(top);
    settings->setFocusPolicy(Qt::NoFocus);
  } else {
    root->addWidget(search_);
  }
  tabs_ = new QWidget;
  tabs_->setObjectName("historyFilters");
  auto* tabs = new QHBoxLayout(tabs_);
  tabs->setContentsMargins(0, 0, 0, 0);
  tabs->setSpacing(4);
  filters_ = new QButtonGroup(this);
  for (const auto& name : {tr("All"), tr("Text"), tr("Images"), tr("Files"), tr("Pinned")}) {
    auto* button = action("historyFilter", {}, name, true);
    button->setCheckable(true);
    filters_->addButton(button, filters_->buttons().size());
    tabs->addWidget(button);
    connect(button, &QPushButton::clicked, this, [this] { refresh(false); });
  }
  filters_->button(All)->setChecked(true);
  tabs->addStretch();
  root->addWidget(tabs_);

  empty_ = new QWidget;
  auto* blank = new QVBoxLayout(empty_);
  blank->addStretch();
  auto* symbol = new QLabel;
  symbol->setPixmap(icon("clipboard").pixmap(42, 42));
  blank->addWidget(symbol, 0, Qt::AlignHCenter);
  emptyTitle_ = new QLabel;
  emptyTitle_->setObjectName("historyTitle");
  blank->addWidget(emptyTitle_, 0, Qt::AlignHCenter);
  description_ = new QLabel;
  description_->setWordWrap(true);
  description_->setFixedWidth(360);
  description_->setMinimumHeight(58);
  description_->setAlignment(Qt::AlignCenter);
  blank->addWidget(description_, 0, Qt::AlignHCenter);
  blank->addSpacing(6);
  enable_ = action("historyEnable", {}, tr("Enable history"), true);
  blank->addWidget(enable_, 0, Qt::AlignHCenter);
  blank->addStretch();
  connect(enable_, &QPushButton::clicked, this, &ClipboardDialog::enableRequested);
  root->addWidget(empty_, 1);

  panel_ = new QWidget;
  columns_ = new QHBoxLayout(panel_);
  columns_->setContentsMargins(0, 0, 0, 0);
  columns_->setSpacing(10);
  list_ = new QListWidget;
  list_->setObjectName("historyList");
  list_->setAccessibleName(tr("Clipboard history"));
  list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  list_->setUniformItemSizes(true);
  list_->setMouseTracking(true);
  if (popup_) {
    list_->setItemDelegate(new PopupDelegate(list_));
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setCursor(Qt::PointingHandCursor);
  } else {
    list_->setItemDelegate(new RecordDelegate(list_));
  }
  list_->installEventFilter(this);
  columns_->addWidget(list_, 4);

  detail_ = new QWidget;
  detail_->setObjectName("historyDetails");
  auto* right = new QVBoxLayout(detail_);
  right->setContentsMargins(10, 9, 10, 9);
  right->setSpacing(7);
  preview_ = new QWidget;
  auto* stack = new QVBoxLayout(preview_);
  stack->setContentsMargins(3, 2, 3, 0);
  auto* info = new QHBoxLayout;
  metadata_ = new QLabel;
  metadata_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  stamp_ = new QLabel;
  info->addWidget(metadata_, 1);
  info->addWidget(stamp_);
  stack->addLayout(info);
  image_ = new ImagePreview;
  image_->setObjectName("historyImage");
  stack->addWidget(image_, 1);
  text_ = new QPlainTextEdit;
  text_->setReadOnly(true);
  text_->setObjectName("historyText");
  text_->setAccessibleName(tr("Preview"));
  text_->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
  stack->addWidget(text_, 1);
  right->addWidget(preview_, 1);

  auto* actions = new QHBoxLayout;
  actions->setSpacing(3);
  expand_ = action("historyExpand", "columns", tr("Preview"));
  expand_->setCheckable(true);
  pin_ = action("historyPin", "shot-pin", tr("Pin"));
  pin_->setCheckable(true);
  auto* remove = action("historyRemove", "remove", tr("Delete record"));
  more_ = action("historyActions", "more", tr("Image actions"));
  ocr_ = action("historyOcr", "ocr", tr("OCR"), true);
  actions->addWidget(expand_);
  if (!popup_) actions->addWidget(pin_);
  for (auto* button : {remove, more_, ocr_}) actions->addWidget(button);
  actions->addStretch();
  paste_ = action("historyPaste", {}, tr("Paste"), true);
  if (!popup_) actions->addWidget(paste_);
  auto* copyButton = action("historyCopy", "copy", tr("Copy"), true);
  actions->addWidget(copyButton);
  right->addLayout(actions);
  columns_->addWidget(detail_, 5);
  detail_->setVisible(!popup_);
  root->addWidget(panel_, 1);
  connect(copyButton, &QPushButton::clicked, this, [this] { copy(false); });
  connect(paste_, &QPushButton::clicked, this, [this] { copy(true); });
  connect(expand_, &QPushButton::toggled, this, &ClipboardDialog::updatePreview);
  connect(pin_, &QPushButton::clicked, this,
          [this](bool pin) { history_->setPinned(currentId(), pin); });
  connect(remove, &QPushButton::clicked, this, [this] { history_->remove(currentId()); });
  connect(more_, &QPushButton::clicked, this, &ClipboardDialog::imageMenu);
  connect(ocr_, &QPushButton::clicked, this, [this] {
    if (const auto* item = history_->find(currentId())) {
      const auto image = item->image;
      emit previewRequested(image, true);
    }
  });

  message_ = new QLabel;
  message_->setWordWrap(true);
  message_->setObjectName("historyWarning");
  root->addWidget(message_);
  auto* footer = new QHBoxLayout;
  status_ = new QLabel;
  status_->setObjectName("historyStatus");
  hint_ = new QLabel(tr("↑ ↓ Select   Enter Copy"));
  if (popup_) {
    auto* line = new QFrame;
    line->setObjectName("quickRule");
    line->setFixedHeight(1);
    root->addWidget(line);
    footer->setContentsMargins(6, 0, 0, 0);
    footer->setSpacing(5);
    footer->addWidget(status_);
    footer->addStretch();
    footer->addWidget(hint_);
    footer->addStretch();
    for (auto* button : {pin_, pause_, paste_}) {
      button->setFocusPolicy(Qt::NoFocus);
      footer->addWidget(button);
    }
  } else {
    footer->addWidget(status_, 1);
    footer->addWidget(hint_);
  }
  root->addLayout(footer);

  connect(history_, &ClipboardHistory::changed, this, [this] {
    if (isVisible()) refresh();
  });
  connect(history_, &ClipboardHistory::warningChanged, this, &ClipboardDialog::updateStatus);
  connect(list_, &QListWidget::currentRowChanged, this, &ClipboardDialog::updatePreview);
  if (popup_)
    connect(list_, &QListWidget::itemClicked, this, [this] { copy(false); });
  else
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { copy(false); });
  connect(search_, &QLineEdit::textChanged, this, [this] { refresh(false); });
  connect(new QShortcut(QKeySequence::Find, this), &QShortcut::activated, this, [this] {
    search_->setFocus();
    search_->selectAll();
  });
  connect(new QShortcut(QKeySequence::Close, this), &QShortcut::activated, this,
          &ClipboardDialog::reject);
  if (!popup_) {
    updateLayout();
    styleSettingsTitleBar(this);
  }
}

void ClipboardDialog::present(std::unique_ptr<ClipboardPlatform::PasteTarget> target) {
  ++presentation_;
  target_ = std::move(target);
#ifdef Q_OS_MACOS
  if (popup_) restoreFocus_ = ClipboardPlatform::popupFocusRestorer();
#endif
  history_->expire();
  search_->clear();
  filters_->button(All)->setChecked(true);
  expand_->setChecked(false);
  refresh(false);
  if (!isVisible()) {
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (screen) {
      if (popup_) {
        const auto area = screen->availableGeometry().adjusted(8, 8, -8, -8);
        const auto cursor = QCursor::pos();
        // Keep the popup stable while typing, even when a search has no matches.
        const int rows = qBound(6, list_->count(), 14);
        resize(QSize(450, 100 + rows * PopupDelegate::rowHeight).boundedTo(area.size()));
        const int top = cursor.y() + 10;
        const int y = top + height() <= area.bottom() + 1 ? top : cursor.y() - height() - 10;
        move(qMax(area.left(), qMin(cursor.x() - 32, area.right() - width() + 1)),
             qBound(area.top(), y, qMax(area.top(), area.bottom() - height() + 1)));
      } else {
        const auto area = screen->availableGeometry();
        resize(size().boundedTo(area.size() - QSize(24, 60)));
        move(area.center() - rect().center());
      }
    }
  }
  showNormal();
  raise();
  activateWindow();
  if (history_->options().enabled)
    search_->setFocus();
  else
    enable_->setFocus();
}

void ClipboardDialog::reject() {
  auto restore = std::move(restoreFocus_);
  QDialog::reject();
  if (restore) restore();
}

void ClipboardDialog::hideEvent(QHideEvent* event) {
  QDialog::hideEvent(event);
  target_.reset();
  restoreFocus_ = {};
  if (popup_) QToolTip::hideText();
  if (event->spontaneous()) return;
  // Do not retain sensitive previews in a hidden window after clearing history.
  const QSignalBlocker block(search_);
  search_->clear();
  list_->clear();
  previewId_.clear();
  image_->setImage({});
  text_->clear();
}

void ClipboardDialog::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  if (event->type() == QEvent::ActivationChange && (target_ || popup_) && !isActiveWindow()) {
    target_.reset();
    restoreFocus_ = {};
    paste_->setEnabled(false);
    updateStatus();
    if (popup_ && isVisible()) dismissIfUnfocused();
  }
}

void ClipboardDialog::dismissIfUnfocused() {
  // Let the settings dialog or the search field's context menu finish opening.
  QTimer::singleShot(0, this, [this, session = presentation_] {
    if (session != presentation_ || !isVisible() || QApplication::activeModalWidget() ||
        QApplication::activePopupWidget())
      return;
    if (!isActiveWindow() || QGuiApplication::focusWindow() != windowHandle()) hide();
  });
}

void ClipboardDialog::updateLayout() {
  if (popup_) return;
  static_cast<RecordDelegate*>(list_->itemDelegate())->compact = compact_;
  list_->doItemsLayout();
  hint_->setVisible(list_->count() && !compact_);
  columns_->setDirection(compact_ ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  layoutButton_->setIcon(icon(compact_ ? "columns" : "playlist"));
  describe(layoutButton_, compact_ ? tr("Switch to split view") : tr("Switch to compact list"));
  expand_->setVisible(compact_);
  updatePreview();
  const auto center = frameGeometry().center();
  setMinimumSize(compact_ ? 426 : 670, 375);
  resize(compact_ ? 456 : 802, isVisible() ? height() : 522);
  if (isVisible()) {
    auto* display = QGuiApplication::screenAt(center);
    const auto area = (display ? display : QGuiApplication::primaryScreen())->availableGeometry();
    move(qMax(area.left(), qMin(center.x() - width() / 2, area.right() - width())), y());
  }
}

QString ClipboardDialog::currentId() const {
  const auto* item = list_->currentItem();
  return item ? item->data(Id).toString() : QString();
}

void ClipboardDialog::refresh(bool keepSelection) {
  const QString previous = keepSelection ? currentId() : QString();
  const int previousRow = keepSelection ? list_->currentRow() : 0;
  const bool enabled = history_->options().enabled;
  const bool newlyEnabled = enabled && enable_->isVisible();
  const bool paused = history_->paused();
  pause_->setVisible(enabled);
  if (!popup_) pause_->setText(paused ? tr("Resume") : tr("Pause"));
  describe(pause_, paused ? tr("Resume recording") : tr("Pause recording"));
  pause_->setIcon(icon(paused ? "play" : "pause"));
  search_->setVisible(enabled);
  tabs_->setVisible(enabled && !popup_);
  clear_->setVisible(enabled);
  message_->hide();
  const auto query = search_->text().trimmed();
  const int filter = filters_->checkedId();
  const QSignalBlocker block(list_);
  list_->clear();
  bool unpinned = false;
  int row = -1;
  QVector<const ClipboardEntry*> matches;
  for (const auto& e : history_->entries()) {
    if (!e.pinned) unpinned = true;
    if ((filter == Pinned && !e.pinned) || (filter == Text && e.kind() != Kind::Text) ||
        (filter == Images && e.kind() != Kind::Image) ||
        (filter == Files && e.kind() != Kind::Files) || !e.matches(query))
      continue;
    matches.append(&e);
  }
  // Pin to the top only in the popup. Keep the classic timeline chronological.
  if (popup_)
    std::stable_partition(matches.begin(), matches.end(), [](const auto* e) { return e->pinned; });
  for (const auto* entry : matches) {
    const auto& e = *entry;
    if (previous == e.id) row = list_->count();
    auto title = summary(e);
    if (popup_ && e.kind() == Kind::Image) title += QStringLiteral("   ") + type(e);
    auto* item = new QListWidgetItem(title, list_);
    if (popup_ && e.kind() != Kind::Image) {
      const auto content = e.files.isEmpty() ? e.text : e.files.first();
      // Treat clipboard text as plain text, even if it contains HTML.
      const auto snippet = content.left(600).toHtmlEscaped().replace('\n', "<br>");
      item->setToolTip("<div>" + snippet + (content.size() > 600 ? "…" : "") + "</div>");
    }
    item->setData(Id, e.id);
    item->setData(Pin, e.pinned);
    const auto subtitle = type(e) + QStringLiteral("  ·  ") + timestamp(e.copied);
    item->setData(Subtitle, subtitle);
    item->setData(Qt::AccessibleDescriptionRole,
                  e.pinned ? tr("Pinned") + " " + subtitle : subtitle);
    if (e.kind() == Kind::Image) {
      const int side = qMin(e.image.width(), e.image.height());
      QPixmap thumb(80, 80);
      thumb.fill(Qt::transparent);
      QPainter painter(&thumb);
      painter.drawImage(
          thumb.rect(), e.image,
          QRect((e.image.width() - side) / 2, (e.image.height() - side) / 2, side, side));
      painter.end();
      item->setData(Thumb, thumb);
    } else {
      item->setData(Symbol, icon(e.kind() == Kind::Files ? "folder" : "shot-text"));
    }
  }
  clear_->setEnabled(unpinned);
  const bool empty = list_->count() == 0;
  panel_->setVisible(!empty);
  empty_->setVisible(empty);
  hint_->setVisible(!empty && !compact_);
  if (popup_) {
    pin_->setVisible(!empty);
    paste_->setVisible(!empty && history_->options().directPaste);
  }
  enable_->setVisible(!enabled);
  if (newlyEnabled) search_->setFocus();
  if (empty) {
    if (!enabled) {
      emptyTitle_->setText(tr("Clipboard history is off"));
      description_->setText(
          tr("Record new text, images and file paths from all apps, even in the tray. "
             "By default, records are erased when you quit."));
    } else if (filter != All || !query.isEmpty()) {
      emptyTitle_->setText(tr("No matching records"));
      description_->setText(popup_ ? tr("Try another search term.")
                                   : tr("Change the filter or search for another term."));
    } else {
      emptyTitle_->setText(paused ? tr("Recording paused") : tr("No history yet"));
      description_->setText(paused ? tr("Resume to record new copies.")
                                   : tr("Copy text, a picture or a file to see it here."));
    }
  } else {
    list_->setCurrentRow(row >= 0 ? row : qBound(0, previousRow, list_->count() - 1));
    list_->scrollToItem(list_->currentItem());
  }
  updatePreview();
  updateStatus();
}

void ClipboardDialog::updateStatus() {
  const auto& options = history_->options();
  const QString state = history_->paused() ? tr("Paused") : tr("Recording");
  const QString retention = options.persistent ? tr("Saved locally") : tr("This session only");
  if (!options.enabled)
    status_->setText(tr("Not recording"));
  else if (popup_)
    status_->setText(history_->paused() ? state : tr("%1 records").arg(list_->count()));
  else
    status_->setText(tr("%1 · %2 records · %3").arg(state).arg(history_->entries().size()).arg(retention));
  message_->setText(history_->warning());
  if (message_->text().isEmpty() && options.directPaste && !target_ && list_->count())
    message_->setText(tr("Use the global shortcut from a supported app to paste."));
  message_->setVisible(!message_->text().isEmpty());
}

void ClipboardDialog::updatePreview() {
  const auto* e = history_->find(currentId());
  if (e) {
    pin_->setChecked(e->pinned);
    describe(pin_, e->pinned ? tr("Unpin") : tr("Pin"));
    paste_->setEnabled(target_ != nullptr);
  }
  if (popup_) return;
  const bool visible = !compact_ || expand_->isChecked();
  preview_->setVisible(visible);
  columns_->setStretch(0, compact_ && visible ? 3 : 4);
  columns_->setStretch(1, compact_ && !visible ? 0 : 5);
  if (!e) {
    previewId_.clear();
    image_->setImage({});
    text_->clear();
    return;
  }
  const bool picture = e->kind() == Kind::Image;
  ocr_->setVisible(picture);
  more_->setVisible(picture);
  paste_->setVisible(history_->options().directPaste);
  describe(paste_, target_ ? tr("Paste into the previous window (Ctrl+Enter)")
                           : tr("Use the global shortcut from a supported app to paste."));
  const auto kind = e->kind() == Kind::Text
                        ? tr("%1 · %2 characters").arg(type(*e)).arg(e->text.size())
                        : type(*e);
  metadata_->setText(kind);
  stamp_->setText(e->copied.toLocalTime().toString("yyyy-MM-dd  HH:mm"));
  // A background copy should not reset the user's text selection or scroll.
  const auto nextId = visible ? e->id : QString();
  if (previewId_ == nextId) return;
  previewId_ = nextId;
  image_->setVisible(picture);
  image_->setImage(picture && visible ? e->image : QImage());
  text_->setVisible(!picture);
  QString content;
  if (!picture && visible) {
    if (e->files.isEmpty())
      content = e->text;
    else {
      QStringList paths;
      for (const auto& file : e->files) paths << QDir::toNativeSeparators(file);
      content = paths.join('\n');
    }
  }
  text_->setPlainText(content);
}

void ClipboardDialog::imageMenu() {
  const auto* e = history_->find(currentId());
  if (!e || e->image.isNull()) return;
  const auto image = e->image;
  AppMenu menu(this);
  menu.addAction(icon("new-window"), tr("Open in new window"), this,
                 [this, image] { emit previewRequested(image, false); });
  menu.addAction(icon("download"), tr("Save image as…"), this,
                 [this, image] { PinnedScreenshot::saveAs(this, image); });
  menu.addAction(icon("shot-pin"), tr("Pin image to screen"), this,
                 [this, image] { emit pinImageRequested(image); });
  menu.exec(more_->mapToGlobal(QPoint(0, more_->height())));
}

void ClipboardDialog::copy(bool paste) {
  const auto id = currentId();
  if (id.isEmpty()) return;
  if (paste && (!target_ || !history_->options().directPaste || !isActiveWindow())) return;
  const auto session = presentation_;
  if (!history_->copy(id)) {
    message_->setText(tr("Could not copy. Please try again."));
    message_->show();
    return;
  }
  // Clipboard ownership changes can synchronously dispatch window events.
  // Never take a target from a different invocation or after focus was lost.
  if (session != presentation_) return;
  std::shared_ptr<ClipboardPlatform::PasteTarget> target(std::move(target_));
  auto restore = std::move(restoreFocus_);
  hide();
  if (!paste) {
    if (restore) restore();
    return;
  }
  if (!target || !history_->options().directPaste || !target->activate()) {
    emit pasteFailed();
    return;
  }
  // Allow the former window to regain focus. Recheck the actual destination
  // and clipboard before sending any input. Never paste on a copy-only action.
  QTimer::singleShot(150, this, [this, target, session] {
    if (session != presentation_ || isVisible() || !history_->options().directPaste ||
        !history_->ownsCopy() || QApplication::queryKeyboardModifiers() != Qt::NoModifier ||
        !target->paste())
      emit pasteFailed();
  });
}

bool ClipboardDialog::eventFilter(QObject* watched, QEvent* event) {
  if ((watched == list_ || watched == search_) && event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    const int code = key->key();
    const auto mods = key->modifiers() & ~Qt::KeypadModifier;
    if (popup_ && mods == Qt::ControlModifier && code >= Qt::Key_1 && code <= Qt::Key_9) {
      const int row = code - Qt::Key_1;
      if (!key->isAutoRepeat() && row < list_->count()) {
        list_->setCurrentRow(row);
        copy(false);
      }
      return true;
    }
    if (popup_ && mods == Qt::AltModifier && code == Qt::Key_P) {
      if (!key->isAutoRepeat() && list_->count()) pin_->click();
      return true;
    }
    if (code == Qt::Key_Return || code == Qt::Key_Enter) {
      const bool paste = mods == Qt::ControlModifier || (popup_ && mods == Qt::AltModifier);
      if (!key->isAutoRepeat() && (mods == Qt::NoModifier || paste)) copy(paste);
      return true;
    }
    if (mods == Qt::NoModifier && watched == search_ && list_->count() &&
        (code == Qt::Key_Down || code == Qt::Key_Up)) {
      const int next = list_->currentRow() + (code == Qt::Key_Down ? 1 : -1);
      list_->setCurrentRow(qBound(0, next, list_->count() - 1));
      if (!popup_) list_->setFocus();
      return true;
    }
    if (mods == Qt::NoModifier && watched == list_) {
      if (code == Qt::Key_Delete) {
        if (!key->isAutoRepeat()) history_->remove(currentId());
        return true;
      }
      if (code == Qt::Key_Space && compact_) {
        expand_->click();
        return true;
      }
    }
  }
  return QDialog::eventFilter(watched, event);
}
