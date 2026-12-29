#include "SpeechDialog.h"

#include "AppItemView.h"
#include "AppStartup.h"
#include "MediaFiles.h"
#include "PlaylistModel.h"
#include "SpeechAudio.h"
#include "SpeechJob.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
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
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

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

class SegmentStart final : public QTableWidgetItem {
 public:
  explicit SegmentStart(qint64 ms) : QTableWidgetItem(timestamp(ms)) {
    setData(Qt::UserRole, ms);
  }
  bool operator<(const QTableWidgetItem& other) const override {
    return data(Qt::UserRole).toLongLong() < other.data(Qt::UserRole).toLongLong();
  }
};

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

  track_ = new QComboBox(this);
  track_->setObjectName("speechTrack");
  track_->setAccessibleName(tr("Audio track"));
  track_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  track_->setMinimumContentsLength(15);
  layout->addWidget(track_);

  options_ = new QBoxLayout(QBoxLayout::TopToBottom);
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
  model_->setObjectName("speechModel");
  model_->setAccessibleName(tr("Local model"));
  model_->addItem("Whisper Tiny", "tiny");
  if (SpeechJob::hasBaseModel()) model_->addItem("Whisper Base", "base");
  model_->setVisible(model_->count() > 1);
  options->addWidget(model_);
  options->addStretch();
  options_->addLayout(options);
  auto* actions = new QHBoxLayout;
  focus_ = new QCheckBox(tr("Enhance speech"), this);
  focus_->setObjectName("speechFocus");
  focus_->setToolTip(tr("Reduces interference from steady background music. Transcription takes "
                        "longer and may miss quiet speech. Singing and other speakers on the "
                        "same track cannot be fully separated."));
  actions->addWidget(focus_);
  actions->addStretch();
  start_ = new QPushButton(tr("Start transcription"), this);
  start_->setObjectName("speechStart");
  start_->ensurePolished();
  start_->setMinimumWidth(start_->sizeHint().width());
  actions->addWidget(start_);
  options_->addLayout(actions);
  layout->addLayout(options_);

  // Only user actions update preferences. In particular, temporarily missing
  // the optional Base model must not erase a saved choice.
  const auto remember = [this](QComboBox* box, const QString& key) {
    const int index = box->findData(QSettings().value(key));
    if (index >= 0) box->setCurrentIndex(index);
    connect(box, qOverload<int>(&QComboBox::activated), this, [box, key](int index) {
      QSettings().setValue(key, box->itemData(index));
    });
  };
  remember(language_, "speech/language");
  remember(model_, "speech/model");
  focus_->setChecked(QSettings().value("speech/focus", false).toBool());
  connect(focus_, &QCheckBox::clicked, this, [](bool checked) {
    QSettings().setValue("speech/focus", checked);
  });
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
  auto* results = new AppItemView::TableWidget(this);
  table_ = results;
  table_->setObjectName("speechResults");
  table_->setColumnCount(2);
  table_->setHorizontalHeaderLabels({tr("Include · Start"), tr("Transcript · Double-click to edit")});
  table_->horizontalHeaderItem(0)->setToolTip(
      tr("Only checked rows are copied or saved. Check a skipped row to include it again."));
  results->setupColumns({{"start", qMax(140, table_->horizontalHeader()->sectionSizeHint(0) + 20)},
                         {"transcript", 0}}, 0);
  table_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->verticalHeader()->setMinimumSectionSize(38);
  table_->setAlternatingRowColors(true);
  connect(table_, &QTableWidget::cellChanged, this, [this] {
    edited_ = true;
    updateExportControls(true);
  });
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
  copy_ = new QPushButton(tr("Copy checked"), this);
  txt_ = new QPushButton(tr("Save TXT…"), this);
  srt_ = new QPushButton(tr("Save SRT…"), this);
  footer->addWidget(copy_);
  footer->addStretch();
  footer->addWidget(txt_);
  footer->addWidget(srt_);
  layout->addLayout(footer);
  connect(copy_, &QPushButton::clicked, this, [this] {
    const QString text = transcript(false);
    if (text.isEmpty()) return updateExportControls();
    QApplication::clipboard()->setText(text);
    status_->setText(tr("Copied to clipboard."));
  });
  connect(txt_, &QPushButton::clicked, this, [this] { save(false); });
  connect(srt_, &QPushButton::clicked, this, [this] { save(true); });
  for (auto* button : findChildren<QPushButton*>()) button->setAutoDefault(false);
  setSource(path);
}

SpeechDialog::~SpeechDialog() {
  if (probeCancel_) *probeCancel_ = true;
}

void SpeechDialog::resizeEvent(QResizeEvent* event) {
  QDialog::resizeEvent(event);
  if (!options_) return;
  const int needed = options_->itemAt(0)->minimumSize().width() +
                     options_->itemAt(1)->minimumSize().width() + options_->spacing();
  const auto margins = layout()->contentsMargins();
  options_->setDirection(width() - margins.left() - margins.right() >= needed + 20
                             ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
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
  if (probeCancel_) *probeCancel_ = true;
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
  status_->setText(tr("All processing stays on this device. Choose the spoken language for better accuracy."));
  setBusy(false);
  probeTracks();
}

void SpeechDialog::probeTracks() {
  if (probeCancel_) *probeCancel_ = true;
  track_->hide();
  track_->clear();
  track_->addItem(tr("Audio track · Automatic"), -1);
  if (source_.isEmpty()) return;

  // The probe owns its inputs and can finish safely after a file switch or
  // dialog close. Only the GUI thread reads the results, after finished().
  const auto cancel = probeCancel_ = std::make_shared<std::atomic_bool>(false);
  const auto tracks = std::make_shared<QVector<SpeechAudio::Track>>();
  auto* thread = QThread::create([path = source_, cancel, tracks] {
    *tracks = SpeechAudio::tracks(path, *cancel);
  });
  connect(thread, &QThread::finished, this, [this, cancel, tracks] {
    if (*cancel) return;
    probeCancel_.reset();
    if (tracks->size() < 2) return;
    int number = 0;
    for (const auto& track : *tracks) {
      QStringList details{tr("Track %1").arg(++number)};
      if (!track.language.isEmpty()) details << track.language;
      details << tr("%1 ch").arg(track.channels);
      if (!track.title.isEmpty()) details << track.title;
      track_->addItem(details.join(" · "), track.index);
    }
    track_->show();
  });
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  thread->start(QThread::LowPriority);
}

void SpeechDialog::setBusy(bool running) {
  browse_->setEnabled(!running);
  language_->setEnabled(!running);
  model_->setEnabled(!running);
  focus_->setEnabled(!running);
  track_->setEnabled(!running);
  start_->setText(running ? tr("Cancel") : tr("Start transcription"));
  start_->setEnabled(!source_.isEmpty());
  progress_->setVisible(running);
  table_->setVisible(table_->rowCount() > 0);
  placeholder_->setVisible(!table_->rowCount());
  updateExportControls();
}

void SpeechDialog::updateExportControls(bool showCount) {
  int count = 0;
  if (!busy()) {
    for (int row = 0; row < table_->rowCount(); ++row) {
      if (table_->item(row, 0)->checkState() == Qt::Checked &&
          !table_->item(row, 1)->text().trimmed().isEmpty())
        ++count;
    }
  }
  for (auto* button : {copy_, txt_, srt_}) button->setEnabled(count > 0);
  if (busy() || !table_->rowCount()) return;
  if (!count)
    status_->setText(tr("Check at least one row with text to copy or save."));
  else if (showCount)
    status_->setText(tr("%1 of %2 segments included for copying and saving.")
                         .arg(count).arg(table_->rowCount()));
}

void SpeechDialog::start() {
  if (busy() || source_.isEmpty() || !canReplace()) return;
  edited_ = false;
  table_->setRowCount(0);
  placeholder_->setText(tr("Listening for speech…"));
  status_->setText(tr("Loading local model…"));
  progress_->setRange(0, 0);
  job_ = new SpeechJob(source_, language_->currentData().toByteArray(),
                       model_->currentData().toString() == "base", this,
                       SpeechJob::modelDirectory(), focus_->isChecked(),
                       track_->currentData().toInt());
  setBusy(true);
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
    if (!table_->rowCount()) placeholder_->setText(tr("No transcript available."));
    if (cancelled) status_->setText(tr("Cancelled. Completed segments are still available."));
    else if (!error.isEmpty()) status_->setText(error);
    else status_->setText(tr("Done · %1 segments. Check the text before exporting.").arg(table_->rowCount()));
    setBusy(false);
  });
  connect(job_, &QThread::finished, job_, &QObject::deleteLater);
  job_->start(QThread::LowPriority);
}

void SpeechDialog::appendSegment(qint64 startMs, qint64 endMs, const QString& text) {
  const QSignalBlocker block(table_);
  const int row = table_->rowCount();
  table_->insertRow(row);
  auto* time = new SegmentStart(startMs);
  time->setTextAlignment(Qt::AlignCenter);
  time->setFlags((time->flags() & ~Qt::ItemIsEditable) | Qt::ItemIsUserCheckable);
  time->setCheckState(Qt::Checked);
  time->setForeground(QColor("#aebfff"));
  time->setData(Qt::UserRole + 1, endMs);
  time->setData(Qt::UserRole + 2, row);
  // QTableWidget can move a row as soon as its sort key is set.
  QTableWidgetItem* cells[] = {time, new QTableWidgetItem(text)};
  const int key = table_->horizontalHeader()->sortIndicatorSection() == 1 ? 1 : 0;
  table_->setItem(row, 1 - key, cells[1 - key]);
  table_->setItem(row, key, cells[key]);
  if (!row) {
    placeholder_->hide();
    table_->show();
  }
  if (!busy()) updateExportControls();
}

QString SpeechDialog::transcript(bool subtitles) const {
  // Sorting the view is for proofreading. Export in the original time order,
  // including the order of segments with identical timestamps.
  QVector<const QTableWidgetItem*> included;
  for (int row = 0; row < table_->rowCount(); ++row) {
    const auto* time = table_->item(row, 0);
    if (time->checkState() == Qt::Checked) included.append(time);
  }
  std::sort(included.begin(), included.end(), [](const auto* a, const auto* b) {
    const auto start = a->data(Qt::UserRole).toLongLong();
    const auto other = b->data(Qt::UserRole).toLongLong();
    if (start != other) return start < other;
    return a->data(Qt::UserRole + 2).toInt() < b->data(Qt::UserRole + 2).toInt();
  });
  QStringList lines;
  int number = 0;
  for (const auto* time : included) {
    const QString text = table_->item(time->row(), 1)->text().trimmed();
    if (text.isEmpty()) continue;
    if (subtitles) {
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
