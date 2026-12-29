#include "OcrPanel.h"

#include "AppMenu.h"
#include "CommonWindow.h"
#include "MediaFiles.h"
#include "OcrJob.h"
#include "OcrOverlay.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace {
QPushButton* iconButton(QWidget* parent, const QString& icon, const QString& label) {
  auto* button = new QPushButton(parent);
  button->setIcon(QIcon(":/player-icons/" + icon + ".svg"));
  button->setAccessibleName(label);
  button->setToolTip(label);
  button->setFixedSize(30, 30);
  return button;
}

QString languageName(const QString& tag) {
  const QLocale locale(tag);
  const auto name = locale.nativeLanguageName();
  return name.isEmpty() || locale.language() == QLocale::C ? tag : name + " · " + tag;
}
}  // namespace

OcrPanel::OcrPanel(QGraphicsView* view, QWidget* parent)
    : QWidget(parent), overlay_(new OcrOverlay(view)) {
  setObjectName("ocrPanel");
  setAttribute(Qt::WA_StyledBackground);
  auto* body = new QVBoxLayout(this);
  body->setContentsMargins(12, 8, 12, 12);
  body->setSpacing(8);
  title_ = new QHBoxLayout;
  heading_ = new QLabel(tr("Extract text"), this);
  heading_->setObjectName("ocrHeading");
  title_->addWidget(heading_);
  title_->addStretch();
#ifdef Q_OS_WIN
  engine_ = new QLabel(this);
  engine_->setObjectName("ocrEngineLabel");
  title_->addWidget(engine_);
#endif
  close_ = iconButton(this, "close", tr("Close text recognition (Esc)"));
  title_->addWidget(close_);
  connect(close_, &QPushButton::clicked, this, &OcrPanel::closeRequested);
  body->addLayout(title_);

  options_ = new QHBoxLayout;
  options_->setSpacing(5);
  language_ = new QComboBox(this);
  language_->setObjectName("ocrLanguage");
  language_->setAccessibleName(tr("Recognition language"));
  language_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  language_->addItem(tr("Automatic"), QString());
  // Reserve room for the default choice before adding the longer language tags.
  language_->ensurePolished();
  language_->setMinimumWidth(language_->sizeHint().width());
  options_->addWidget(language_, 1);
  connect(language_, qOverload<int>(&QComboBox::activated), this, &OcrPanel::recognize);
  pick_ = new QPushButton(QIcon(":/player-icons/area.svg"), tr("Area"), this);
  pick_->setObjectName("ocrPick");
  pick_->setToolTip(tr("Drag a box to recognize just that area"));
  pick_->setCheckable(true);
  options_->addWidget(pick_);
  connect(pick_, &QPushButton::toggled, overlay_, &OcrOverlay::setPicking);
  connect(pick_, &QPushButton::toggled, this, &OcrPanel::updateHint);
  connect(overlay_, &OcrOverlay::regionPicked, this, &OcrPanel::recognize);
  auto* whole = new QPushButton(tr("Full image"), this);
  whole->setObjectName("ocrFull");
  whole->setToolTip(tr("Recognize the whole image again"));
  options_->addWidget(whole);
  connect(whole, &QPushButton::clicked, this, [this] {
    overlay_->resetRegion();
    recognize();
  });
  body->addLayout(options_);

  auto* searchRow = new QHBoxLayout;
  searchRow->setSpacing(3);
  search_ = new QLineEdit(this);
  search_->setObjectName("ocrSearch");
  search_->installEventFilter(this);
  search_->setClearButtonEnabled(true);
  search_->setPlaceholderText(tr("Find in image"));
  search_->setAccessibleName(search_->placeholderText());
  search_->addAction(QIcon(":/player-icons/search.svg"), QLineEdit::LeadingPosition);
  searchRow->addWidget(search_, 1);
  count_ = new QLabel(this);
  searchRow->addWidget(count_);
  previous_ = iconButton(this, "image-previous", tr("Previous match"));
  next_ = iconButton(this, "image-next", tr("Next match"));
  next_->setObjectName("ocrNext");
  searchRow->addWidget(previous_);
  searchRow->addWidget(next_);
  body->addLayout(searchRow);
  connect(search_, &QLineEdit::textChanged, this, [this] { find(0); });
  connect(search_, &QLineEdit::returnPressed, this, [this] { find(1); });
  connect(next_, &QPushButton::clicked, this, [this] { find(1); });
  connect(previous_, &QPushButton::clicked, this, [this] { find(-1); });

  pages_ = new QStackedWidget(this);
  message_ = new QLabel(this);
  message_->setAlignment(Qt::AlignCenter);
  message_->setTextFormat(Qt::PlainText);
  message_->setWordWrap(true);
  message_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  pages_->addWidget(message_);
  text_ = new QPlainTextEdit(this);
  text_->setObjectName("ocrText");
  text_->setAccessibleName(tr("Recognized text"));
  text_->setReadOnly(true);
  text_->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
  text_->setMinimumHeight(40);
  pages_->addWidget(text_);
  body->addWidget(pages_, 1);
  connect(overlay_, &OcrOverlay::selectionChanged, this, &OcrPanel::select);
  connect(text_, &QPlainTextEdit::selectionChanged, this, [this] {
    const auto cursor = text_->textCursor();
    overlay_->select(cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart(),
                     text_->hasFocus());
    copy_->setText(cursor.hasSelection() ? tr("Copy selection") : tr("Copy all"));
  });
  hint_ = new QLabel(this);
  hint_->setTextFormat(Qt::PlainText);
  hint_->setWordWrap(true);
  body->addWidget(hint_);
  feedback_ = new QTimer(this);
  feedback_->setSingleShot(true);
  connect(feedback_, &QTimer::timeout, this, &OcrPanel::updateHint);

  auto* actions = new QHBoxLayout;
  actions->setSpacing(6);
  edit_ = iconButton(this, "shot-pen", tr("Edit a copy before saving or copying"));
  edit_->setObjectName("ocrEdit");
  save_ = new QPushButton(tr("Save TXT…"), this);
  save_->setObjectName("ocrSave");
  copy_ = new QPushButton(tr("Copy all"), this);
  copy_->setObjectName("ocrCopy");
  actions->addWidget(edit_);
  actions->addWidget(save_);
  actions->addWidget(copy_, 1);
  body->addLayout(actions);
  connect(copy_, &QPushButton::clicked, this, &OcrPanel::copy);
  connect(save_, &QPushButton::clicked, this, &OcrPanel::save);
  connect(edit_, &QPushButton::clicked, this, &OcrPanel::editCopy);
  // Match navigation moves focus to a button. Keep Copy local to the panel
  // so it cannot intercept the media list or the editable proofread dialog.
  auto* copyKey = new QShortcut(QKeySequence::Copy, this);
  copyKey->setContext(Qt::WidgetWithChildrenShortcut);
  connect(copyKey, &QShortcut::activated, this, &OcrPanel::copy);
  auto* saveKey = new QShortcut(QKeySequence::Save, this);
  connect(saveKey, &QShortcut::activated, this, &OcrPanel::save);
  setMinimumWidth(qMax(250, body->minimumSize().width()));
  hide();
}

OcrPanel::~OcrPanel() {
  if (job_) job_->requestInterruption();
}

bool OcrPanel::eventFilter(QObject* watched, QEvent* event) {
  // Ctrl+F leaves focus in the search box. A selection in that box takes
  // precedence, otherwise copy the highlighted match from the image.
  if (watched == search_ && event->type() == QEvent::KeyPress &&
      static_cast<QKeyEvent*>(event)->matches(QKeySequence::Copy) &&
      !search_->hasSelectedText() && text_->textCursor().hasSelection()) {
    copy();
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

bool OcrPanel::event(QEvent* event) {
  // Let the focused button or selection handle these keys before the main
  // window's play/pause and seek shortcuts get a chance to intercept them.
  if (event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if ((key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier) ||
        ((key->key() == Qt::Key_Left || key->key() == Qt::Key_Right) &&
         key->modifiers() == Qt::ShiftModifier)) {
      event->accept();
      return true;
    }
  }
  return QWidget::event(event);
}

void OcrPanel::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  const bool compact = event->size().height() < 310;
  if (heading_->isHidden() == compact) return;
  heading_->setVisible(!compact);
#ifdef Q_OS_WIN
  engine_->setVisible(!compact);
#endif
  hint_->setVisible(!compact);
  auto* from = compact ? title_ : options_;
  auto* to = compact ? options_ : title_;
  from->removeWidget(close_);
  to->addWidget(close_);
  setMinimumWidth(qMax(250, layout()->minimumSize().width()));
}

void OcrPanel::start(const QImage& image, int rotation, const QString& original) {
  image_ = image;
  image_.setDevicePixelRatio(1);
  rotation_ = rotation;
  original_ = original;
  overlay_->setPage(image.size(), rotation);
  show();
  recognize();
}

void OcrPanel::stop() {
  if (job_) job_->requestInterruption();
  pending_ = false;
  image_ = {};
  original_.clear();
  pick_->setChecked(false);
  overlay_->setPage({}, 0);
  search_->clear();
  text_->clear();
  hide();
}

void OcrPanel::engineChanged() {
  // Different engines may have different language packs. Keep the crop
  // and discard old jobs and choices, even in a temporarily closed panel.
  language_->clear();
  language_->addItem(tr("Automatic"), QString());
  recognize();
}

void OcrPanel::recognize() {
  if (image_.isNull()) return;
#ifdef Q_OS_WIN
  engine_->clear();
  engine_->setToolTip({});
#endif
  language_->setToolTip(language_->currentText());
  pick_->setChecked(false);
  overlay_->setLayout({});
  text_->clear();
  search_->clear();
  find(0);
  for (auto* button : {edit_, save_, copy_}) button->setEnabled(false);
  // Ctrl+F can be used as soon as the panel opens. Run any query typed
  // during recognition against the incoming text when it is ready.
  search_->setEnabled(true);
  pages_->setCurrentWidget(message_);
  message_->setText(tr("Recognizing on this device…"));
  updateHint();
  if (job_) {
    // Coalesce rapid rotations and language changes, never publish stale results.
    job_->requestInterruption();
    pending_ = true;
    return;
  }
  runJob();
}

void OcrPanel::runJob() {
  pending_ = false;
  job_ = new OcrJob(image_, rotation_, overlay_->region(), language_->currentData().toString());
  connect(job_, &QThread::finished, this, [this] {
    auto* finished = job_;
    job_ = nullptr;
    if (pending_) runJob();
    else if (!image_.isNull()) showResult(*finished);
  });
  connect(job_, &QThread::finished, job_, &QObject::deleteLater);
  job_->start(QThread::LowPriority);
}

void OcrPanel::showResult(const OcrJob& job) {
  const auto current = language_->currentData();
  language_->clear();
  language_->addItem(tr("Automatic"), QString());
  for (const auto& tag : job.languages) language_->addItem(languageName(tag), tag);
  language_->setCurrentIndex(qMax(0, language_->findData(current)));
  language_->setToolTip(language_->currentText());
#ifdef Q_OS_WIN
  if (job.error.isEmpty()) {
    const auto name = job.engines.used == Ocr::Engine::Windows ? QStringLiteral("Windows OCR")
                                                              : QStringLiteral("Tesseract");
    engine_->setText(name);
    const auto detail = job.engines.fallbackReason.isEmpty()
        ? name : tr("Switched to Tesseract automatically.\n%1").arg(job.engines.fallbackReason);
    engine_->setToolTip(detail);
    language_->setToolTip(language_->currentText() + '\n' + detail);
  }
#endif
  if (job.layout.text().isEmpty()) {
    search_->setEnabled(false);
    message_->setText(job.error.isEmpty()
        ? tr("No text found. Rotate the image upright, choose a language or select a smaller area.")
        : job.error);
  } else {
    overlay_->setLayout(job.layout);
    text_->setPlainText(job.layout.text());
    pages_->setCurrentWidget(text_);
    find(0);
    for (auto* button : {edit_, save_, copy_}) button->setEnabled(true);
  }
  updateHint();
}

void OcrPanel::updateHint() {
  feedback_->stop();
  if (pick_->isChecked()) hint_->setText(tr("Drag on the image. Press Esc to cancel."));
  else if (text_->document()->isEmpty()) hint_->setText(tr("Images are processed locally."));
  else hint_->setText(tr("Drag to select text or double-click a line."));
}

bool OcrPanel::cancelPicking() {
  if (!pick_->isChecked()) return false;
  pick_->setChecked(false);
  return true;
}

void OcrPanel::select(int anchor, int position) {
  auto cursor = text_->textCursor();
  cursor.setPosition(anchor);
  cursor.setPosition(position, QTextCursor::KeepAnchor);
  text_->setTextCursor(cursor);
  text_->ensureCursorVisible();
}

void OcrPanel::find(int step) {
  const QString query = search_->text();
  if (!step) {
    matches_.clear();
    match_ = -1;
    if (!query.isEmpty()) {
      const auto text = text_->toPlainText();
      int offset = 0;
      while ((offset = text.indexOf(query, offset, Qt::CaseInsensitive)) >= 0) {
        matches_.append(offset);
        offset += query.size();
      }
    }
    select(0, 0);
  }
  const int total = matches_.size();
  next_->setEnabled(total > 1);
  previous_->setEnabled(total > 1);
  if (!total) {
    count_->setText(query.isEmpty() || job_ ? QString() : tr("0 found"));
    return;
  }
  match_ = step ? (match_ + step + total) % total : 0;
  count_->setText(QString("%1/%2").arg(match_ + 1).arg(total));
  const int start = matches_.at(match_);
  select(start, start + query.size());
  overlay_->select(start, query.size(), true);
}

void OcrPanel::focusSearch() {
  search_->setFocus();
  search_->selectAll();
}

void OcrPanel::selectAll() { text_->selectAll(); }

void OcrPanel::copy() {
  if (!copy_->isEnabled()) return;
  if (text_->textCursor().hasSelection()) text_->copy();
  else QApplication::clipboard()->setText(text_->toPlainText());
  hint_->setText(tr("Text copied"));
  feedback_->start(1600);
}

void OcrPanel::addActions(AppMenu& menu) {
  if (!copy_->isEnabled()) return;
  if (text_->textCursor().hasSelection())
    menu.addAction(tr("Copy selection"), this, &OcrPanel::copy);
  menu.addAction(tr("Copy all text"), this, [this] {
    selectAll();
    copy();
  });
  menu.addAction(tr("Save TXT…"), this, &OcrPanel::save);
  menu.addSeparator();
}

void OcrPanel::save() {
  if (save_->isEnabled()) saveText(this, text_->toPlainText());
}

void OcrPanel::saveText(QWidget* parent, const QString& text) {
  const QString original = original_;
  const QString name = original.isEmpty() ? tr("Extracted text") : QFileInfo(original).completeBaseName();
  QFileDialog dialog(parent, tr("Save text"), name + ".txt", tr("Text files (*.txt)"));
  dialog.setAcceptMode(QFileDialog::AcceptSave);
  dialog.setDefaultSuffix("txt");
  if (dialog.exec() != QDialog::Accepted) return;
  const auto error = MediaFiles::writeText(text, dialog.selectedFiles().first(), original);
  if (!error.isEmpty()) QMessageBox::warning(parent, tr("Save text"), error);
}

void OcrPanel::editCopy() {
  // Keep corrections separate from the scan so offsets always refer to the original image.
  CommonDialog dialog(CommonDialog::Mode::Resizable, this);
  dialog.setObjectName("ocrEditor");
  dialog.setWindowTitle(tr("Edit a copy"));
  dialog.resize(540, 400);
  auto* body = dialog.contentLayout();
  body->setContentsMargins(12, 12, 12, 12);
  body->setSpacing(10);
  auto* editor = new QPlainTextEdit(text_->toPlainText(), &dialog);
  body->addWidget(editor);
  auto* actions = new QHBoxLayout;
  actions->addStretch();
  auto* close = new QPushButton(tr("Close"), &dialog);
  auto* save = new QPushButton(tr("Save TXT…"), &dialog);
  auto* copy = new QPushButton(tr("Copy all"), &dialog);
  copy->setObjectName("ocrCopy");
  for (auto* button : {close, save, copy}) actions->addWidget(button);
  body->addLayout(actions);
  connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
  connect(copy, &QPushButton::clicked, &dialog, [this, editor, copy] {
    QApplication::clipboard()->setText(editor->toPlainText());
    copy->setText(tr("Text copied"));
  });
  connect(editor, &QPlainTextEdit::textChanged, &dialog, [this, copy] { copy->setText(tr("Copy all")); });
  connect(save, &QPushButton::clicked, &dialog, [this, editor, &dialog] {
    saveText(&dialog, editor->toPlainText());
  });
  connect(new QShortcut(QKeySequence::Save, &dialog), &QShortcut::activated, save, &QPushButton::click);
  dialog.exec();
}
