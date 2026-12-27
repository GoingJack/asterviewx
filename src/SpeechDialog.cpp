#include "SpeechDialog.h"

#include "AppStartup.h"
#include "MediaFiles.h"
#include "PlaylistModel.h"
#include "SpeechJob.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
const QStringList audioExtensions = {"mp3", "wav", "m4a", "aac", "flac", "ogg", "opus",
                                     "wma", "aiff", "aif", "amr", "ape", "mka", "ac3", "caf"};

QString timestamp(qint64 ms, bool precise = false) {
  const auto zero = QLatin1Char('0');
  QString time = QStringLiteral("%1:%2:%3").arg(ms / 3600000, 2, 10, zero)
      .arg(ms / 60000 % 60, 2, 10, zero).arg(ms / 1000 % 60, 2, 10, zero);
  if (precise) time += QStringLiteral(",%1").arg(ms % 1000, 3, 10, zero);
  return time;
}

QString droppedFile(const QMimeData* data) {
  const auto urls = data->urls();
  if (urls.size() != 1 || !urls.first().isLocalFile()) return {};
  const auto path = urls.first().toLocalFile();
  return SpeechDialog::isAudioFile(path) || PlaylistModel::isSupportedVideo(path) ? path : QString();
}
}  // namespace

bool SpeechDialog::isAudioFile(const QString& path) {
  return audioExtensions.contains(QFileInfo(path).suffix().toLower());
}

QString SpeechDialog::audioPatterns() { return "*." + audioExtensions.join(" *."); }

QString SpeechDialog::actionText() { return tr("Transcribe audio or video…"); }

SpeechDialog::SpeechDialog(const QString& path, QWidget* parent) : QDialog(parent) {
  setObjectName("speechDialog");
  setWindowTitle(tr("Offline transcription"));
  setWindowFlag(Qt::WindowContextHelpButtonHint, false);
  setWindowFlag(Qt::WindowMaximizeButtonHint, true);
  setAcceptDrops(true);
  resize(720, 510);
  styleSettingsTitleBar(this);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(20, 18, 20, 18);
  layout->setSpacing(12);
  auto* file = new QHBoxLayout;
  auto* icon = new QLabel(this);
  icon->setPixmap(QIcon(":/player-icons/transcribe.svg").pixmap(24, 24));
  file->addWidget(icon);
  name_ = new QLabel(this);
  name_->setObjectName("speechFile");
  name_->setTextFormat(Qt::PlainText);
  name_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  file->addWidget(name_, 1);
  browse_ = new QPushButton(tr("Choose file…"), this);
  file->addWidget(browse_);
  layout->addLayout(file);
  connect(browse_, &QPushButton::clicked, this, [this] {
    const QString path = QFileDialog::getOpenFileName(this, actionText(), source_,
        tr("Audio and video (%1 *.mp4 *.mkv *.mov *.avi *.webm *.flv *.m4v *.ts *.mts *.mpeg *.mpg *.wmv);;All files (*)")
            .arg(audioPatterns()));
    if (!path.isEmpty() && path != source_ && canReplace()) setSource(path);
  });

  auto* options = new QHBoxLayout;
  auto* label = new QLabel(tr("Spoken language"), this);
  options->addWidget(label);
  language_ = new QComboBox(this);
  language_->setObjectName("speechLanguage");
  label->setBuddy(language_);
  language_->addItem(tr("Auto-detect"), "auto");
  language_->addItem(tr("Chinese"), "zh");
  language_->addItem(tr("English"), "en");
  language_->addItem(tr("Japanese"), "ja");
  language_->addItem(tr("Korean"), "ko");
  options->addWidget(language_);
  model_ = new QComboBox(this);
  model_->setAccessibleName(tr("Local model"));
  model_->addItem("Whisper Tiny");
  if (SpeechJob::hasBaseModel()) model_->addItem("Whisper Base");
  model_->setVisible(model_->count() > 1);
  options->addWidget(model_);
  options->addStretch();
  start_ = new QPushButton(tr("Start transcription"), this);
  start_->setObjectName("speechStart");
  start_->ensurePolished();
  start_->setMinimumWidth(start_->sizeHint().width());
  options->addWidget(start_);
  layout->addLayout(options);
  connect(start_, &QPushButton::clicked, this, [this] {
    if (!job_) return start();
    job_->cancel();
    start_->setEnabled(false);
    status_->setText(tr("Cancelling…"));
  });

  progress_ = new QProgressBar(this);
  progress_->setTextVisible(false);
  progress_->setFixedHeight(4);
  layout->addWidget(progress_);
  table_ = new QTableWidget(0, 2, this);
  table_->setObjectName("speechResults");
  table_->setHorizontalHeaderLabels({tr("Start"), tr("Transcript · Double-click to edit")});
  table_->verticalHeader()->hide();
  table_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->verticalHeader()->setMinimumSectionSize(38);
  table_->horizontalHeader()->setStretchLastSection(true);
  table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  table_->horizontalHeader()->setSectionsClickable(false);
  table_->setColumnWidth(0, 100);
  table_->setShowGrid(false);
  table_->setAlternatingRowColors(true);
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  connect(table_, &QTableWidget::cellChanged, this, [this] { edited_ = true; });
  layout->addWidget(table_, 1);
  placeholder_ = new QLabel(this);
  placeholder_->setObjectName("speechPlaceholder");
  placeholder_->setAlignment(Qt::AlignCenter);
  placeholder_->setWordWrap(true);
  layout->addWidget(placeholder_, 1);

  status_ = new QLabel(this);
  status_->setTextFormat(Qt::PlainText);
  status_->setWordWrap(true);
  status_->setObjectName("speechStatus");
  layout->addWidget(status_);
  auto* footer = new QHBoxLayout;
  copy_ = new QPushButton(tr("Copy all"), this);
  txt_ = new QPushButton(tr("Save TXT…"), this);
  srt_ = new QPushButton(tr("Save SRT…"), this);
  footer->addWidget(copy_);
  footer->addStretch();
  footer->addWidget(txt_);
  footer->addWidget(srt_);
  layout->addLayout(footer);
  connect(copy_, &QPushButton::clicked, this, [this] {
    const QString text = transcript(false);
    if (text.isEmpty()) return;
    QApplication::clipboard()->setText(text);
    status_->setText(tr("Copied to clipboard."));
  });
  connect(txt_, &QPushButton::clicked, this, [this] { save(false); });
  connect(srt_, &QPushButton::clicked, this, [this] { save(true); });
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
  setSource(path);
}

void SpeechDialog::dragEnterEvent(QDragEnterEvent* event) {
  if (!busy() && !droppedFile(event->mimeData()).isEmpty()) event->acceptProposedAction();
}

void SpeechDialog::dropEvent(QDropEvent* event) {
  const QString path = droppedFile(event->mimeData());
  if (busy() || path.isEmpty() || path == source_ || !canReplace()) return;
  setSource(path);
  event->acceptProposedAction();
}

void SpeechDialog::reject() {
  if (!canReplace()) return;
  if (job_) job_->cancel();
  QDialog::reject();
}

bool SpeechDialog::canReplace() {
  if (!edited_) return true;
  return QMessageBox::question(this, windowTitle(), tr("Discard your unsaved transcript edits?"),
                               QMessageBox::Discard | QMessageBox::Cancel,
                               QMessageBox::Cancel) == QMessageBox::Discard;
}

void SpeechDialog::setSource(const QString& path) {
  source_ = path;
  edited_ = false;
  name_->setText(path.isEmpty() ? tr("Audio or video") : QFileInfo(path).fileName());
  name_->setToolTip(QDir::toNativeSeparators(path));
  table_->setRowCount(0);
  placeholder_->setText(path.isEmpty() ? tr("Drop an audio or video file here")
                                       : tr("Start transcription to see time-coded text here."));
  status_->setText(tr("Uses the default audio track. All processing stays on this device."));
  setBusy(false);
}

void SpeechDialog::setBusy(bool running) {
  browse_->setEnabled(!running);
  language_->setEnabled(!running);
  model_->setEnabled(!running);
  start_->setText(running ? tr("Cancel") : tr("Start transcription"));
  start_->setEnabled(!source_.isEmpty());
  progress_->setVisible(running);
  table_->setVisible(table_->rowCount() > 0);
  placeholder_->setVisible(!table_->rowCount());
  for (auto* button : {copy_, txt_, srt_}) button->setEnabled(!running && table_->rowCount());
}

void SpeechDialog::start() {
  if (busy() || source_.isEmpty() || !canReplace()) return;
  edited_ = false;
  table_->setRowCount(0);
  placeholder_->setText(tr("Listening for speech…"));
  status_->setText(tr("Loading local model…"));
  progress_->setRange(0, 0);
  setBusy(true);
  job_ = new SpeechJob(source_, language_->currentData().toByteArray(), model_->currentIndex() == 1, this);
  connect(job_, &SpeechJob::progress, this, [this](qint64 time, qint64 total) {
    if (!start_->isEnabled()) return;
    QString detail = timestamp(time);
    if (total > 0) {
      progress_->setRange(0, 100);
      progress_->setValue(int(qMin<qint64>(99, time * 100 / total)));
      detail += " / " + timestamp(total);
    }
    status_->setText(tr("Transcribing locally · %1").arg(detail));
  });
  connect(job_, &SpeechJob::segment, this, &SpeechDialog::appendSegment);
  connect(job_, &SpeechJob::completed, this, [this](const QString& error, bool cancelled) {
    job_ = nullptr;
    setBusy(false);
    if (!table_->rowCount()) placeholder_->setText(tr("No transcript available."));
    if (cancelled) status_->setText(tr("Cancelled. Completed segments are still available."));
    else if (!error.isEmpty()) status_->setText(error);
    else status_->setText(tr("Done · %1 segments. Check the text before exporting.").arg(table_->rowCount()));
  });
  connect(job_, &QThread::finished, job_, &QObject::deleteLater);
  job_->start(QThread::LowPriority);
}

void SpeechDialog::appendSegment(qint64 startMs, qint64 endMs, const QString& text) {
  const QSignalBlocker block(table_);
  const int row = table_->rowCount();
  table_->insertRow(row);
  auto* time = new QTableWidgetItem(timestamp(startMs));
  time->setTextAlignment(Qt::AlignCenter);
  time->setFlags(time->flags() & ~Qt::ItemIsEditable);
  time->setForeground(QColor("#aebfff"));
  time->setData(Qt::UserRole, startMs);
  time->setData(Qt::UserRole + 1, endMs);
  table_->setItem(row, 0, time);
  table_->setItem(row, 1, new QTableWidgetItem(text));
  if (!row) {
    placeholder_->hide();
    table_->show();
  }
}

QString SpeechDialog::transcript(bool subtitles) const {
  QStringList lines;
  int number = 0;
  for (int row = 0; row < table_->rowCount(); ++row) {
    const QString text = table_->item(row, 1)->text().trimmed();
    if (text.isEmpty()) continue;
    if (subtitles) {
      const auto* time = table_->item(row, 0);
      lines << QString::number(++number)
            << timestamp(time->data(Qt::UserRole).toLongLong(), true) + " --> " +
               timestamp(time->data(Qt::UserRole + 1).toLongLong(), true);
    }
    lines << text;
    if (subtitles) lines << QString();
  }
  return lines.join('\n');
}

QString SpeechDialog::writeTranscript(const QString& path, bool subtitles) const {
  const QString text = transcript(subtitles);
  if (text.isEmpty()) return tr("No transcript available.");
  if (!subtitles) return MediaFiles::writeText(text, path, source_);
  if (QFileInfo(path).suffix().toLower() != "srt" || MediaFiles::sameFile(source_, path))
    return tr("Choose a separate .srt file.");
  QBuffer input;
  input.setData(text.toUtf8());
  input.open(QIODevice::ReadOnly);
  return MediaFiles::copyDevice(input, path);
}

void SpeechDialog::save(bool subtitles) {
  const QFileInfo file(source_);
  const QString suffix = subtitles ? ".srt" : ".txt";
  QFileDialog dialog(this, subtitles ? tr("Save SRT…") : tr("Save TXT…"),
                     file.dir().filePath(file.completeBaseName() + suffix),
                     subtitles ? tr("Subtitles (*.srt)") : tr("Text files (*.txt)"));
  dialog.setAcceptMode(QFileDialog::AcceptSave);
  dialog.setDefaultSuffix(suffix.mid(1));
  if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return;
  const QString path = dialog.selectedFiles().first();
  const QString error = writeTranscript(path, subtitles);
  if (!error.isEmpty()) {
    QMessageBox::warning(this, windowTitle(), error);
    return;
  }
  edited_ = false;
  status_->setText(tr("Saved %1").arg(QFileInfo(path).fileName()));
}
