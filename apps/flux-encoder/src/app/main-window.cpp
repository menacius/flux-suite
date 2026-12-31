#include "app/main-window.h"
#include "flux-locale.h"
#include "ui/preview-controls.h"
#include "app/profile-editor-dialog.h"
#include "core/ffmpeg-capabilities.h"
#include "core/job-builder.h"
#include "core/profile-catalog.h"
#include "ui/flux/flux-modern-controls.h"
#include "ui/flux/flux-icons.h"
#include "ui/flux-branding.h"
#include "providers/provider-catalog.h"
#include "providers/render-provider-support.h"
#include "providers/render-source-descriptor.h"

#include <QtConcurrent>
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDockWidget>
#include <QFileIconProvider>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QCloseEvent>
#include <QComboBox>
#include <QPalette>
#include <QColor>
#include <QSettings>
#include <QFile>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMap>
#include <QMessageBox>
#include <QMimeData>
#include <QDrag>
#include <QAbstractItemView>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QProcess>
#include <QRegularExpression>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QPixmap>
#include <QKeySequence>
#include <QFileSystemModel>
#include <QVBoxLayout>
#include <QFrame>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <functional>
#include "fxm-static-regex.h"

namespace flux {
namespace {
constexpr char kPresetMimeType[] = "application/x-flux-encoder-preset";

class PresetTreeWidget final : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
protected:
    void startDrag(Qt::DropActions supportedActions) override {
        QTreeWidgetItem *item=currentItem();
        if(!item || item->data(0,Qt::UserRole+1).toString()!=QStringLiteral("profile") || item->isDisabled()) return;
        auto *mime=new QMimeData();
        mime->setData(kPresetMimeType,item->data(0,Qt::UserRole).toString().toUtf8());
        auto *drag=new QDrag(this); drag->setMimeData(mime); drag->setPixmap(viewport()->grab(visualItemRect(item)));
        drag->exec(Qt::CopyAction);
        Q_UNUSED(supportedActions);
    }
};

// Progress column: a slim bar inside the cell, as in Adobe Media Encoder's queue.
class QueueProgressDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QString text = opt.text;
        opt.text.clear();
        QApplication::style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        const double value = std::clamp(index.data(Qt::UserRole).toDouble(), 0.0, 100.0);
        const QRectF cell = QRectF(option.rect).adjusted(6, 0, -6, 0);
        const QRectF track(cell.left(), cell.center().y() - 3, cell.width(), 6);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(255, 255, 255, 26));
        painter->drawRoundedRect(track, 3, 3);
        if (value > 0.0) {
            painter->setBrush(QColor(0x2f, 0x8f, 0x63));
            painter->drawRoundedRect(QRectF(track.left(), track.top(), track.width() * value / 100.0, track.height()), 3, 3);
        }
        painter->restore();
        Q_UNUSED(text);
    }
};

class QueueDropTable final : public QTableWidget {
public:
    using ApplyCallback=std::function<bool(const QString&,int,QString*)>;
    explicit QueueDropTable(QWidget *parent=nullptr):QTableWidget(parent){setAcceptDrops(true);viewport()->setAcceptDrops(true);setDropIndicatorShown(true);}
    ApplyCallback applyPreset;
protected:
    void dragEnterEvent(QDragEnterEvent *e) override { if(e->mimeData()->hasFormat(kPresetMimeType)){e->setDropAction(Qt::CopyAction);e->acceptProposedAction();}else QTableWidget::dragEnterEvent(e); }
    void dragMoveEvent(QDragMoveEvent *e) override { if(e->mimeData()->hasFormat(kPresetMimeType)){e->setDropAction(Qt::CopyAction);e->acceptProposedAction();}else QTableWidget::dragMoveEvent(e); }
    void dropEvent(QDropEvent *e) override {
        if(!e->mimeData()->hasFormat(kPresetMimeType)){QTableWidget::dropEvent(e);return;}
        const QString uuid=QString::fromUtf8(e->mimeData()->data(kPresetMimeType));
#if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
        const int row=rowAt(int(e->position().y()));
#else
        const int row=rowAt(e->pos().y());
#endif
        QString error;
        if(applyPreset && applyPreset(uuid,row,&error)){e->setDropAction(Qt::CopyAction);e->accept();}
        else {e->ignore(); if(!error.isEmpty()) QToolTip::showText(viewport()->mapToGlobal(e->position().toPoint()),error,this);}
    }
};

class FluxEncoderDockTitleBar final : public QWidget {
public:
    explicit FluxEncoderDockTitleBar(const QString &title, QDockWidget *dock)
        : QWidget(dock), dock_(dock)
    {
        setObjectName(QStringLiteral("FluxEncoderDockTitleBar"));
        setFixedHeight(30);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 0, 5, 0);
        layout->setSpacing(3);
        title_ = new QLabel(title, this);
        title_->setObjectName(QStringLiteral("FluxEncoderDockTitle"));
        layout->addWidget(title_);
        layout->addStretch(1);
        auto *menu = new QToolButton(this);
        menu->setObjectName(QStringLiteral("FluxEncoderDockMenuButton"));
        menu->setIcon(flux::ui::fluxIcon(QStringLiteral("menu-2")));
        menu->setIconSize(QSize(16, 16));
        menu->setAutoRaise(true);
        menu->setPopupMode(QToolButton::InstantPopup);
        auto *dockMenu = new QMenu(menu);
        QAction *floating = dockMenu->addAction(flux_text("FluxEncoder.Floating"));
        floating->setCheckable(true);
        floating->setChecked(dock_->isFloating());
        // Only user activation may change the dock's floating state. Connecting
        // toggled() here creates a re-entrant setFloating() call when Qt emits
        // topLevelChanged() while a dock drag is already in progress.
        QObject::connect(floating, &QAction::triggered, dock_, &QDockWidget::setFloating);
        QObject::connect(dock_, &QDockWidget::topLevelChanged, floating,
                         [floating](bool topLevel) {
                             const QSignalBlocker blocker(floating);
                             floating->setChecked(topLevel);
                         });
        dockMenu->addSeparator();
        dockMenu->addAction(flux_text("FluxEncoder.ClosePanel"), dock_, &QDockWidget::hide);
        menu->setMenu(dockMenu);
        layout->addWidget(menu);
    }
private:
    QDockWidget *dock_ = nullptr;
    QLabel *title_ = nullptr;
};

QLabel *panelTitle(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text.toUpper(), parent);
    QFont font = label->font(); font.setBold(true); font.setPointSizeF(font.pointSizeF() * 0.92);
    label->setFont(font); label->setContentsMargins(10, 6, 10, 6);
    label->setObjectName(QStringLiteral("PanelTitle"));
    return label;
}
QPushButton *queueSettingsLink(const QString &text, QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(QStringLiteral("QueueSettingsLink"));
    button->setFlat(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    button->setStyleSheet(QStringLiteral(
        "QPushButton#QueueSettingsLink{border:0;background:transparent;text-align:left;padding:1px 4px;color:#42a274;}"
        "QPushButton#QueueSettingsLink:hover{text-decoration:underline;color:#62bd90;}"
        "QPushButton#QueueSettingsLink:pressed{color:#8ad0ad;}"
        "QPushButton#QueueSettingsLink:focus{border:1px solid #42a274;padding:0px 3px;}"
        "QPushButton#QueueSettingsLink:disabled{color:palette(disabled, text);}"
        "QPushButton#QueueSettingsLink[queueSelected=\"true\"],"
        "QPushButton#QueueSettingsLink[queueSelected=\"true\"]:hover{color:palette(highlighted-text);}"));
    return button;
}

QToolButton *queueSettingsSplitLink(const QString &text, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setText(text);
    button->setObjectName(QStringLiteral("QueueSettingsSplitLink"));
    button->setPopupMode(QToolButton::MenuButtonPopup);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    button->setStyleSheet(QStringLiteral(
        "QToolButton#QueueSettingsSplitLink{border:0;background:transparent;text-align:left;padding:1px 18px 1px 4px;color:#42a274;}"
        "QToolButton#QueueSettingsSplitLink:hover{text-decoration:underline;color:#62bd90;}"
        "QToolButton#QueueSettingsSplitLink:pressed,QToolButton#QueueSettingsSplitLink:checked{color:#8ad0ad;}"
        "QToolButton#QueueSettingsSplitLink:focus{border:1px solid #42a274;padding:0px 17px 0px 3px;}"
        "QToolButton#QueueSettingsSplitLink:disabled{color:palette(disabled, text);}"
        "QToolButton#QueueSettingsSplitLink::menu-button{width:16px;border:0;border-left:1px solid palette(mid);}"
        "QToolButton#QueueSettingsSplitLink[queueSelected=\"true\"],"
        "QToolButton#QueueSettingsSplitLink[queueSelected=\"true\"]:hover{color:palette(highlighted-text);}"));
    return button;
}

QString timeText(qint64 seconds)
{
    if (seconds < 0) return QStringLiteral("—");
    return QStringLiteral("%1:%2:%3").arg(seconds / 3600, 2, 10, QLatin1Char('0'))
        .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

qint64 probeDurationMs(const QString &ffprobePath, const QString &sourcePath)
{
    if (ffprobePath.isEmpty() || sourcePath.isEmpty()) return 0;
    QProcess process;
    process.start(ffprobePath, {QStringLiteral("-v"), QStringLiteral("error"),
                                QStringLiteral("-show_entries"), QStringLiteral("format=duration"),
                                QStringLiteral("-of"), QStringLiteral("default=noprint_wrappers=1:nokey=1"),
                                sourcePath});
    if (!process.waitForFinished(8000)) { process.kill(); process.waitForFinished(); return 0; }
    bool ok = false;
    const double seconds = QString::fromUtf8(process.readAllStandardOutput()).trimmed().toDouble(&ok);
    return ok && seconds > 0.0 ? qRound64(seconds * 1000.0) : 0;
}

struct MotionProjectSource {
    QString storeFile;
    QJsonObject title;
};

bool findMotionProject(const QString &storePath, const QString &projectId,
                       MotionProjectSource *result, QString *error)
{
    const QFileInfo supplied(storePath);
    if (!supplied.exists()) {
        if (error) *error = flux_text("FluxEncoder.FluxMotionSProjectStoreDoesNot")
                                .arg(QDir::toNativeSeparators(storePath));
        return false;
    }

    QStringList candidates;
    if (supplied.isFile()) {
        candidates << supplied.absoluteFilePath();
    } else {
        const QDir root(supplied.absoluteFilePath());
        const QDir stores(root.filePath(QStringLiteral("scene-collection-titles")));
        for (const QFileInfo &file : stores.entryInfoList(
                 {QStringLiteral("*.json")}, QDir::Files, QDir::Time))
            candidates << file.absoluteFilePath();
        for (const QFileInfo &file : root.entryInfoList(
                 {QStringLiteral("*.json")}, QDir::Files, QDir::Time))
            candidates << file.absoluteFilePath();
    }

    constexpr qint64 kMaximumProjectStoreBytes = 256 * 1024 * 1024;
    for (const QString &candidate : candidates) {
        QFile file(candidate);
        if (file.size() > kMaximumProjectStoreBytes ||
            !file.open(QIODevice::ReadOnly))
            continue;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
        if (parseError.error != QJsonParseError::NoError)
            continue;
        QJsonArray titles;
        if (document.isArray())
            titles = document.array();
        else if (document.isObject())
            titles = document.object().value(QStringLiteral("titles")).toArray();
        for (const QJsonValue &value : titles) {
            const QJsonObject title = value.toObject();
            if (title.value(QStringLiteral("id")).toString() == projectId) {
                if (result) {
                    result->storeFile = candidate;
                    result->title = title;
                }
                if (error) error->clear();
                return true;
            }
        }
    }

    if (error)
        *error = flux_text("FluxEncoder.TheSavedFluxMotionProjectWasNot");
    return false;
}

QString safeOutputBaseName(QString name)
{
    name = name.trimmed();
    name = fxm_safe_file_name(name);
    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    return name.isEmpty() ? QStringLiteral("Flux Motion Export") : name;
}

QString formatEstimatedBytes(double bytes)
{
    const QStringList units{QStringLiteral("B"),QStringLiteral("KB"),QStringLiteral("MB"),QStringLiteral("GB"),QStringLiteral("TB")};
    int unit=0; while(bytes>=1024.0 && unit<units.size()-1){bytes/=1024.0;++unit;}
    return QStringLiteral("%1 %2").arg(bytes,0,'f',unit<2?0:2).arg(units.at(unit));
}


QString profileFormatKey(const RenderProfile &profile)
{
    const QString encoder = profile.videoEncoder.toLower();
    const QString audio = profile.audioEncoder.toLower();
    if (encoder.contains(QStringLiteral("h264")) || encoder.contains(QStringLiteral("x264")))
        return QStringLiteral("h264");
    if (encoder.contains(QStringLiteral("hevc")) || encoder.contains(QStringLiteral("h265")) || encoder.contains(QStringLiteral("x265")))
        return QStringLiteral("hevc");
    if (encoder.contains(QStringLiteral("av1")))
        return QStringLiteral("av1");
    if (encoder.contains(QStringLiteral("prores")))
        return QStringLiteral("prores");
    if (encoder.contains(QStringLiteral("dnx")))
        return QStringLiteral("dnx");
    if (encoder.contains(QStringLiteral("mpeg2")))
        return QStringLiteral("mpeg2");
    if (encoder.contains(QStringLiteral("vp9")))
        return QStringLiteral("vp9");
    if (encoder.isEmpty()) {
        if (audio.contains(QStringLiteral("mp3"))) return QStringLiteral("mp3");
        if (audio.contains(QStringLiteral("flac"))) return QStringLiteral("flac");
        if (audio.startsWith(QStringLiteral("pcm_"))) return QStringLiteral("wav");
        if (audio.contains(QStringLiteral("aac"))) return QStringLiteral("aac-audio");
        return QStringLiteral("audio");
    }
    return profile.container.toLower();
}

QString profileFormatLabel(const RenderProfile &profile)
{
    const QString key = profileFormatKey(profile);
    if (key == QStringLiteral("h264")) return QStringLiteral("H.264");
    if (key == QStringLiteral("hevc")) return QStringLiteral("HEVC (H.265)");
    if (key == QStringLiteral("av1")) return QStringLiteral("AV1");
    if (key == QStringLiteral("prores")) return QStringLiteral("Apple ProRes");
    if (key == QStringLiteral("dnx")) return QStringLiteral("DNxHR / DNxHD");
    if (key == QStringLiteral("mpeg2")) return QStringLiteral("MPEG2");
    if (key == QStringLiteral("vp9")) return QStringLiteral("WebM (VP9)");
    if (key == QStringLiteral("mp3")) return QStringLiteral("MP3");
    if (key == QStringLiteral("flac")) return QStringLiteral("FLAC");
    if (key == QStringLiteral("wav")) return QStringLiteral("Waveform Audio");
    if (key == QStringLiteral("aac-audio")) return QStringLiteral("AAC Audio");
    return profile.container.toUpper();
}

QString estimatedSizeText(const QueueJob &job)
{
    if (job.durationMs <= 0) return QStringLiteral("—");
    const auto &p = job.profileSnapshot;
    const double seconds = job.durationMs / 1000.0;
    const double audio = p.audioEncoder.isEmpty() ? 0.0 : p.audioBitrateKbps;
    if (p.videoEncoder.isEmpty())
        return formatEstimatedBytes((audio*1000.0/8.0)*seconds*1.018);
    if (p.videoBitrateKbps > 0) {
        const double bytes=((p.videoBitrateKbps+audio)*1000.0/8.0)*seconds*1.018;
        return formatEstimatedBytes(bytes);
    }
    const int width=p.width>0?p.width:1920; const int height=p.height>0?p.height:1080;
    const double fps=p.frameRate>0?p.frameRate:30.0; const int q=p.quality<0?20:p.quality;
    const double center=std::clamp((double(width)*height*fps/1000.0)*0.075*std::pow(2.0,(23.0-q)/6.0),450.0,180000.0);
    const double low=((center*0.62+audio)*1000.0/8.0)*seconds*1.018;
    const double high=((center*1.55+audio)*1000.0/8.0)*seconds*1.018;
    return QStringLiteral("%1–%2").arg(formatEstimatedBytes(low),formatEstimatedBytes(high));
}
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), runner_(&database_, this)
{
    setObjectName(QStringLiteral("FluxEncoderMainWindow"));
    setWindowTitle(flux_text("FluxEncoder.FluxEncoderDevelopmentVersion")
                       .arg(QStringLiteral(FLUX_ENCODER_VERSION),
                            QStringLiteral(FLUX_ENCODER_DEVELOPMENT_VERSION)));
    resize(1680, 960);
    setMinimumSize(1180, 720);
    setAcceptDrops(true);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks |
                   QMainWindow::AllowTabbedDocks | QMainWindow::GroupedDragging);
    if (!database_.open()) QMessageBox::critical(this, flux_text("FluxEncoder.DatabaseError"), database_.lastError());
    database_.markRunningJobsInterrupted(); providerCatalog_=new ProviderCatalog(this); providerCatalog_->discover(); buildMenus(); buildUi(); refreshProviderStatus(); runner_.setJobs(&jobs_);
    connect(&runner_, &QueueRunner::jobChanged, this, &MainWindow::handleJobChanged);
    connect(&runner_, &QueueRunner::logMessage, log_, &QPlainTextEdit::appendPlainText);
    connect(&runner_, &QueueRunner::runningChanged, this, [this](bool running) {
        startAction_->setEnabled(!running); stopAction_->setEnabled(running); pauseAction_->setEnabled(running); stopEncodingAction_->setEnabled(running); if(queueStartButton_){queueStartButton_->setEnabled(!running && !jobs_.isEmpty());queueStartButton_->setToolTip(running?flux_text("FluxEncoder.QueueIsRunning"):flux_text("FluxEncoder.StartQueueRunAllReadyItemsIn"));} updateEncodingPanel();
    });
    connect(&runner_, &QueueRunner::pausedChanged, this, [this](bool paused) {
        pauseAction_->setIcon(flux::ui::fluxIcon(paused ? QStringLiteral("player-play") : QStringLiteral("player-pause")));
        pauseAction_->setText(paused ? flux_text("FluxEncoder.ResumeQueue") : flux_text("FluxEncoder.PauseQueue"));
        pauseAction_->setToolTip(paused ? flux_text("FluxEncoder.ResumeThePausedEncode") : flux_text("FluxEncoder.PauseSuspendTheRunningEncodePressAgain"));
        updateEncodingPanel();
    });
    connect(&capabilityWatcher_, &QFutureWatcher<FfmpegCapabilities>::finished, this, &MainWindow::handleCapabilitiesReady);
    previewTimer_.setInterval(900); connect(&previewTimer_, &QTimer::timeout, this, &MainWindow::refreshEncodingPreview);
    connect(&previewProcess_, qOverload<int,QProcess::ExitStatus>(&QProcess::finished), this, &MainWindow::previewFinished);
    previewTimer_.start(); detectCapabilities();
}

bool MainWindow::openExportFromIpc(const QJsonObject &source,
                                   const QJsonObject &options, QString *error)
{
    const QString application = source.value(QStringLiteral("application")).toString();
    const bool fromVision = application == QStringLiteral("flux-vision");
    if (!fromVision && application != QStringLiteral("flux-motion")) {
        if (error) *error = flux_text("FluxEncoder.ThisExportSourceIsNotAFlux");
        return false;
    }

    const QString projectId = source.value(QStringLiteral("project_id")).toString().trimmed();
    const QString projectName = source.value(QStringLiteral("project_name")).toString().trimmed();
    const QString storePath = source.value(QStringLiteral("project_store_path")).toString().trimmed();
    const QString projectScope = source.value(QStringLiteral("project_scope")).toString().trimmed();
    if (projectId.isEmpty() || storePath.isEmpty()) {
        if (error) *error = flux_text("FluxEncoder.TheFluxMotionExportRequestIsMissing");
        return false;
    }

    // The IPC endpoint is intentionally available while the window starts, but
    // FFmpeg probing and preset seeding finish asynchronously. Accept and queue
    // the request so Flux Motion never creates a job with an empty profile.
    if (!initializationComplete_) {
        pendingExportRequests_.append(qMakePair(source, options));
        if (options.value(QStringLiteral("activate_window")).toBool(true)) {
            if (isMinimized()) showNormal();
            show();
            raise();
            activateWindow();
        }
        statusBar()->showMessage(flux_text("FluxEncoder.LoadingEncodingPresets"));
        if (error) error->clear();
        return true;
    }
    if (profiles_.isEmpty()) {
        if (error) *error = flux_text("FluxEncoder.FluxEncoderCouldNotLoadAnyEncoding");
        return false;
    }

    const QString providerId = fromVision ? QStringLiteral("org.fluxvision.renderer")
                                          : QStringLiteral("org.fluxmotion.renderer");
    MotionProjectSource motionSource;
    if (fromVision) {
        /* Its own file for this export, and the request says what is in it. */
        const QFileInfo file(storePath);
        if (!file.isFile() || source.value(QStringLiteral("width")).toInt() <= 0 ||
            source.value(QStringLiteral("height")).toInt() <= 0 ||
            source.value(QStringLiteral("frame_rate")).toDouble() <= 0.0 ||
            source.value(QStringLiteral("duration_ms")).toInteger() <= 0) {
            if (error) *error = flux_text("FluxEncoder.TheFluxVisionProjectCannotBeRead");
            return false;
        }
        if (locateRenderProviderExecutable(providerId).isEmpty()) {
            if (error) *error = flux_text("FluxEncoder.TheFluxVisionRendererIsNotInstalled");
            return false;
        }
        motionSource.storeFile = file.absoluteFilePath();
        motionSource.title = {
            {QStringLiteral("width"), source.value(QStringLiteral("width"))},
            {QStringLiteral("height"), source.value(QStringLiteral("height"))},
            {QStringLiteral("frame_rate"), source.value(QStringLiteral("frame_rate"))},
            {QStringLiteral("duration"),
             double(source.value(QStringLiteral("duration_ms")).toInteger()) / 1000.0}};
    } else if (!findMotionProject(storePath, projectId, &motionSource, error)) {
        return false;
    }

    int row = -1;
    for (int index = 0; index < jobs_.size(); ++index) {
        const QueueJob &candidate = jobs_.at(index);
        if (candidate.sourceType == QStringLiteral("render-provider") &&
            candidate.providerId == providerId &&
            candidate.sourceDescriptor.value(QStringLiteral("compositionId")).toString() == projectId &&
            candidate.sourcePath == motionSource.storeFile && jobIsMutable(candidate)) {
            row = index;
            break;
        }
    }

    if (row < 0 && pendingIpcCompositionIds_.contains(projectId)) {
        if (options.value(QStringLiteral("activate_window")).toBool(true)) {
            if (isMinimized()) showNormal();
            show(); raise(); activateWindow();
        }
        statusBar()->showMessage(flux_text("FluxEncoder.ExportSettingsAreAlreadyOpenFor")
                                     .arg(projectName.isEmpty() ? projectId : projectName), 5000);
        if (error) error->clear();
        return true;
    }

    if (row < 0) {
        QueueJob job;
        job.uuid = createUuid();
        job.sourcePath = motionSource.storeFile;
        job.sourceType = QStringLiteral("render-provider");
        job.providerId = providerId;
        RenderSourceDescriptor descriptor;
        descriptor.providerId = job.providerId;
        descriptor.projectUri = QUrl::fromLocalFile(motionSource.storeFile)
                                    .toString(QUrl::FullyEncoded);
        descriptor.compositionId = projectId;
        descriptor.renderOptions = {
            {QStringLiteral("projectName"), projectName},
            {QStringLiteral("projectScope"), projectScope},
            {QStringLiteral("projectStorePath"), QFileInfo(storePath).absoluteFilePath()},
            {QStringLiteral("externalDataMode"), QStringLiteral("snapshot")},
            {QStringLiteral("alphaMode"), QStringLiteral("straight")}};
        if (fromVision) {
            descriptor.renderOptions.remove(QStringLiteral("projectStorePath"));
            descriptor.renderOptions.insert(QStringLiteral("projectFilePath"), motionSource.storeFile);
            descriptor.renderOptions.insert(QStringLiteral("sourceWidth"), source.value(QStringLiteral("width")));
            descriptor.renderOptions.insert(QStringLiteral("sourceHeight"), source.value(QStringLiteral("height")));
            descriptor.renderOptions.insert(QStringLiteral("sourceFrameRate"), source.value(QStringLiteral("frame_rate")));
            descriptor.renderOptions.insert(QStringLiteral("sourceDurationMs"), source.value(QStringLiteral("duration_ms")));
        }
        job.sourceDescriptor = descriptor.toJson();
        job.profileSnapshot = smartProfileForSource(motionSource.storeFile);
        job.profileSnapshot.width = motionSource.title.value(QStringLiteral("width"))
                                        .toInt(job.profileSnapshot.width);
        job.profileSnapshot.height = motionSource.title.value(QStringLiteral("height"))
                                         .toInt(job.profileSnapshot.height);
        job.profileSnapshot.frameRate = motionSource.title.value(QStringLiteral("frame_rate"))
                                            .toDouble(job.profileSnapshot.frameRate);
        const qint64 rangeStart = source.value(QStringLiteral("range_start_ms")).toInteger(-1);
        const qint64 rangeEnd = source.value(QStringLiteral("range_end_ms")).toInteger(-1);
        if (rangeStart >= 0 && rangeEnd > rangeStart) {
            job.profileSnapshot.trimStartMs = rangeStart;
            job.profileSnapshot.trimEndMs = rangeEnd;
        }
        job.profileUuid = job.profileSnapshot.uuid;
        job.profileRevision = job.profileSnapshot.revision;
        job.durationMs = qRound64(
            motionSource.title.value(QStringLiteral("duration")).toDouble() * 1000.0);

        QString outputRoot = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        if (outputRoot.isEmpty())
            outputRoot = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        const QString baseName = safeOutputBaseName(projectName);
        job.outputPath = QDir(outputRoot).filePath(
            QStringLiteral("%1.%2").arg(baseName, job.profileSnapshot.extension));
        QFileInfo output(job.outputPath);
        int suffix = 2;
        while (QFileInfo::exists(job.outputPath))
            job.outputPath = output.dir().filePath(
                QStringLiteral("%1_%2.%3").arg(output.completeBaseName())
                    .arg(suffix++).arg(output.suffix()));

        // A Flux Motion request is a draft until Export Settings is accepted.
        // Acknowledging IPC first keeps the caller responsive while the modal
        // settings dialog can remain open for as long as the user needs.
        pendingIpcCompositionIds_.insert(projectId);
        if (options.value(QStringLiteral("activate_window")).toBool(true)) {
            if (isMinimized()) showNormal();
            show(); raise(); activateWindow();
        }
        QTimer::singleShot(0, this, [this, job, projectId]() mutable {
            showNewIpcExportSettings(job);
            pendingIpcCompositionIds_.remove(projectId);
        });
        statusBar()->showMessage(flux_text(fromVision ? "FluxEncoder.ConfiguringFromFluxVision" : "FluxEncoder.ConfiguringFromFluxMotion")
                                     .arg(projectName.isEmpty() ? projectId : projectName), 5000);
        if (error) error->clear();
        return true;
    }

    if (options.value(QStringLiteral("activate_window")).toBool(true)) {
        if (isMinimized())
            showNormal();
        show();
        raise();
        activateWindow();
    }
    if (row >= 0 && row < queueTable_->rowCount()) {
        queueTable_->selectRow(row);
        queueSelectionChanged();
        if (options.value(QStringLiteral("open_settings")).toBool(true))
            QTimer::singleShot(0, this, [this, row]() { editJobExportSettings(row); });
    }
    statusBar()->showMessage(flux_text(fromVision ? "FluxEncoder.OpenedFromFluxVision" : "FluxEncoder.OpenedFromFluxMotion").arg(
                                 projectName.isEmpty() ? projectId : projectName), 5000);
    if (error) error->clear();
    return true;
}

void MainWindow::buildMenus()
{
    auto *file = menuBar()->addMenu(flux_text("FluxEncoder.File"));
    file->addAction(flux_text("FluxEncoder.AddSource"), this, &MainWindow::addFiles, QKeySequence::Open);
    addRenderProjectAction_=file->addAction(flux_text("FluxEncoder.AddRenderProject"), this, &MainWindow::addRenderProject);
    file->addSeparator(); file->addAction(flux_text("FluxEncoder.Exit"), this, &QWidget::close, QKeySequence::Quit);
    auto *edit = menuBar()->addMenu(flux_text("FluxEncoder.Edit"));
    edit->addAction(flux_text("FluxEncoder.ExportSettings"), this, &MainWindow::editSelectedProfile, QKeySequence(Qt::CTRL | Qt::Key_E));
    edit->addAction(flux_text("FluxEncoder.Duplicate"), this, &MainWindow::duplicateSelectedJobs, QKeySequence(Qt::CTRL | Qt::Key_D));
    edit->addAction(flux_text("FluxEncoder.Remove"), this, &MainWindow::removeSelectedJobs, QKeySequence::Delete);
    auto *presetMenu = menuBar()->addMenu(flux_text("FluxEncoder.Preset"));
    presetMenu->addAction(flux_text("FluxEncoder.CreateEncodingPreset"), this, &MainWindow::createProfile);
    presetMenu->addAction(flux_text("FluxEncoder.CreatePresetGroup"), this, &MainWindow::createCategory);
    auto *queue = menuBar()->addMenu(flux_text("FluxEncoder.Queue"));
    startAction_ = queue->addAction(flux_text("FluxEncoder.StartQueue"), this, &MainWindow::startQueue, QKeySequence(Qt::Key_Return));
    stopAction_ = queue->addAction(flux_text("FluxEncoder.StopAfterCurrentItem"), &runner_, &QueueRunner::stopAfterCurrent); stopAction_->setEnabled(false);
    pauseAction_ = queue->addAction(flux_text("FluxEncoder.PauseQueue"), this, &MainWindow::togglePauseEncoding); pauseAction_->setEnabled(false);
    stopEncodingAction_ = queue->addAction(flux_text("FluxEncoder.StopEncoding"), this, &MainWindow::confirmStopEncoding); stopEncodingAction_->setEnabled(false);
    queue->addSeparator();
    queue->addAction(flux_text("FluxEncoder.RetrySelectedItems"), this, &MainWindow::retrySelectedJobs);
    queue->addAction(flux_text("FluxEncoder.MoveUp"), this, &MainWindow::moveSelectedJobsUp, QKeySequence(Qt::CTRL | Qt::Key_Up));
    queue->addAction(flux_text("FluxEncoder.MoveDown"), this, &MainWindow::moveSelectedJobsDown, QKeySequence(Qt::CTRL | Qt::Key_Down));
    queue->addAction(flux_text("FluxEncoder.SetOutputFolder"), this, &MainWindow::chooseOutputFolderForSelection);
    windowMenu_ = menuBar()->addMenu(flux_text("FluxEncoder.Window"));
    auto *workspace = windowMenu_->addMenu(flux_text("FluxEncoder.Workspace"));
    workspace->addAction(flux_text("FluxEncoder.SaveWorkspaceAs"), this, &MainWindow::saveWorkspaceAs);
    workspace->addAction(flux_text("FluxEncoder.ResetToDefaultWorkspace"), this, &MainWindow::resetWorkspace);
    windowMenu_->addSeparator();
    lockDocksAction_ = windowMenu_->addAction(flux_text("FluxEncoder.LockDocks"));
    lockDocksAction_->setCheckable(true);
    connect(lockDocksAction_, &QAction::toggled, this, &MainWindow::setLayoutLocked);
    windowMenu_->addSeparator();
    auto *help = menuBar()->addMenu(flux_text("FluxEncoder.Help"));
    help->addAction(flux_text("FluxEncoder.AboutFluxEncoder"), this,
                    [this] { ui::showFluxEncoderAbout(this); });
}

void MainWindow::buildUi()
{
    setDockNestingEnabled(true);
    auto *workspaceCenter = new QWidget(this);
    workspaceCenter->setFixedSize(0,0);
    workspaceCenter->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
    setCentralWidget(workspaceCenter);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);

    auto *toolbar = addToolBar(flux_text("FluxEncoder.Workspace"));
    toolbar->setObjectName(QStringLiteral("FluxEncoderWorkspaceToolbar"));
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setIconSize(QSize(14, 14));
    toolbar->setFixedHeight(34);

    auto *leftSpacer = new QWidget(toolbar);
    leftSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(leftSpacer);
    workspaceCombo_ = new QComboBox(toolbar);
    workspaceCombo_->setObjectName(QStringLiteral("FluxEncoderWorkspaceSelector"));
    workspaceCombo_->setMinimumWidth(190);
    workspaceCombo_->setMaximumWidth(260);
    workspaceCombo_->addItems({flux_text("FluxEncoder.DefaultWorkspace"), flux_text("FluxEncoder.Encoding"), flux_text("FluxEncoder.QueueManagement"), flux_text("FluxEncoder.PresetEditing"), flux_text("FluxEncoder.Compact")});
    workspaceCombo_->setCurrentText(flux_text("FluxEncoder.DefaultWorkspace"));
    connect(workspaceCombo_, &QComboBox::currentTextChanged, this, &MainWindow::applyWorkspace);
    toolbar->addWidget(workspaceCombo_);
    auto *workspaceMenu = new QToolButton(toolbar);
    workspaceMenu->setObjectName(QStringLiteral("FluxEncoderWorkspaceMenuButton"));
    workspaceMenu->setIcon(flux::ui::fluxIcon(QStringLiteral("menu-2")));
    workspaceMenu->setIconSize(QSize(16, 16));
    workspaceMenu->setAutoRaise(true);
    workspaceMenu->setPopupMode(QToolButton::InstantPopup);
    auto *workspacePopup = new QMenu(workspaceMenu);
    workspacePopup->addAction(flux_text("FluxEncoder.SaveWorkspaceAs"), this, &MainWindow::saveWorkspaceAs);
    workspacePopup->addAction(flux_text("FluxEncoder.ResetToDefaultWorkspace"), this, &MainWindow::resetWorkspace);
    workspacePopup->addAction(lockDocksAction_);
    workspaceMenu->setMenu(workspacePopup);
    toolbar->addWidget(workspaceMenu);
    auto *rightSpacer = new QWidget(toolbar);
    rightSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(rightSpacer);

    auto makeDock = [this](const QString &title, const QString &objectName, QWidget *content,
                           Qt::DockWidgetArea area) {
        auto *dock = new QDockWidget(title, this);
        dock->setObjectName(objectName);
        dock->setWidget(content);
        dock->setAllowedAreas(Qt::AllDockWidgetAreas);
        dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                          QDockWidget::DockWidgetFloatable);
        dock->setTitleBarWidget(new FluxEncoderDockTitleBar(title, dock));
        addDockWidget(area, dock);
        dockPanels_.append(dock);
        if (windowMenu_)
            windowMenu_->addAction(dock->toggleViewAction());
        return dock;
    };

    auto *queuePanel = new QWidget(this);
    auto *queueLayout = new QVBoxLayout(queuePanel);
    queueLayout->setContentsMargins(0,0,0,0); queueLayout->setSpacing(0);
    auto *queueActions = new QWidget(queuePanel);
    auto *queueActionsLayout = new QHBoxLayout(queueActions);
    queueActionsLayout->setContentsMargins(6,4,6,4); queueActionsLayout->setSpacing(4);
    const auto iconButton = [queueActions](const QString &icon, const QString &tip) {
        auto *button = new QToolButton(queueActions);
        button->setObjectName(QStringLiteral("QueueToolButton"));
        button->setIcon(flux::ui::fluxIcon(icon));
        button->setIconSize(QSize(16, 16));
        button->setToolTip(tip);
        button->setAutoRaise(true);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };
    auto *queueAdd = iconButton(QStringLiteral("plus"), flux_text("FluxEncoder.AddSource2"));
    auto *queueRemove = iconButton(QStringLiteral("minus"), flux_text("FluxEncoder.RemoveSelected"));
    auto *queueDuplicate = iconButton(QStringLiteral("copy"), flux_text("FluxEncoder.DuplicateSelected"));
    auto *queueRetry = iconButton(QStringLiteral("refresh"), flux_text("FluxEncoder.RetrySelected"));
    queueSelectionSummary_ = new QLabel(flux_text("FluxEncoder.NoItemsSelected"), queueActions);
    queueSelectionSummary_->setObjectName(QStringLiteral("QueueSelectionSummary"));
    queueActionsLayout->addWidget(queueAdd); queueActionsLayout->addWidget(queueRemove);
    queueActionsLayout->addWidget(queueDuplicate); queueActionsLayout->addWidget(queueRetry);
    queueActionsLayout->addStretch(1); queueActionsLayout->addWidget(queueSelectionSummary_);
    queueActionsLayout->addSpacing(8);
    pauseAction_->setIcon(flux::ui::fluxIcon(QStringLiteral("player-pause")));
    pauseAction_->setToolTip(flux_text("FluxEncoder.PauseSuspendTheRunningEncodePressAgain"));
    auto *queuePause = new QToolButton(queueActions);
    queuePause->setObjectName(QStringLiteral("QueueToolButton"));
    queuePause->setDefaultAction(pauseAction_);
    queuePause->setToolButtonStyle(Qt::ToolButtonIconOnly);
    queuePause->setIconSize(QSize(16, 16));
    queuePause->setAutoRaise(true);
    queueActionsLayout->addWidget(queuePause);
    stopEncodingAction_->setIcon(flux::ui::fluxIcon(QStringLiteral("player-stop")));
    stopEncodingAction_->setToolTip(flux_text("FluxEncoder.StopCancelTheCurrentEncodeAndStop"));
    auto *queueStop = new QToolButton(queueActions);
    queueStop->setObjectName(QStringLiteral("QueueToolButton"));
    queueStop->setDefaultAction(stopEncodingAction_);
    queueStop->setToolButtonStyle(Qt::ToolButtonIconOnly);
    queueStop->setIconSize(QSize(16, 16));
    queueStop->setAutoRaise(true);
    queueActionsLayout->addWidget(queueStop);
    // Round primary Start button, as in the queue header of Adobe Media Encoder.
    queueStartButton_ = new QPushButton(queueActions);
    queueStartButton_->setObjectName(QStringLiteral("QueueStartButton"));
    queueStartButton_->setProperty("fluxRole", "primary");
    queueStartButton_->setIcon(flux::ui::fluxIcon(QStringLiteral("player-play"), Qt::white));
    queueStartButton_->setIconSize(QSize(16, 16));
    queueStartButton_->setFixedSize(30, 30);
    queueStartButton_->setCursor(Qt::PointingHandCursor);
    queueStartButton_->setToolTip(flux_text("FluxEncoder.StartQueueRunAllReadyItemsIn"));
    connect(queueStartButton_, &QPushButton::clicked, this, &MainWindow::startQueue);
    queueActionsLayout->addWidget(queueStartButton_);
    queueLayout->addWidget(queueActions);
    connect(queueAdd, &QToolButton::clicked, this, &MainWindow::addFiles);
    connect(queueRemove, &QToolButton::clicked, this, &MainWindow::removeSelectedJobs);
    connect(queueDuplicate, &QToolButton::clicked, this, &MainWindow::duplicateSelectedJobs);
    connect(queueRetry, &QToolButton::clicked, this, &MainWindow::retrySelectedJobs);

    queueTable_ = new QueueDropTable(queuePanel);
    static_cast<QueueDropTable*>(queueTable_)->applyPreset=[this](const QString &uuid,int row,QString *error){ QList<int> rows; if(row>=0){ if(queueTable_->selectionModel() && queueTable_->selectionModel()->isRowSelected(row,QModelIndex())) rows=selectedJobRows(); else rows={row}; } else rows=selectedJobRows(); return applyPresetToRows(uuid,rows,error); };
    queueTable_->setObjectName(QStringLiteral("EncodingQueue"));
    queueTable_->setColumnCount(9);
    queueTable_->setHorizontalHeaderLabels({flux_text("FluxEncoder.Source"),flux_text("FluxEncoder.Format"),flux_text("FluxEncoder.Preset"),flux_text("FluxEncoder.OutputFile"),flux_text("FluxEncoder.Status"),flux_text("FluxEncoder.Progress"),flux_text("FluxEncoder.Remaining"),flux_text("FluxEncoder.Speed"),flux_text("FluxEncoder.EstimatedSize")});
    queueTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    queueTable_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    queueTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    queueTable_->setContextMenuPolicy(Qt::CustomContextMenu);
    queueTable_->setAlternatingRowColors(true); queueTable_->setShowGrid(false);
    queueTable_->setItemDelegateForColumn(5, new QueueProgressDelegate(queueTable_));
    queueTable_->verticalHeader()->setVisible(false);
    queueTable_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    queueTable_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    queueTable_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
    queueTable_->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Stretch);
    queueTable_->horizontalHeader()->setSectionResizeMode(4,QHeaderView::ResizeToContents);
    queueLayout->addWidget(queueTable_);
    queueEmptyState_ = new QLabel(flux_text("FluxEncoder.DropMediaFilesHereOrClickAdd"), queuePanel);
    queueEmptyState_->setAlignment(Qt::AlignCenter); queueEmptyState_->setWordWrap(true);
    queueEmptyState_->setMinimumHeight(72); queueEmptyState_->setObjectName(QStringLiteral("QueueEmptyState"));
    QFont emptyFont = queueEmptyState_->font(); emptyFont.setPointSizeF(emptyFont.pointSizeF() * 1.08);
    queueEmptyState_->setFont(emptyFont); queueLayout->addWidget(queueEmptyState_);
    connect(queueTable_, &QTableWidget::itemSelectionChanged, this, &MainWindow::queueSelectionChanged);
    connect(queueTable_, &QTableWidget::customContextMenuRequested, this, &MainWindow::showQueueContextMenu);
    connect(queueTable_, &QTableWidget::cellDoubleClicked, this, [this](int, int column){
        if (column==2) editSelectedProfile();
        else if (column==3) chooseOutput();
    });
    auto *progressRow = new QWidget(queuePanel);
    auto *progressLayout = new QHBoxLayout(progressRow); progressLayout->setContentsMargins(7,5,7,6);
    progressLayout->addWidget(new QLabel(flux_text("FluxEncoder.Queue2"), progressRow));
    totalProgress_ = new QProgressBar(progressRow); totalProgress_->setTextVisible(true);
    progressLayout->addWidget(totalProgress_,1);
    queueLayout->addWidget(progressRow);
    auto *queueDock = makeDock(flux_text("FluxEncoder.Queue"), QStringLiteral("QueueDock"), queuePanel, Qt::RightDockWidgetArea);

    auto *presetPanel = new QWidget(this);
    auto *presetLayout = new QVBoxLayout(presetPanel); presetLayout->setContentsMargins(0,0,0,0); presetLayout->setSpacing(0);
    // Search + "Apply Preset" row, as at the top of Adobe Media Encoder's Preset Browser.
    auto *presetBar = new QWidget(presetPanel); presetBar->setObjectName(QStringLiteral("PresetBrowserBar"));
    auto *presetBarLayout = new QHBoxLayout(presetBar); presetBarLayout->setContentsMargins(8,6,8,6); presetBarLayout->setSpacing(6);
    auto *search = new QLineEdit(presetBar); search->setObjectName(QStringLiteral("PresetSearch")); search->setPlaceholderText(flux_text("FluxEncoder.SearchPresets")); search->setClearButtonEnabled(true);
    search->addAction(flux::ui::fluxIcon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    auto *applyPreset = new QPushButton(flux_text("FluxEncoder.ApplyPreset"), presetBar); applyPreset->setObjectName(QStringLiteral("ApplyPresetButton"));
    applyPreset->setToolTip(flux_text("FluxEncoder.ApplyTheSelectedPresetToTheSelected"));
    presetBarLayout->addWidget(search,1); presetBarLayout->addWidget(applyPreset); presetLayout->addWidget(presetBar);
    connect(applyPreset, &QPushButton::clicked, this, [this]{ if (auto *i=profileTree_->currentItem()) profileActivated(i,0); });
    profileTree_ = new PresetTreeWidget(presetPanel); profileTree_->setObjectName(QStringLiteral("PresetBrowser")); profileTree_->setHeaderHidden(true); profileTree_->setAlternatingRowColors(true);
    profileTree_->setEditTriggers(QAbstractItemView::NoEditTriggers); profileTree_->setDragEnabled(true); profileTree_->setDragDropMode(QAbstractItemView::DragOnly);
    profileTree_->setContextMenuPolicy(Qt::CustomContextMenu); presetLayout->addWidget(profileTree_);
    capabilityLabel_ = new QLabel(flux_text("FluxEncoder.DetectingFFmpegAndGPUCapabilities"), presetPanel);
    capabilityLabel_->setWordWrap(true); capabilityLabel_->setContentsMargins(6,4,6,6); presetLayout->addWidget(capabilityLabel_);
    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (QTreeWidgetItemIterator it(profileTree_); *it; ++it)
            (*it)->setHidden(!text.isEmpty() && !(*it)->text(0).contains(text, Qt::CaseInsensitive));
    });
    connect(profileTree_, &QTreeWidget::itemDoubleClicked, this, &MainWindow::profileActivated);
    connect(profileTree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        menu.addAction(flux_text("FluxEncoder.ApplyPreset"), this, [this]{ if (auto *i=profileTree_->currentItem()) profileActivated(i,0); });
        menu.addAction(flux_text("FluxEncoder.EditPreset"), this, &MainWindow::editSelectedProfile);
        menu.addAction(flux_text("FluxEncoder.DuplicatePreset"), this, &MainWindow::duplicateSelectedProfile);
        menu.exec(profileTree_->viewport()->mapToGlobal(pos));
    });
    auto *presetDock = makeDock(flux_text("FluxEncoder.PresetBrowser"), QStringLiteral("PresetBrowserDock"), presetPanel, Qt::LeftDockWidgetArea);

    auto *mediaPanel = new QWidget(this);
    auto *mediaLayout = new QVBoxLayout(mediaPanel); mediaLayout->setContentsMargins(0,0,0,0); mediaLayout->setSpacing(0);
    auto *mediaPathRow = new QWidget(mediaPanel);
    auto *mediaPathLayout = new QHBoxLayout(mediaPathRow); mediaPathLayout->setContentsMargins(5,4,5,4); mediaPathLayout->setSpacing(4);
    mediaLocationCombo_ = new QComboBox(mediaPathRow); mediaLocationCombo_->setEditable(true); mediaLocationCombo_->addItem(QDir::homePath());
    auto *browseLocation = new QToolButton(mediaPathRow); browseLocation->setText(QStringLiteral("…")); browseLocation->setToolTip(flux_text("FluxEncoder.BrowseLocation"));
    mediaSearch_ = new QLineEdit(mediaPathRow); mediaSearch_->setPlaceholderText(flux_text("FluxEncoder.SearchMedia")); mediaSearch_->setClearButtonEnabled(true);
    mediaPathLayout->addWidget(mediaLocationCombo_,1); mediaPathLayout->addWidget(browseLocation); mediaPathLayout->addWidget(mediaSearch_,1); mediaLayout->addWidget(mediaPathRow);
    mediaBrowser_ = new QListWidget(mediaPanel); mediaBrowser_->setAlternatingRowColors(true); mediaBrowser_->setIconSize(QSize(20, 20)); mediaBrowser_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    mediaBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    mediaBrowser_->setEditTriggers(QAbstractItemView::NoEditTriggers); mediaLayout->addWidget(mediaBrowser_);
    connect(mediaSearch_, &QLineEdit::textChanged, this, [this](const QString &text){
        for (int i=0;i<mediaBrowser_->count();++i) mediaBrowser_->item(i)->setHidden(!text.isEmpty() && !mediaBrowser_->item(i)->text().contains(text,Qt::CaseInsensitive));
    });
    connect(browseLocation, &QToolButton::clicked, this, &MainWindow::browseMediaLocation);
    connect(mediaBrowser_, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos){
        QStringList files;
        for (QListWidgetItem *item : mediaBrowser_->selectedItems()) { const QString path = item->data(Qt::UserRole).toString(); if (QFileInfo(path).isFile()) files << path; }
        QMenu menu(this);
        QAction *add = menu.addAction(flux::ui::fluxIcon(QStringLiteral("plus")), flux_text("FluxEncoder.AddToQueue"));
        add->setEnabled(!files.isEmpty());
        connect(add, &QAction::triggered, this, [this, files]{ addSources(files); });
        menu.exec(mediaBrowser_->viewport()->mapToGlobal(pos));
    });
    connect(mediaLocationCombo_, &QComboBox::currentTextChanged, this, &MainWindow::refreshMediaBrowser);
    connect(mediaBrowser_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item){
        if (!item) return; const QString path = item->data(Qt::UserRole).toString();
        if (QFileInfo(path).isDir()) { mediaLocationCombo_->setCurrentText(path); refreshMediaBrowser(); }
        else addSources({path});
    });
    refreshMediaBrowser();
    auto *mediaDock = makeDock(flux_text("FluxEncoder.MediaBrowser"), QStringLiteral("MediaBrowserDock"), mediaPanel, Qt::LeftDockWidgetArea);
    // Adobe Media Encoder arrangement: Media Browser above the Preset Browser.
    splitDockWidget(mediaDock, presetDock, Qt::Vertical);

    auto *encodingPanel = new QWidget(this);
    auto *encodingLayout = new QVBoxLayout(encodingPanel); encodingLayout->setContentsMargins(4,4,4,4); encodingLayout->setSpacing(5);
    auto *rendererRow = new QWidget(encodingPanel);
    auto *rendererLayout = new QHBoxLayout(rendererRow); rendererLayout->setContentsMargins(4,0,4,0);
    rendererLayout->addWidget(new QLabel(flux_text("FluxEncoder.Renderer"), rendererRow));
    rendererCombo_ = new QComboBox(rendererRow);
    rendererCombo_->addItem(flux_text("FluxEncoder.AutomaticBestAvailable"), QStringLiteral("auto"));
    rendererCombo_->addItem(flux_text("FluxEncoder.SoftwareEncoding"), QStringLiteral("software"));
    rendererCombo_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    rendererLayout->addWidget(rendererCombo_,1); encodingLayout->addWidget(rendererRow);
    connect(rendererCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, &MainWindow::rendererChanged);
    // Source / Output tabs above the preview, as in Adobe Media Encoder's Encoding panel.
    encodingTabs_ = new QTabBar(encodingPanel); encodingTabs_->setObjectName(QStringLiteral("EncodingPreviewTabs"));
    encodingTabs_->addTab(flux_text("FluxEncoder.Source")); encodingTabs_->addTab(flux_text("FluxEncoder.Output")); encodingTabs_->setExpanding(false); encodingTabs_->setDrawBase(false);
    encodingLayout->addWidget(encodingTabs_);
    encodingStack_ = new QStackedWidget(encodingPanel);
    previewLabel_ = new FluxEncoderZoomablePreview(encodingStack_);
    previewLabel_->setText(flux_text("FluxEncoder.SelectAQueueItemToPreview"));
    previewLabel_->setMinimumSize(360,203);
    previewLabel_->setObjectName(QStringLiteral("EncodingPreview"));
    outputSummary_ = new QLabel(encodingStack_); outputSummary_->setObjectName(QStringLiteral("OutputSummaryPanel"));
    outputSummary_->setTextFormat(Qt::RichText); outputSummary_->setAlignment(Qt::AlignTop | Qt::AlignLeft); outputSummary_->setWordWrap(true); outputSummary_->setMargin(14);
    encodingStack_->addWidget(previewLabel_); encodingStack_->addWidget(outputSummary_);
    encodingLayout->addWidget(encodingStack_,1);
    connect(encodingTabs_, &QTabBar::currentChanged, encodingStack_, &QStackedWidget::setCurrentIndex);
    auto *previewZoomRow = new QWidget(encodingPanel);
    auto *previewZoomLayout = new QHBoxLayout(previewZoomRow); previewZoomLayout->setContentsMargins(8,0,8,0); previewZoomLayout->setSpacing(6);
    previewZoomLayout->addWidget(new QLabel(flux_text("FluxEncoder.Zoom"), previewZoomRow));
    previewZoom_ = new QSlider(Qt::Horizontal, previewZoomRow); previewZoom_->setRange(10,400); previewZoom_->setValue(100); previewZoom_->setEnabled(false);
    auto *previewZoomValue = new QLabel(QStringLiteral("100%"), previewZoomRow); previewZoomValue->setMinimumWidth(42);
    previewFit_ = new QToolButton(previewZoomRow); previewFit_->setText(flux_text("FluxEncoder.Fit")); previewFit_->setCheckable(true); previewFit_->setChecked(true);
    previewFit_->setToolTip(flux_text("FluxEncoder.FitTheVideoFrameInsideThePreview"));
    previewZoomLayout->addWidget(previewZoom_,1); previewZoomLayout->addWidget(previewZoomValue); previewZoomLayout->addWidget(previewFit_);
    encodingLayout->addWidget(previewZoomRow);
    connect(previewZoom_, &QSlider::valueChanged, this, [this, previewZoomValue](int value){ previewZoomValue->setText(QStringLiteral("%1%").arg(value)); previewLabel_->setZoomPercent(value); });
    connect(previewFit_, &QToolButton::toggled, this, [this](bool checked){ previewZoom_->setEnabled(!checked); previewLabel_->setFitToView(checked); });
    encodingTitle_=new QLabel(QStringLiteral("—"),encodingPanel); QFont ef=encodingTitle_->font();ef.setBold(true);encodingTitle_->setFont(ef);
    encodingTitle_->setWordWrap(true);encodingTitle_->setContentsMargins(8,0,8,0);encodingLayout->addWidget(encodingTitle_);
    encodingDetails_=new QLabel(flux_text("FluxEncoder.QueueIsIdle"),encodingPanel);encodingDetails_->setContentsMargins(8,0,8,0);encodingDetails_->setWordWrap(true);encodingLayout->addWidget(encodingDetails_);
    auto *previewScrubRow = new QWidget(encodingPanel);
    auto *previewScrubLayout = new QHBoxLayout(previewScrubRow); previewScrubLayout->setContentsMargins(8,0,8,0); previewScrubLayout->setSpacing(6);
    previewSlider_ = new FluxEncoderRangeSlider(Qt::Horizontal, previewScrubRow); previewSlider_->setRange(0,1000); previewSlider_->setEnabled(false);
    previewTimeLabel_ = new QLabel(QStringLiteral("00:00:00 / 00:00:00"), previewScrubRow); previewTimeLabel_->setMinimumWidth(130);
    previewScrubLayout->addWidget(previewSlider_,1); previewScrubLayout->addWidget(previewTimeLabel_); encodingLayout->addWidget(previewScrubRow);
    connect(previewSlider_, &QSlider::sliderPressed, this, [this]{ previewSliderDragging_ = true; });
    connect(previewSlider_, &QSlider::sliderReleased, this, [this]{ previewSliderDragging_ = false; previewPositionChanged(previewSlider_->value()); });
    connect(previewSlider_, &QSlider::valueChanged, this, &MainWindow::previewPositionChanged);
    encodingProgress_=new QProgressBar(encodingPanel);encodingProgress_->setContentsMargins(8,0,8,0);encodingLayout->addWidget(encodingProgress_);
    auto *encodingDock = makeDock(flux_text("FluxEncoder.Encoding"), QStringLiteral("EncodingDock"), encodingPanel, Qt::RightDockWidgetArea);

    auto *inspector = new QWidget(this);
    auto *rightLayout = new QVBoxLayout(inspector); rightLayout->setContentsMargins(0,0,0,0); rightLayout->setSpacing(4);
    auto *sourceContent=new QWidget(inspector); auto *sourceForm=new QFormLayout(sourceContent);
    sourceValue_=new QLabel(QStringLiteral("—"),sourceContent);sourceValue_->setWordWrap(true); sourceValue_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    profileValue_=new QLabel(QStringLiteral("—"),sourceContent); encoderValue_=new QLabel(QStringLiteral("—"),sourceContent);
    sourceForm->addRow(flux_text("FluxEncoder.Source"),sourceValue_);sourceForm->addRow(flux_text("FluxEncoder.Preset"),profileValue_);sourceForm->addRow(flux_text("FluxEncoder.Encoder"),encoderValue_);
    flux_add_panel_section(rightLayout,sourceContent,flux_text("FluxEncoder.SourceAndPreset"));
    auto *outputContent=new QWidget(inspector);auto *outputLayout=new QVBoxLayout(outputContent);
    outputValue_=new QLineEdit(outputContent);outputValue_->setReadOnly(true);
    auto *choose=new QPushButton(flux_text("FluxEncoder.OutputFile2"),outputContent);outputLayout->addWidget(outputValue_);outputLayout->addWidget(choose);
    connect(choose,&QPushButton::clicked,this,&MainWindow::chooseOutput);flux_add_panel_section(rightLayout,outputContent,flux_text("FluxEncoder.Output"));
    auto *hardwareContent=new QWidget(inspector);auto *hardwareLayout=new QVBoxLayout(hardwareContent);
    fallbackSwitch_=new FluxSwitch(flux_text("FluxEncoder.UseSoftwareEncodingIfHardwareFails"),hardwareContent);fallbackSwitch_->setChecked(true);hardwareLayout->addWidget(fallbackSwitch_);
    connect(fallbackSwitch_,&FluxSwitch::toggled,this,[this](bool checked){
        if (runner_.isRunning()) return;
        for(int row:selectedJobRows()){jobs_[row].profileSnapshot.allowSoftwareFallback=checked;jobs_[row].updatedAt=QDateTime::currentDateTimeUtc();database_.saveJob(jobs_[row]);}
    });
    flux_add_panel_section(rightLayout,hardwareContent,flux_text("FluxEncoder.Renderer2"));rightLayout->addStretch();
    auto *settingsDock = makeDock(flux_text("FluxEncoder.JobSettings"), QStringLiteral("JobSettingsDock"), inspector, Qt::RightDockWidgetArea);
    splitDockWidget(encodingDock, settingsDock, Qt::Vertical);

    auto *watchPanel = new QWidget(this); auto *watchLayout = new QVBoxLayout(watchPanel); watchLayout->setContentsMargins(0,0,0,0);
    auto *watchToolbar = new QWidget(watchPanel); auto *watchToolbarLayout = new QHBoxLayout(watchToolbar); watchToolbarLayout->setContentsMargins(4,4,4,4);
    auto *watchAdd = new QPushButton(flux_text("FluxEncoder.AddFolder"), watchToolbar); auto *watchRemove = new QPushButton(flux_text("FluxEncoder.Remove"), watchToolbar);
    watchToolbarLayout->addWidget(watchAdd); watchToolbarLayout->addWidget(watchRemove); watchToolbarLayout->addStretch(); watchLayout->addWidget(watchToolbar);
    watchFolders_ = new QListWidget(watchPanel); watchFolders_->setEditTriggers(QAbstractItemView::NoEditTriggers); watchLayout->addWidget(watchFolders_);
    connect(watchAdd, &QPushButton::clicked, this, &MainWindow::addWatchFolder);
    connect(watchRemove, &QPushButton::clicked, this, &MainWindow::removeWatchFolder);
    QSettings watchSettings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    for (const QString &folder : watchSettings.value(QStringLiteral("watchFolders")).toStringList()) watchFolders_->addItem(folder);
    watchFolderTimer_.setInterval(3000); connect(&watchFolderTimer_, &QTimer::timeout, this, &MainWindow::scanWatchFolders); watchFolderTimer_.start();
    auto *watchDock = makeDock(flux_text("FluxEncoder.WatchFolders"), QStringLiteral("WatchFoldersDock"), watchPanel, Qt::RightDockWidgetArea);
    // The default workspace keeps Queue/Watch Folders/Log above Encoding. Split first,
    // then tabify, so Encoding stays in its own area below the tab group.
    splitDockWidget(queueDock, encodingDock, Qt::Vertical);
    tabifyDockWidget(queueDock, watchDock); queueDock->raise();

    settingsDock->hide();

    log_ = new QPlainTextEdit(this); log_->setReadOnly(true); log_->setPlaceholderText(flux_text("FluxEncoder.EncodingLog"));
    auto *logDock = makeDock(flux_text("FluxEncoder.Log"), QStringLiteral("LogDock"), log_, Qt::RightDockWidgetArea);
    tabifyDockWidget(watchDock, logDock); queueDock->raise();

    mediaDock_=mediaDock; presetDock_=presetDock; queueDock_=queueDock; encodingDock_=encodingDock;
    resizeDocks({mediaDock, queueDock}, {480, 1200}, Qt::Horizontal);
    resizeDocks({mediaDock, presetDock}, {380, 510}, Qt::Vertical);
    resizeDocks({queueDock, encodingDock}, {485, 405}, Qt::Vertical);
    statusBar()->showMessage(flux_text("FluxEncoder.Initializing"));
    defaultWorkspaceState_ = saveState(4);
    pendingDefaultSizes_ = true;
    restoreLastWorkspace();
}

void MainWindow::detectCapabilities(){capabilityWatcher_.setFuture(QtConcurrent::run([]{
    const bool runtimeProbe = !qEnvironmentVariableIsSet("FLUX_ENCODER_SKIP_RUNTIME_PROBES");
    return FfmpegCapabilityDetector::detect({}, {}, runtimeProbe);
}));}
void MainWindow::handleCapabilitiesReady(){capabilities_=capabilityWatcher_.result();if(capabilities_.ffmpegPath.isEmpty()){capabilityLabel_->setText(flux_text("FluxEncoder.FFmpegWasNotFoundInstallFFmpegOr"));statusBar()->showMessage(flux_text("FluxEncoder.FFmpegUnavailable"));}else{int usable=0;for(auto it=capabilities_.encoderProbes.cbegin();it!=capabilities_.encoderProbes.cend();++it)if(it->runtimeAvailable)++usable;capabilityLabel_->setText(flux_text("FluxEncoder.NAvailableHardwareEncoders").arg(capabilities_.version).arg(usable));statusBar()->showMessage(flux_text("FluxEncoder.Ready"));}
    if(rendererCombo_){
        const QSignalBlocker blocker(rendererCombo_); while(rendererCombo_->count()>2) rendererCombo_->removeItem(2);
        const QList<QPair<QString,QString>> encoders={
            {QStringLiteral("h264_nvenc"),flux_text("FluxEncoder.MercuryStyleGPUAccelerationNVIDIANVENCH")},
            {QStringLiteral("hevc_nvenc"),flux_text("FluxEncoder.MercuryStyleGPUAccelerationNVIDIANVENCHEVC")},
            {QStringLiteral("h264_qsv"),flux_text("FluxEncoder.HardwareEncodingIntelQuickSyncH264")},
            {QStringLiteral("hevc_qsv"),flux_text("FluxEncoder.HardwareEncodingIntelQuickSyncHEVC")},
            {QStringLiteral("h264_amf"),flux_text("FluxEncoder.HardwareEncodingAMDAMFH264")},
            {QStringLiteral("hevc_amf"),flux_text("FluxEncoder.HardwareEncodingAMDAMFHEVC")},
            {QStringLiteral("h264_vaapi"),flux_text("FluxEncoder.HardwareEncodingVAAPIH264")},
            {QStringLiteral("hevc_vaapi"),flux_text("FluxEncoder.HardwareEncodingVAAPIHEVC")}};
        for(const auto &entry:encoders) if(capabilities_.encoderUsable(entry.first)) rendererCombo_->addItem(entry.second,entry.first);
    }
    ProfileCatalog::seedMissing(database_,capabilities_);reloadData();
    repairIncompleteRenderJobs();
    initializationComplete_=true;
    if(!pendingQueuePath_.isEmpty()){
        const QString path=pendingQueuePath_;
        pendingQueuePath_.clear();
        QString error;
        if(!openQueueFile(path,&error))
            QMessageBox::warning(this,flux_text("FluxEncoder.CouldNotOpenFluxEncoderQueue"),error);
    }
    if(!pendingSourcePaths_.isEmpty()){
        const QStringList paths=pendingSourcePaths_;
        pendingSourcePaths_.clear();
        addSources(paths);
    }
    if(!pendingExportRequests_.isEmpty()){
        const auto requests=pendingExportRequests_;
        pendingExportRequests_.clear();
        QStringList errors;
        for(const auto &request:requests){
            QString requestError;
            if(!openExportFromIpc(request.first,request.second,&requestError))
                errors<<requestError;
        }
        if(!errors.isEmpty())
            QMessageBox::warning(this,flux_text("FluxEncoder.CouldNotOpenFluxMotionExport"),
                                 errors.join(QStringLiteral("\n\n")));
    }
}
void MainWindow::reloadData(){categories_=database_.loadCategories();profiles_=database_.loadProfiles();jobs_=database_.loadJobs();runner_.setJobs(&jobs_);rebuildProfileTree();rebuildQueueTable();}

void MainWindow::repairIncompleteRenderJobs()
{
    if(profiles_.isEmpty())return;
    bool changed=false;
    for(auto &job:jobs_){
        if(job.sourceType!=QStringLiteral("render-provider") ||
           (!job.profileUuid.trimmed().isEmpty() &&
            !job.profileSnapshot.extension.trimmed().isEmpty()))continue;
        RenderProfile profile=smartProfileForSource(job.sourcePath);
        if(profile.uuid.isEmpty())continue;
        const RenderProviderSourceFormat format=readRenderProviderSourceFormat(job);
        if(format.width>0)profile.width=format.width;
        if(format.height>0)profile.height=format.height;
        if(format.frameRate>0.0)profile.frameRate=format.frameRate;
        job.profileUuid=profile.uuid;
        job.profileRevision=profile.revision;
        job.profileSnapshot=profile;
        QFileInfo output(job.outputPath);
        if(job.outputPath.trimmed().isEmpty())
            job.outputPath=JobBuilder::defaultOutputPath(job.sourcePath,profile);
        else if(output.suffix().isEmpty())
            job.outputPath=output.dir().filePath(
                QStringLiteral("%1.%2").arg(output.completeBaseName(),profile.extension));
        database_.saveJob(job);
        changed=true;
    }
    if(changed){
        runner_.setJobs(&jobs_);
        rebuildQueueTable();
        statusBar()->showMessage(flux_text("FluxEncoder.RecoveredIncompleteFluxMotionExportItems"),5000);
    }
}

void MainWindow::rebuildProfileTree(){profileTree_->clear();QMap<QString,QTreeWidgetItem*> items;std::function<void(const QString&,QTreeWidgetItem*)> add=[&](const QString &parent,QTreeWidgetItem *pi){for(const auto &c:categories_)if(c.parentUuid==parent){auto *i=pi?new QTreeWidgetItem(pi):new QTreeWidgetItem(profileTree_);i->setText(0,c.name);i->setData(0,Qt::UserRole,c.uuid);i->setData(0,Qt::UserRole+1,QStringLiteral("category"));QFont f=i->font(0);f.setBold(true);i->setFont(0,f);items.insert(c.uuid,i);add(c.uuid,i);}};add({},nullptr);for(const auto &p:profiles_){auto *parent=items.value(p.categoryUuid);if(!parent)continue;auto *i=new QTreeWidgetItem(parent);i->setText(0,QStringLiteral("%1%2").arg(p.enabled?QStringLiteral("  "):QStringLiteral("⚠ "),p.name));i->setData(0,Qt::UserRole,p.uuid);i->setData(0,Qt::UserRole+1,QStringLiteral("profile"));if(!p.enabled){i->setDisabled(true);i->setToolTip(0,p.unavailableReason);}}profileTree_->expandToDepth(1);}
void MainWindow::rebuildQueueTable(){
    queueTable_->setRowCount(jobs_.size());
    for(int r=0;r<jobs_.size();++r) updateQueueRow(r);
    if(queueEmptyState_) queueEmptyState_->setVisible(jobs_.isEmpty());
    queueTable_->setVisible(!jobs_.isEmpty());
    if(queueStartButton_) queueStartButton_->setEnabled(!jobs_.isEmpty() && !runner_.isRunning());
    queueSelectionChanged();
}
void MainWindow::updateQueueRow(int row)
{
    if (row < 0 || row >= jobs_.size()) return;
    auto &job = jobs_[row];
    const bool mutableJob = jobIsMutable(job) && !runner_.isRunning();

    const QStringList values = {QFileInfo(job.sourcePath).fileName(), QString(), QString(), QString(),
                                jobStatusName(job.status), QStringLiteral("%1%").arg(job.progress, 0, 'f', 1),
                                timeText(job.etaSeconds), job.speed, estimatedSizeText(job)};
    for (int column = 0; column < values.size(); ++column) {
        if (column == 1 || column == 2 || column == 3) continue;
        auto *item = queueTable_->item(row, column);
        if (!item) { item = new QTableWidgetItem; queueTable_->setItem(row, column, item); }
        item->setText(column == 5 ? QString() : values[column]);
        if (column == 5) item->setData(Qt::UserRole, job.progress);
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        item->setToolTip(column == 0 ? job.sourcePath : job.errorMessage);
        if (column == 4) {
            const QPalette pal = queueTable_->palette();
            QColor color = pal.color(QPalette::Text);
            if (job.status == JobStatus::Completed) color = QColor(64, 180, 96);
            else if (job.status == JobStatus::Failed) color = QColor(220, 80, 80);
            else if (job.status == JobStatus::Encoding || job.status == JobStatus::Rendering) color = pal.color(QPalette::Highlight);
            else if (job.status == JobStatus::Interrupted || job.status == JobStatus::Cancelled || job.status == JobStatus::Paused) color = QColor(220, 160, 65);
            item->setForeground(color);
            QFont statusFont = item->font(); statusFont.setBold(job.status == JobStatus::Encoding || job.status == JobStatus::Rendering || job.status == JobStatus::Failed); item->setFont(statusFont);
        }
    }

    auto configureSplitLink = [this, row, mutableJob](int column, const QString &label, bool formatMenu) {
        auto *button = qobject_cast<QToolButton *>(queueTable_->cellWidget(row, column));
        if (!button) {
            button = queueSettingsSplitLink(label, queueTable_);
            queueTable_->setCellWidget(row, column, button);
            connect(button, &QToolButton::clicked, this, [this, row]() { editJobExportSettings(row); });
        }
        button->setText(label);
        button->setEnabled(mutableJob);
        button->setToolTip(mutableJob
                               ? flux_text("FluxEncoder.ClickTheLabelToOpenExportSettings")
                               : flux_text("FluxEncoder.ThisSettingCannotBeChangedWhileThe"));

        auto *menu = new QMenu(button);
        if (formatMenu) {
            QMap<QString, QString> formats;
            for (const auto &profile : profiles_) {
                if (!profile.enabled && !profile.allowSoftwareFallback) continue;
                formats.insert(profileFormatKey(profile), profileFormatLabel(profile));
            }
            for (auto it = formats.cbegin(); it != formats.cend(); ++it) {
                QAction *action = menu->addAction(it.value());
                action->setCheckable(true);
                action->setChecked(it.key() == profileFormatKey(jobs_[row].profileSnapshot));
                connect(action, &QAction::triggered, this, [this, row, key = it.key()]() {
                    if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row]) || runner_.isRunning()) return;
                    const RenderProfile *replacement = nullptr;
                    for (const auto &profile : profiles_) {
                        if (profileFormatKey(profile) == key && (profile.enabled || profile.allowSoftwareFallback)) {
                            replacement = &profile;
                            if (profile.enabled) break;
                        }
                    }
                    if (!replacement) return;
                    auto &target = jobs_[row];
                    target.profileUuid = replacement->uuid;
                    target.profileRevision = replacement->revision;
                    target.profileSnapshot = *replacement;
                    { QFileInfo out(target.outputPath); const QString base = out.completeBaseName().isEmpty() ? QFileInfo(target.sourcePath).completeBaseName() : out.completeBaseName(); target.outputPath = out.dir().filePath(base + QStringLiteral(".") + replacement->extension); }
                    target.status = JobStatus::Pending;
                    target.updatedAt = QDateTime::currentDateTimeUtc();
                    database_.saveJob(target);
                    updateQueueRow(row); queueSelectionChanged();
                });
            }
        } else {
            const QString formatKey = profileFormatKey(jobs_[row].profileSnapshot);
            for (const auto &profile : profiles_) {
                if (profileFormatKey(profile) != formatKey) continue;
                QAction *action = menu->addAction(profile.name);
                action->setCheckable(true);
                action->setChecked(profile.uuid == jobs_[row].profileUuid);
                action->setEnabled(profile.enabled || profile.allowSoftwareFallback);
                if (!profile.enabled) action->setToolTip(profile.unavailableReason);
                connect(action, &QAction::triggered, this, [this, row, uuid = profile.uuid]() {
                    if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row]) || runner_.isRunning()) return;
                    auto it = std::find_if(profiles_.cbegin(), profiles_.cend(), [&](const RenderProfile &p) { return p.uuid == uuid; });
                    if (it == profiles_.cend()) return;
                    auto &target = jobs_[row];
                    target.profileUuid = it->uuid;
                    target.profileRevision = it->revision;
                    target.profileSnapshot = *it;
                    { QFileInfo out(target.outputPath); const QString base = out.completeBaseName().isEmpty() ? QFileInfo(target.sourcePath).completeBaseName() : out.completeBaseName(); target.outputPath = out.dir().filePath(base + QStringLiteral(".") + it->extension); }
                    target.status = JobStatus::Pending;
                    target.updatedAt = QDateTime::currentDateTimeUtc();
                    database_.saveJob(target);
                    updateQueueRow(row); queueSelectionChanged();
                });
            }
        }
        button->setMenu(menu);
    };

    configureSplitLink(1, profileFormatLabel(job.profileSnapshot), true);
    configureSplitLink(2, job.profileSnapshot.name, false);

    auto *outputLink = qobject_cast<QPushButton *>(queueTable_->cellWidget(row, 3));
    if (!outputLink) {
        outputLink = queueSettingsLink(QString(), queueTable_);
        queueTable_->setCellWidget(row, 3, outputLink);
        connect(outputLink, &QPushButton::clicked, this, [this, row]() {
            if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row]) || runner_.isRunning()) return;
            auto &target = jobs_[row];
            queueTable_->selectRow(row);
            if(target.status==JobStatus::Completed && QFileInfo::exists(target.outputPath)){
                revealOutputFile(target.outputPath);
                return;
            }
            const QString selected = QFileDialog::getSaveFileName(this, flux_text("FluxEncoder.ChooseOutputFile"), target.outputPath);
            if (selected.isEmpty()) return;
            target.outputPath = selected;
            target.status = JobStatus::Pending;
            target.updatedAt = QDateTime::currentDateTimeUtc();
            database_.saveJob(target);
            updateQueueRow(row); queueSelectionChanged();
        });
    }
    outputLink->setText(QFileInfo(job.outputPath).fileName());
    outputLink->setEnabled(mutableJob);
    outputLink->setToolTip(job.status==JobStatus::Completed
        ? flux_text("FluxEncoder.OpenTheCompletedFileInItsFolder").arg(job.outputPath)
        : job.outputPath);
    updateQueueSelectionStyles();

    int done = 0; double sum = 0;
    for (const auto &candidate : jobs_) { sum += candidate.progress; if (candidate.status == JobStatus::Completed) ++done; }
    totalProgress_->setValue(jobs_.isEmpty() ? 0 : int(sum / jobs_.size()));
    totalProgress_->setFormat(flux_text("FluxEncoder.OfCompleteP").arg(done).arg(jobs_.size()));
    updateEncodingPanel();
}

void MainWindow::addFiles(){addSources(QFileDialog::getOpenFileNames(this,flux_text("FluxEncoder.AddSources"),QString(),flux_text("FluxEncoder.SupportedSourcesFxmtFxmpJson")));}
void MainWindow::openSourceFiles(const QStringList &paths){
    if(paths.isEmpty())return;
    QStringList normalized;
    normalized.reserve(paths.size());
    QString queuePath;
    for(const QString &path:paths){
        const QFileInfo info(path);
        if(info.suffix().compare(QStringLiteral("fxe"),Qt::CaseInsensitive)==0)
            queuePath=info.absoluteFilePath();
        else
            normalized<<info.absoluteFilePath();
    }
    if(!queuePath.isEmpty()){
        if(!initializationComplete_){
            pendingQueuePath_=queuePath;
        }else{
            QString error;
            if(!openQueueFile(queuePath,&error))
                QMessageBox::warning(this,flux_text("FluxEncoder.CouldNotOpenFluxEncoderQueue"),error);
        }
    }
    if(normalized.isEmpty())return;
    if(profiles_.isEmpty()&&!capabilityWatcher_.isFinished()){
        pendingSourcePaths_.append(normalized);
        return;
    }
    addSources(normalized);
}
bool MainWindow::openQueueFile(const QString &path,QString *error){
    if(runner_.isRunning()){
        if(error)*error=flux_text("FluxEncoder.StopTheActiveQueueBeforeOpeningAnother");
        return false;
    }
    QFile file(path);
    constexpr qint64 maximumQueueBytes=64LL*1024*1024;
    if(!file.open(QIODevice::ReadOnly)||file.size()>maximumQueueBytes){
        if(error)*error=flux_text("FluxEncoder.TheQueueFileCouldNotBeRead");
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument document=QJsonDocument::fromJson(file.readAll(),&parseError);
    if(parseError.error!=QJsonParseError::NoError){
        if(error)*error=flux_text("FluxEncoder.TheQueueFileIsNotValidJSON").arg(parseError.errorString());
        return false;
    }
    QJsonArray serializedJobs;
    if(document.isObject()){
        const QJsonObject root=document.object();
        const QString schema=root.value(QStringLiteral("schema")).toString();
        const int schemaVersion=root.value(QStringLiteral("schemaVersion")).toInt(1);
        if((!schema.isEmpty()&&schema!=QStringLiteral("flux-encoder.queue"))||schemaVersion!=1){
            if(error)*error=flux_text("FluxEncoder.ThisIsNotASupportedFluxEncoder");
            return false;
        }
        serializedJobs=root.value(QStringLiteral("jobs")).toArray();
    }else if(document.isArray()){
        serializedJobs=document.array();
    }else{
        if(error)*error=flux_text("FluxEncoder.TheQueueFileDoesNotContainA");
        return false;
    }

    QList<QueueJob> imported;
    QSet<QString> identifiers;
    const QDir queueDirectory=QFileInfo(path).absoluteDir();
    imported.reserve(serializedJobs.size());
    for(const QJsonValue &value:serializedJobs){
        if(!value.isObject()){
            if(error)*error=flux_text("FluxEncoder.TheQueueContainsAnInvalidItem");
            return false;
        }
        QueueJob job=QueueJob::fromJson(value.toObject());
        if(job.sourcePath.isEmpty()||job.outputPath.isEmpty()){
            if(error)*error=flux_text("FluxEncoder.AQueueItemIsMissingItsSource");
            return false;
        }
        if(QDir::isRelativePath(job.sourcePath))job.sourcePath=queueDirectory.absoluteFilePath(job.sourcePath);
        if(QDir::isRelativePath(job.outputPath))job.outputPath=queueDirectory.absoluteFilePath(job.outputPath);
        if(job.uuid.isEmpty()||identifiers.contains(job.uuid))job.uuid=createUuid();
        identifiers.insert(job.uuid);
        if(job.status==JobStatus::Encoding||job.status==JobStatus::Rendering||job.status==JobStatus::Preparing){
            job.status=JobStatus::Pending;
            job.progress=0.0;
            job.currentTimeMs=0;
            job.etaSeconds=-1;
            job.speed.clear();
        }
        imported.push_back(job);
    }

    for(const QueueJob &job:jobs_)database_.deleteJob(job.uuid);
    jobs_=imported;
    for(const QueueJob &job:jobs_)database_.saveJob(job);
    runner_.setJobs(&jobs_);
    rebuildQueueTable();
    if(!jobs_.isEmpty())queueTable_->selectRow(0);
    queueSelectionChanged();
    setWindowFilePath(QFileInfo(path).absoluteFilePath());
    statusBar()->showMessage(flux_text("FluxEncoder.OpenedQueue").arg(QFileInfo(path).fileName()),5000);
    if(error)error->clear();
    return true;
}
void MainWindow::addSources(const QStringList &paths){
    QStringList errors;
    for(const QString &path:paths){
        QFileInfo info(path); if(!info.isFile())continue;
        const QString suffix=info.suffix().toLower();
        if((suffix==QStringLiteral("fxmt")||suffix==QStringLiteral("fxmp")||suffix==QStringLiteral("fxvp"))&&providerCatalog_&&providerCatalog_->providerForPath(path)){
            QString error;if(!addRenderProjectPath(path,&error))errors<<flux_text("FluxEncoder.Text").arg(info.fileName(),error);continue;
        }
        RenderProfile p=smartProfileForSource(path);
        QueueJob j;j.uuid=createUuid();j.sourcePath=info.absoluteFilePath();j.profileUuid=p.uuid;j.profileRevision=p.revision;j.profileSnapshot=p;
        j.outputPath=JobBuilder::defaultOutputPath(path,p);
        QFileInfo outputInfo(j.outputPath); int outputSuffix=2;
        while(QFileInfo::exists(j.outputPath)) j.outputPath=outputInfo.dir().filePath(QStringLiteral("%1_%2.%3").arg(outputInfo.completeBaseName()).arg(outputSuffix++).arg(outputInfo.suffix()));
        j.durationMs=probeDurationMs(capabilities_.ffprobePath,j.sourcePath);database_.saveJob(j);jobs_.push_back(j);
    }
    rebuildQueueTable();
    if(!jobs_.isEmpty()){queueTable_->selectRow(jobs_.size()-1);queueSelectionChanged();}
    if(!errors.isEmpty())QMessageBox::warning(this,flux_text("FluxEncoder.CouldNotAddFluxMotionProject"),errors.join(QStringLiteral("\n\n")));
}
void MainWindow::removeSelectedJobs(){
    QList<int> rows=selectedJobRows(); if(rows.isEmpty()) return;
    int removable=0; for(int row:rows) if(row>=0 && row<jobs_.size() && jobIsMutable(jobs_[row])) ++removable;
    if(removable==0){ statusBar()->showMessage(flux_text("FluxEncoder.ActiveQueueItemsCannotBeRemoved"),3000); return; }
    const auto answer=QMessageBox::question(this,flux_text("FluxEncoder.RemoveQueueItems"),flux_text("FluxEncoder.RemoveSelectedItemSFromTheQueue").arg(removable),QMessageBox::Yes|QMessageBox::No,QMessageBox::No);
    if(answer!=QMessageBox::Yes) return;
    std::sort(rows.begin(),rows.end(),std::greater<int>());
    for(int row:rows){ if(row<0||row>=jobs_.size()||!jobIsMutable(jobs_[row])) continue; database_.deleteJob(jobs_[row].uuid); jobs_.removeAt(row); }
    rebuildQueueTable(); statusBar()->showMessage(flux_text("FluxEncoder.QueueItemsRemoved"),2500);
}
void MainWindow::startQueue(){
    if(capabilities_.ffmpegPath.isEmpty()){QMessageBox::warning(this,flux_text("FluxEncoder.FFmpegUnavailable"),flux_text("FluxEncoder.FFmpegIsRequiredBeforeTheQueueCan"));return;}
    QStringList warnings; int blocked=0;
    for(auto &job:jobs_){
        if(job.status!=JobStatus::Pending && job.status!=JobStatus::Interrupted) continue;
        QStringList local; if(!preflightJob(job,&local)) ++blocked; warnings.append(local); database_.saveJob(job);
    }
    rebuildQueueTable();
    if(blocked>0){
        QMessageBox::warning(this,flux_text("FluxEncoder.QueuePreflight"),
                             flux_text("FluxEncoder.JobSCannotStartFixTheHighlighted")
                                 .arg(blocked).arg(warnings.join(QStringLiteral("\n"))));
        return;
    }
    if(!warnings.isEmpty()){
        const auto result=QMessageBox::warning(this,flux_text("FluxEncoder.QueuePreflight"),
                                               flux_text("FluxEncoder.TheQueueCanRunButFluxEncoder")
                                                   .arg(warnings.join(QStringLiteral("\n"))),
                                               QMessageBox::Yes|QMessageBox::No,QMessageBox::Yes);
        if(result!=QMessageBox::Yes)return;
    }
    statusBar()->showMessage(flux_text("FluxEncoder.QueueStarted"),2500); runner_.start();
}
RenderProfile MainWindow::selectedProfile() const{if(!profileTree_->currentItem())return {};const QString id=profileTree_->currentItem()->data(0,Qt::UserRole).toString();for(const auto &p:profiles_)if(p.uuid==id)return p;return {};}
void MainWindow::profileActivated(QTreeWidgetItem *item,int){if(!item||item->data(0,Qt::UserRole+1).toString()!=QStringLiteral("profile"))return;QString error;if(!applyPresetToRows(item->data(0,Qt::UserRole).toString(),selectedJobRows(),&error)&&!error.isEmpty())QMessageBox::warning(this,flux_text("FluxEncoder.CannotApplyPreset"),error);}
void MainWindow::editJobExportSettings(int row)
{
    if (row < 0 || row >= jobs_.size()) return;
    if (!jobIsMutable(jobs_[row]) || runner_.isRunning()) return;

    queueTable_->selectRow(row);
    auto &job = jobs_[row];
    RenderProfile editable = job.profileSnapshot;
    if (editable.builtIn) {
        editable.uuid.clear();
        editable.builtIn = false;
        editable.name = flux_text("FluxEncoder.Custom").arg(editable.name);
    }

    ProfileEditorDialog dialog(categories_, profiles_, capabilities_, editable,
                               job.durationMs, job.sourcePath, this, &job);
    if (dialog.exec() != QDialog::Accepted) return;

    RenderProfile saved = dialog.profile();
    database_.saveProfile(saved);
    job.profileUuid = saved.uuid;
    job.profileRevision = saved.revision;
    job.profileSnapshot = saved;
    QFileInfo output(job.outputPath);
    job.outputPath = output.dir().filePath(output.completeBaseName() + QStringLiteral(".") + saved.extension);
    job.status = JobStatus::Pending;
    job.updatedAt = QDateTime::currentDateTimeUtc();
    database_.saveJob(job);
    reloadData();
    if (row < queueTable_->rowCount()) queueTable_->selectRow(row);
}

void MainWindow::showNewIpcExportSettings(QueueJob job)
{
    RenderProfile editable=job.profileSnapshot;
    if(editable.builtIn){
        editable.uuid.clear();editable.builtIn=false;
        editable.name=flux_text("FluxEncoder.Custom").arg(editable.name);
    }
    ProfileEditorDialog dialog(categories_,profiles_,capabilities_,editable,
                               job.durationMs,job.sourcePath,this,&job);
    if(dialog.exec()!=QDialog::Accepted){
        statusBar()->showMessage(flux_text("FluxEncoder.FluxMotionExportCancelledNoQueueItem"),5000);
        return;
    }
    RenderProfile saved=dialog.profile();
    database_.saveProfile(saved);
    job.profileUuid=saved.uuid;
    job.profileRevision=saved.revision;
    job.profileSnapshot=saved;
    QFileInfo output(job.outputPath);
    job.outputPath=output.dir().filePath(
        output.completeBaseName()+QStringLiteral(".")+saved.extension);
    job.status=JobStatus::Pending;
    job.updatedAt=QDateTime::currentDateTimeUtc();
    database_.saveJob(job);
    jobs_.push_back(job);
    runner_.setJobs(&jobs_);
    rebuildQueueTable();
    const int row=jobs_.size()-1;
    if(row>=0){queueTable_->selectRow(row);queueSelectionChanged();}
    statusBar()->showMessage(flux_text("FluxEncoder.FluxMotionExportAddedToTheQueue"),5000);
}

void MainWindow::createProfile(){RenderProfile p;p.categoryUuid=categories_.isEmpty()?QString():categories_.last().uuid;ProfileEditorDialog d(categories_,profiles_,capabilities_,p,0,QString(),this);if(d.exec()==QDialog::Accepted){database_.saveProfile(d.profile());reloadData();}}
void MainWindow::editSelectedProfile(){RenderProfile p=selectedProfile();const auto rows=selectedJobRows();if(p.uuid.isEmpty()&&!rows.isEmpty())p=jobs_[rows.first()].profileSnapshot;if(p.uuid.isEmpty())return;if(p.builtIn){p.uuid.clear();p.name+=flux_text("FluxEncoder.Copy");p.builtIn=false;}const qint64 duration=rows.isEmpty()?0:jobs_[rows.first()].durationMs;const QString source=rows.isEmpty()?QString():jobs_[rows.first()].sourcePath;const QueueJob *sourceJob=rows.isEmpty()?nullptr:&jobs_[rows.first()];ProfileEditorDialog d(categories_,profiles_,capabilities_,p,duration,source,this,sourceJob);if(d.exec()==QDialog::Accepted){RenderProfile saved=d.profile();database_.saveProfile(saved);for(int row:rows){jobs_[row].profileUuid=saved.uuid;jobs_[row].profileRevision=saved.revision;jobs_[row].profileSnapshot=saved;database_.saveJob(jobs_[row]);}reloadData();}}
void MainWindow::duplicateSelectedProfile(){RenderProfile p=selectedProfile();if(p.uuid.isEmpty())return;p.uuid.clear();p.name+=flux_text("FluxEncoder.Copy");p.builtIn=false;ProfileEditorDialog d(categories_,profiles_,capabilities_,p,0,QString(),this);if(d.exec()==QDialog::Accepted){database_.saveProfile(d.profile());reloadData();}}
void MainWindow::createCategory(){bool ok=false;QString name=QInputDialog::getText(this,flux_text("FluxEncoder.NewPresetGroup"),flux_text("FluxEncoder.GroupName"),QLineEdit::Normal,QString(),&ok).trimmed();if(!ok||name.isEmpty())return;ProfileCategory c;c.uuid=createUuid();c.name=name;if(auto *i=profileTree_->currentItem();i&&i->data(0,Qt::UserRole+1).toString()==QStringLiteral("category"))c.parentUuid=i->data(0,Qt::UserRole).toString();database_.saveCategory(c);reloadData();}
QList<int> MainWindow::selectedJobRows() const{QSet<int> s;for(auto *i:queueTable_->selectedItems())s.insert(i->row());QList<int> rows=s.values();std::sort(rows.begin(),rows.end());return rows;}
int MainWindow::jobIndexForUuid(const QString &uuid) const{for(int i=0;i<jobs_.size();++i)if(jobs_[i].uuid==uuid)return i;return -1;}
void MainWindow::handleJobChanged(const QString &uuid){int i=jobIndexForUuid(uuid);if(i>=0)updateQueueRow(i);queueSelectionChanged();}
void MainWindow::queueSelectionChanged(){
    updateQueueSelectionStyles();
    auto rows=selectedJobRows();
    if(queueSelectionSummary_) queueSelectionSummary_->setText(rows.isEmpty() ? flux_text("FluxEncoder.NoItemsSelected") : flux_text("FluxEncoder.ItemSSelected").arg(rows.size()));
    if(queueStartButton_) queueStartButton_->setEnabled(!jobs_.isEmpty() && !runner_.isRunning());
    if(rows.isEmpty()){sourceValue_->setText(QStringLiteral("—"));profileValue_->setText(QStringLiteral("—"));encoderValue_->setText(QStringLiteral("—"));outputValue_->clear();fallbackSwitch_->setEnabled(false);return;}
    const auto &j=jobs_[rows.first()];sourceValue_->setText(j.sourcePath);profileValue_->setText(j.profileSnapshot.name);
    encoderValue_->setText(QStringLiteral("%1 (%2)").arg(j.profileSnapshot.videoEncoder,j.profileSnapshot.hardwareBackend));outputValue_->setText(j.outputPath);
    fallbackSwitch_->setEnabled(!runner_.isRunning());QSignalBlocker b(fallbackSwitch_);fallbackSwitch_->setChecked(j.profileSnapshot.allowSoftwareFallback);
    bool active = j.status==JobStatus::Preparing||j.status==JobStatus::Encoding||j.status==JobStatus::Rendering||j.status==JobStatus::Paused;
    if(!active){previewJobUuid_=j.uuid;lastPreviewTimeMs_=-1;encodingTitle_->setText(QFileInfo(j.sourcePath).fileName());encodingDetails_->setText(flux_text("FluxEncoder.SourcePreview").arg(j.profileSnapshot.name));encodingProgress_->setValue(int(j.progress));}
}

void MainWindow::updateQueueSelectionStyles()
{
    if(!queueTable_||!queueTable_->selectionModel())return;
    for(int row=0;row<queueTable_->rowCount();++row){
        const bool selected=queueTable_->selectionModel()->isRowSelected(row,QModelIndex());
        for(int column:{1,2,3}){
            QWidget *widget=queueTable_->cellWidget(row,column);
            if(!widget||widget->property("queueSelected").toBool()==selected)continue;
            widget->setProperty("queueSelected",selected);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
    }
}

void MainWindow::revealOutputFile(const QString &path)
{
    const QFileInfo file(path);
    if(!file.exists()){
        QMessageBox::warning(this,flux_text("FluxEncoder.OutputFileUnavailable"),
                             flux_text("FluxEncoder.TheCompletedOutputFileNoLongerExists").arg(path));
        return;
    }
#if defined(Q_OS_WIN)
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,"),QDir::toNativeSeparators(file.absoluteFilePath())});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
#endif
}
void MainWindow::chooseOutput(){auto rows=selectedJobRows();if(rows.size()!=1)return;auto &j=jobs_[rows.first()];QString p=QFileDialog::getSaveFileName(this,flux_text("FluxEncoder.ChooseOutputFile"),j.outputPath);if(p.isEmpty())return;j.outputPath=p;j.updatedAt=QDateTime::currentDateTimeUtc();database_.saveJob(j);updateQueueRow(rows.first());queueSelectionChanged();}

void MainWindow::updateEncodingPanel(){ updateEncodingPanelImpl(); updateOutputSummary(); }

void MainWindow::updateOutputSummary()
{
    if (!outputSummary_) return;
    const QueueJob *job=nullptr;
    for(const auto &j:jobs_) if(j.status==JobStatus::Preparing||j.status==JobStatus::Encoding||j.status==JobStatus::Rendering||j.status==JobStatus::Paused){job=&j;break;}
    if(!job){ const auto rows=selectedJobRows(); if(!rows.isEmpty()) job=&jobs_[rows.first()]; }
    if(!job){ outputSummary_->setText(QStringLiteral("<span style='color:#92929b'>%1</span>").arg(flux_text("FluxEncoder.SelectAQueueItemToSeeIts"))); return; }
    const auto &p=job->profileSnapshot;
    const auto row=[](const QString &k,const QString &v){ return QStringLiteral("<tr><td style='color:#92929b;padding:3px 18px 3px 0'>%1</td><td style='padding:3px 0'>%2</td></tr>").arg(k.toHtmlEscaped(),v.toHtmlEscaped()); };
    QString html=QStringLiteral("<table>");
    html+=row(flux_text("FluxEncoder.Source"),QFileInfo(job->sourcePath).fileName());
    html+=row(flux_text("FluxEncoder.Preset"),p.name);
    html+=row(flux_text("FluxEncoder.Format"),p.extension.toUpper());
    html+=row(flux_text("FluxEncoder.Video"),p.videoEncoder.isEmpty()?flux_text("FluxEncoder.None"):p.videoEncoder);
    html+=row(flux_text("FluxEncoder.Audio"),p.audioEncoder.isEmpty()?flux_text("FluxEncoder.None"):p.audioEncoder);
    html+=row(flux_text("FluxEncoder.OutputFile3"),job->outputPath);
    html+=row(flux_text("FluxEncoder.EstimatedSize2"),estimatedSizeText(*job));
    html+=QStringLiteral("</table>");
    outputSummary_->setText(html);
}

void MainWindow::updateEncodingPanelImpl(){
    const QueueJob *active=nullptr;
    for(const auto &j:jobs_) if(j.status==JobStatus::Preparing||j.status==JobStatus::Encoding||j.status==JobStatus::Rendering||j.status==JobStatus::Paused){active=&j;break;}
    if(!active){
        auto rows=selectedJobRows();
        if(rows.isEmpty()){encodingTitle_->setText(flux_text("FluxEncoder.NoActiveEncoding"));encodingDetails_->setText(flux_text("FluxEncoder.SelectAQueueItemToPreview"));encodingProgress_->setValue(0);previewLabel_->clearPreview(flux_text("FluxEncoder.SelectAQueueItemToPreview"));previewJobUuid_.clear();lastPreviewTimeMs_=-1;previewSlider_->setEnabled(false);previewTimeLabel_->setText(QStringLiteral("00:00:00 / 00:00:00"));}
        else {const auto &j=jobs_[rows.first()];encodingTitle_->setText(QFileInfo(j.sourcePath).fileName());encodingDetails_->setText(flux_text("FluxEncoder.SourcePreview").arg(j.profileSnapshot.name));encodingProgress_->setValue(int(j.progress));previewSlider_->setEnabled(j.durationMs>0);if(j.durationMs>0){const qint64 inMs=std::clamp<qint64>(j.profileSnapshot.trimStartMs,0,j.durationMs);const qint64 outMs=j.profileSnapshot.trimEndMs>inMs?std::min<qint64>(j.profileSnapshot.trimEndMs,j.durationMs):j.durationMs;previewSlider_->setInOutValues(int(inMs*1000/j.durationMs),int(outMs*1000/j.durationMs));}previewTimeLabel_->setText(QStringLiteral("%1 / %2").arg(timeText(qRound64((previewSlider_->value()/1000.0)*j.durationMs)/1000),timeText(j.durationMs/1000)));if(previewJobUuid_!=j.uuid){previewJobUuid_=j.uuid;lastPreviewTimeMs_=-1;previewSlider_->setValue(100);}}
        return;
    }
    encodingTitle_->setText(QFileInfo(active->sourcePath).fileName());encodingProgress_->setValue(int(active->progress));
    encodingProgress_->setFormat(QStringLiteral("%1% — %2").arg(active->progress,0,'f',1).arg(timeText(active->etaSeconds)));
    encodingDetails_->setText(flux_text("FluxEncoder.FrameTime").arg(active->profileSnapshot.name,active->speed,timeText(active->currentTimeMs/1000)));
    previewSlider_->setEnabled(false);if(active->durationMs>0){const qint64 inMs=std::clamp<qint64>(active->profileSnapshot.trimStartMs,0,active->durationMs);const qint64 outMs=active->profileSnapshot.trimEndMs>inMs?std::min<qint64>(active->profileSnapshot.trimEndMs,active->durationMs):active->durationMs;previewSlider_->setInOutValues(int(inMs*1000/active->durationMs),int(outMs*1000/active->durationMs));}if(active->durationMs>0&&!previewSliderDragging_)previewSlider_->setValue(int(std::clamp(active->currentTimeMs*1000.0/active->durationMs,0.0,1000.0)));previewTimeLabel_->setText(QStringLiteral("%1 / %2").arg(timeText(active->currentTimeMs/1000),timeText(active->durationMs/1000)));if(previewJobUuid_!=active->uuid){previewJobUuid_=active->uuid;lastPreviewTimeMs_=-1;if(active->sourceType==QStringLiteral("render-provider"))previewLabel_->clearPreview(flux_text("FluxEncoder.RenderingFluxMotionPreview"));QTimer::singleShot(0,this,&MainWindow::refreshEncodingPreview);}
}

void MainWindow::refreshEncodingPreview(){
    if(previewJobUuid_.isEmpty())return;
    // A frame is still being produced: remember that a newer position was requested
    // and render it as soon as the current one lands (never drop the latest seek).
    if(previewProcess_.state()!=QProcess::NotRunning){previewPending_=true;return;}
    const QueueJob *job=nullptr;for(const auto &j:jobs_)if(j.uuid==previewJobUuid_){job=&j;break;}if(!job)return;
    const bool active=job->status==JobStatus::Preparing||job->status==JobStatus::Encoding||job->status==JobStatus::Rendering||job->status==JobStatus::Paused;
    qint64 targetMs=active?job->currentTimeMs:(job->durationMs>0?qRound64((previewSlider_->value()/1000.0)*job->durationMs):0);
    if(active&&targetMs<=0&&job->durationMs>0&&job->progress>0.0)
        targetMs=qRound64(job->durationMs*job->progress/100.0);
    if(targetMs<0)targetMs=0;if(qAbs(targetMs-lastPreviewTimeMs_)<500 && previewLabel_->hasPreview())return;
    lastPreviewTimeMs_=targetMs;
    previewProviderRaw_=job->sourceType==QStringLiteral("render-provider");
    if(previewProviderRaw_){
        const auto format=readRenderProviderSourceFormat(*job);
        const QString executable=locateRenderProviderExecutable(job->providerId);
        if(format.width<=0||format.height<=0||format.frameRate<=0.0||executable.isEmpty())return;
        previewRawWidth_=format.width;previewRawHeight_=format.height;
        const qint64 frameDuration=qMax<qint64>(1,qCeil(1000.0/format.frameRate));
        previewProcess_.setProgram(executable);
        previewProcess_.setArguments(renderProviderVideoArguments(
            *job,executable,targetMs,frameDuration,format.frameRate));
    }else{
        if(capabilities_.ffmpegPath.isEmpty())return;
        previewProcess_.setProgram(capabilities_.ffmpegPath);
        QStringList previewArgs{QStringLiteral("-hide_banner"),QStringLiteral("-loglevel"),QStringLiteral("error"),QStringLiteral("-an"),QStringLiteral("-sn"),QStringLiteral("-dn")};
        // While the slider is being dragged only the nearest earlier keyframe is
        // decoded (no frame-accurate roll-forward), which makes scrubbing instant;
        // releasing the slider renders the exact frame.
        if(previewSliderDragging_)previewArgs<<QStringLiteral("-noaccurate_seek")<<QStringLiteral("-skip_frame")<<QStringLiteral("nokey");
        previewArgs<<QStringLiteral("-ss")<<QString::number(targetMs/1000.0,'f',3)<<QStringLiteral("-i")<<job->sourcePath
                   <<QStringLiteral("-frames:v")<<QStringLiteral("1")<<QStringLiteral("-vf")<<QStringLiteral("scale=960:-2:flags=fast_bilinear")
                   <<QStringLiteral("-q:v")<<QStringLiteral("4")<<QStringLiteral("-f")<<QStringLiteral("image2pipe")<<QStringLiteral("-vcodec")<<QStringLiteral("mjpeg")<<QStringLiteral("pipe:1");
        previewProcess_.setArguments(previewArgs);
    }
    previewProcess_.start();
}

void MainWindow::previewFinished(){struct PendingRerun{MainWindow *w;~PendingRerun(){if(w->previewPending_){w->previewPending_=false;w->lastPreviewTimeMs_=-1;QTimer::singleShot(0,w,&MainWindow::refreshEncodingPreview);}}} pendingRerun{this};const QByteArray data=previewProcess_.readAllStandardOutput();QPixmap pix;if(previewProviderRaw_){const qsizetype frameBytes=qsizetype(previewRawWidth_)*previewRawHeight_*4;if(frameBytes>0&&data.size()>=frameBytes){const uchar *last=reinterpret_cast<const uchar*>(data.constData()+data.size()-frameBytes);pix=QPixmap::fromImage(QImage(last,previewRawWidth_,previewRawHeight_,previewRawWidth_*4,QImage::Format_ARGB32_Premultiplied).copy());}}else pix.loadFromData(data);if(!pix.isNull())previewLabel_->setPreviewPixmap(pix);else if(previewProviderRaw_&&!previewLabel_->hasPreview())previewLabel_->clearPreview(flux_text("FluxEncoder.FluxMotionPreviewIsTemporarilyUnavailable"));}
void MainWindow::dragEnterEvent(QDragEnterEvent *e){if(e->mimeData()->hasUrls())e->acceptProposedAction();}
void MainWindow::dropEvent(QDropEvent *e){QStringList files;for(const auto &u:e->mimeData()->urls())if(u.isLocalFile())files<<u.toLocalFile();addSources(files);e->acceptProposedAction();}


bool MainWindow::jobIsMutable(const QueueJob &job) const
{
    return job.status != JobStatus::Preparing && job.status != JobStatus::Rendering &&
           job.status != JobStatus::Encoding && job.status != JobStatus::Multiplexing &&
           job.status != JobStatus::Paused;
}

void MainWindow::persistJobOrder()
{
    const int base = jobs_.size();
    for (int i = 0; i < jobs_.size(); ++i) {
        jobs_[i].priority = base - i;
        jobs_[i].updatedAt = QDateTime::currentDateTimeUtc();
        database_.saveJob(jobs_[i]);
    }
}

void MainWindow::duplicateSelectedJobs()
{
    const auto rows = selectedJobRows();
    if (rows.isEmpty()) return;
    QList<QueueJob> copies;
    for (int row : rows) if (row >= 0 && row < jobs_.size()) copies.append(jobs_.at(row));
    int insertOffset = 0;
    for (int index = 0; index < copies.size(); ++index) {
        QueueJob copy = copies.at(index);
        copy.uuid = createUuid();
        copy.status = JobStatus::Pending; copy.progress = 0.0; copy.currentTimeMs = 0;
        copy.etaSeconds = -1; copy.speed.clear(); copy.errorMessage.clear();
        copy.createdAt = copy.updatedAt = QDateTime::currentDateTimeUtc();
        QFileInfo output(copy.outputPath); int suffix = 1; QString candidate;
        do {
            const QString marker = suffix == 1 ? QStringLiteral("_copy") : QStringLiteral("_copy%1").arg(suffix);
            candidate = output.dir().filePath(QStringLiteral("%1%2.%3").arg(output.completeBaseName(), marker, output.suffix()));
            ++suffix;
        } while (QFileInfo::exists(candidate));
        copy.outputPath = candidate;
        const int destination = std::min(static_cast<int>(jobs_.size()),
                                         rows.at(index) + 1 + insertOffset);
        jobs_.insert(destination, copy); database_.saveJob(copy); ++insertOffset;
    }
    persistJobOrder(); rebuildQueueTable();
}

void MainWindow::retrySelectedJobs()
{
    for (int row : selectedJobRows()) {
        if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row])) continue;
        auto &job = jobs_[row]; job.status = JobStatus::Pending; job.progress = 0.0;
        job.currentTimeMs = 0; job.etaSeconds = -1; job.speed.clear(); job.errorMessage.clear();
        job.updatedAt = QDateTime::currentDateTimeUtc(); database_.saveJob(job); updateQueueRow(row);
    }
}

void MainWindow::moveSelectedJobsUp()
{
    auto rows = selectedJobRows();
    for (int row : rows) if (row > 0 && jobIsMutable(jobs_[row]) && jobIsMutable(jobs_[row-1])) jobs_.swapItemsAt(row,row-1);
    persistJobOrder(); rebuildQueueTable();
    for (int row : rows) queueTable_->selectRow(std::max(0,row-1));
}

void MainWindow::moveSelectedJobsDown()
{
    auto rows = selectedJobRows(); std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int row : rows) if (row >= 0 && row + 1 < jobs_.size() && jobIsMutable(jobs_[row]) && jobIsMutable(jobs_[row+1])) jobs_.swapItemsAt(row,row+1);
    persistJobOrder(); rebuildQueueTable();
    const int lastRow = static_cast<int>(jobs_.size()) - 1;
    for (int row : rows)
        queueTable_->selectRow(std::min(lastRow, row + 1));
}

void MainWindow::chooseOutputFolderForSelection()
{
    const auto rows = selectedJobRows(); if (rows.isEmpty()) return;
    const QString folder = QFileDialog::getExistingDirectory(this,flux_text("FluxEncoder.ChooseOutputFolder")); if (folder.isEmpty()) return;
    for (int row : rows) {
        if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row])) continue;
        auto &job = jobs_[row]; job.outputPath = QDir(folder).filePath(QFileInfo(job.outputPath).fileName());
        job.status = JobStatus::Pending; job.updatedAt = QDateTime::currentDateTimeUtc(); database_.saveJob(job); updateQueueRow(row);
    }
}

void MainWindow::showQueueContextMenu(const QPoint &pos)
{
    QMenu menu(this);
    menu.addAction(flux_text("FluxEncoder.ExportSettings"), this, &MainWindow::editSelectedProfile);
    menu.addAction(flux_text("FluxEncoder.SetOutputFile"), this, &MainWindow::chooseOutput);
    menu.addAction(flux_text("FluxEncoder.SetOutputFolder"), this, &MainWindow::chooseOutputFolderForSelection);
    menu.addSeparator();
    menu.addAction(flux_text("FluxEncoder.Duplicate"), this, &MainWindow::duplicateSelectedJobs);
    menu.addAction(flux_text("FluxEncoder.RetryResetStatus"), this, &MainWindow::retrySelectedJobs);
    menu.addAction(flux_text("FluxEncoder.MoveUp"), this, &MainWindow::moveSelectedJobsUp);
    menu.addAction(flux_text("FluxEncoder.MoveDown"), this, &MainWindow::moveSelectedJobsDown);
    menu.addSeparator(); menu.addAction(flux_text("FluxEncoder.Remove"), this, &MainWindow::removeSelectedJobs);
    menu.exec(queueTable_->viewport()->mapToGlobal(pos));
}

void MainWindow::togglePauseEncoding()
{
    if (runner_.isPaused()) runner_.resumeCurrent(); else runner_.pauseCurrent();
}

void MainWindow::confirmStopEncoding()
{
    if (!runner_.isRunning()) return;
    QMessageBox box(QMessageBox::Warning, flux_text("FluxEncoder.StopEncoding2"), flux_text("FluxEncoder.StopEncodingCompletely"),
                    QMessageBox::NoButton, this);
    box.setInformativeText(flux_text("FluxEncoder.TheCurrentItemWillBeCancelledIts"));
    QPushButton *stop = box.addButton(flux_text("FluxEncoder.StopEncoding2"), QMessageBox::DestructiveRole);
    QPushButton *keep = box.addButton(flux_text("FluxEncoder.KeepEncoding"), QMessageBox::RejectRole);
    box.setDefaultButton(keep);
    box.exec();
    if (box.clickedButton() != stop) return;
    runner_.stopAfterCurrent();
    runner_.cancelCurrent();
}

void MainWindow::previewPositionChanged(int value)
{
    if (previewJobUuid_.isEmpty()) return;
    const QueueJob *job = nullptr; for (const auto &candidate : jobs_) if (candidate.uuid == previewJobUuid_) { job = &candidate; break; }
    if (!job || job->durationMs <= 0) return;
    const bool active = job->status == JobStatus::Preparing || job->status == JobStatus::Rendering || job->status == JobStatus::Encoding;
    if (active && !previewSliderDragging_) return;
    const qint64 target = qRound64((value / 1000.0) * job->durationMs);
    previewTimeLabel_->setText(QStringLiteral("%1 / %2").arg(timeText(target/1000),timeText(job->durationMs/1000)));
    if (!active) { lastPreviewTimeMs_ = -1; QTimer::singleShot(previewSliderDragging_ ? 0 : 30, this, &MainWindow::refreshEncodingPreview); }
}



void MainWindow::browseMediaLocation()
{
    const QString current = mediaLocationCombo_ ? mediaLocationCombo_->currentText() : QDir::homePath();
    const QString folder = QFileDialog::getExistingDirectory(this, flux_text("FluxEncoder.ChooseMediaLocation"), current);
    if (!folder.isEmpty()) mediaLocationCombo_->setCurrentText(folder);
}

void MainWindow::refreshMediaBrowser()
{
    if (!mediaBrowser_ || !mediaLocationCombo_) return;
    const QDir dir(mediaLocationCombo_->currentText());
    mediaBrowser_->clear();
    if (!dir.exists()) return;
    const QFileInfoList entries = dir.entryInfoList(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot,
                                                     QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
    static const QSet<QString> mediaExtensions{QStringLiteral("mp4"),QStringLiteral("mov"),QStringLiteral("mkv"),QStringLiteral("avi"),QStringLiteral("webm"),QStringLiteral("mxf"),QStringLiteral("mp3"),QStringLiteral("wav"),QStringLiteral("flac"),QStringLiteral("aac"),QStringLiteral("m4a"),QStringLiteral("png"),QStringLiteral("jpg"),QStringLiteral("jpeg"),QStringLiteral("tif"),QStringLiteral("tiff")};
    static QFileIconProvider iconProvider;
    QDir parentDir(dir); 
    if (parentDir.cdUp()) {
        auto *up = new QListWidgetItem(iconProvider.icon(QFileIconProvider::Folder), QStringLiteral(".."), mediaBrowser_);
        up->setData(Qt::UserRole, parentDir.absolutePath());
        up->setToolTip(flux_text("FluxEncoder.UpOneLevel"));
    }
    for (const QFileInfo &entry : entries) {
        if (entry.fileName().startsWith(QLatin1Char('.'))) continue;
        if (entry.isFile() && !mediaExtensions.contains(entry.suffix().toLower())) continue;
        auto *item = new QListWidgetItem(iconProvider.icon(entry), entry.fileName(), mediaBrowser_);
        item->setData(Qt::UserRole, entry.absoluteFilePath());
        item->setToolTip(entry.absoluteFilePath());
    }
}

void MainWindow::addWatchFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, flux_text("FluxEncoder.AddWatchFolder"));
    if (folder.isEmpty()) return;
    for (int i=0;i<watchFolders_->count();++i) if (watchFolders_->item(i)->text()==folder) return;
    watchFolders_->addItem(folder);
    QSettings settings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    QStringList folders; for(int i=0;i<watchFolders_->count();++i) folders << watchFolders_->item(i)->text(); settings.setValue(QStringLiteral("watchFolders"),folders);
    scanWatchFolders();
}

void MainWindow::removeWatchFolder()
{
    const auto selected = watchFolders_->selectedItems();
    for (QListWidgetItem *item : selected) delete item;
    QSettings settings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    QStringList folders; for(int i=0;i<watchFolders_->count();++i) folders << watchFolders_->item(i)->text(); settings.setValue(QStringLiteral("watchFolders"),folders);
}

void MainWindow::scanWatchFolders()
{
    if (!watchFolders_) return;
    static const QStringList filters{QStringLiteral("*.mp4"),QStringLiteral("*.mov"),QStringLiteral("*.mkv"),QStringLiteral("*.avi"),QStringLiteral("*.webm"),QStringLiteral("*.mxf"),QStringLiteral("*.mp3"),QStringLiteral("*.wav"),QStringLiteral("*.flac"),QStringLiteral("*.m4a")};
    QStringList discovered;
    for(int i=0;i<watchFolders_->count();++i) {
        QDir dir(watchFolders_->item(i)->text());
        for (const QFileInfo &file : dir.entryInfoList(filters,QDir::Files,QDir::Time)) {
            const QString path=file.absoluteFilePath();
            if (!watchFolderSeen_.contains(path)) { watchFolderSeen_.insert(path); discovered << path; }
        }
    }
    if (!discovered.isEmpty()) addSources(discovered);
}

void MainWindow::rendererChanged(int index)
{
    if (!rendererCombo_ || index < 0 || runner_.isRunning()) return;
    const QString requested = rendererCombo_->itemData(index).toString();
    for (int row : selectedJobRows()) {
        if (row < 0 || row >= jobs_.size() || !jobIsMutable(jobs_[row])) continue;
        RenderProfile replacement;
        if (requested == QStringLiteral("auto")) replacement = smartProfileForSource(jobs_[row].sourcePath);
        else {
            for (const RenderProfile &candidate : profiles_) {
                if (requested == QStringLiteral("software")) {
                    if (candidate.enabled && candidate.hardwareBackend == QStringLiteral("software") && profileFormatKey(candidate)==profileFormatKey(jobs_[row].profileSnapshot)) { replacement=candidate; break; }
                } else if (candidate.enabled && candidate.videoEncoder == requested) { replacement=candidate; break; }
            }
        }
        if (replacement.uuid.isEmpty()) continue;
        jobs_[row].profileUuid=replacement.uuid; jobs_[row].profileRevision=replacement.revision; jobs_[row].profileSnapshot=replacement;
        QFileInfo out(jobs_[row].outputPath); jobs_[row].outputPath=out.dir().filePath(out.completeBaseName()+QStringLiteral(".")+replacement.extension);
        jobs_[row].updatedAt=QDateTime::currentDateTimeUtc(); database_.saveJob(jobs_[row]); updateQueueRow(row);
    }
}

RenderProfile MainWindow::smartProfileForSource(const QString &path) const
{
    const QString suffix=QFileInfo(path).suffix().toLower();
    const QSet<QString> audioSuffixes={QStringLiteral("wav"),QStringLiteral("mp3"),QStringLiteral("aac"),QStringLiteral("m4a"),QStringLiteral("flac"),QStringLiteral("ogg"),QStringLiteral("opus"),QStringLiteral("aiff"),QStringLiteral("aif")};
    if(audioSuffixes.contains(suffix)){
        for(const auto &profile:profiles_) if(profile.enabled && profile.videoEncoder.isEmpty() && profile.audioEncoder.contains(QStringLiteral("aac"),Qt::CaseInsensitive)) return profile;
        for(const auto &profile:profiles_) if(profile.enabled && profile.videoEncoder.isEmpty()) return profile;
    }
    const QStringList preference{QStringLiteral("h264_nvenc"),QStringLiteral("h264_qsv"),QStringLiteral("h264_amf"),QStringLiteral("h264_vaapi"),QStringLiteral("libx264")};
    for(const QString &encoder:preference) for(const auto &profile:profiles_)
        if(profile.enabled && profile.videoEncoder==encoder && (encoder==QStringLiteral("libx264") || capabilities_.encoderUsable(encoder))) return profile;
    for(const auto &profile:profiles_) if(profile.enabled) return profile;
    return profiles_.isEmpty()?RenderProfile():profiles_.first();
}

bool MainWindow::preflightJob(QueueJob &job, QStringList *warnings) const
{
    bool valid=true;
    auto add=[&](const QString &text){if(warnings)warnings->append(QStringLiteral("• %1: %2").arg(QFileInfo(job.sourcePath).fileName(),text));};
    if(!QFileInfo::exists(job.sourcePath)){job.status=JobStatus::Failed;job.errorMessage=flux_text("FluxEncoder.SourceFileDoesNotExist");add(job.errorMessage);valid=false;}
    QFileInfo output(job.outputPath);QDir outDir=output.dir();
    if(!outDir.exists() || !QFileInfo(outDir.absolutePath()).isWritable()){job.status=JobStatus::Failed;job.errorMessage=flux_text("FluxEncoder.OutputFolderIsNotWritable");add(job.errorMessage);valid=false;}
    if(QFileInfo::exists(job.outputPath))add(flux_text("FluxEncoder.OutputAlreadyExistsAndWillBeReplaced"));
    if(!job.profileSnapshot.enabled && !job.profileSnapshot.allowSoftwareFallback){job.status=JobStatus::Failed;job.errorMessage=job.profileSnapshot.unavailableReason;add(job.errorMessage);valid=false;}
    if(job.durationMs<=0)add(flux_text("FluxEncoder.DurationCouldNotBeDetectedETAAnd"));
    if(valid && (job.status==JobStatus::Failed || job.status==JobStatus::Interrupted))job.status=JobStatus::Pending;
    return valid;
}

void MainWindow::saveCurrentWorkspace(const QString &name)
{
    QSettings settings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    settings.setValue(QStringLiteral("workspaces/%1/state").arg(name),saveState(4));
    settings.setValue(QStringLiteral("workspaces/%1/geometry").arg(name),saveGeometry());
    settings.setValue(QStringLiteral("workspace/last"),name); currentWorkspace_=name;
}

void MainWindow::applyWorkspace(const QString &name)
{
    if(workspaceCombo_ && workspaceCombo_->currentText()!=name){ const QSignalBlocker blocker(workspaceCombo_); workspaceCombo_->setCurrentText(name); }
    QSettings settings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    const QByteArray state=settings.value(QStringLiteral("workspaces/%1/state").arg(name)).toByteArray();
    const QByteArray geometry=settings.value(QStringLiteral("workspaces/%1/geometry").arg(name)).toByteArray();
    if(!geometry.isEmpty())restoreGeometry(geometry);if(!state.isEmpty())restoreState(state,4);currentWorkspace_=name;
    settings.setValue(QStringLiteral("workspace/last"),name);
}

void MainWindow::restoreLastWorkspace()
{
    constexpr int kWorkspaceLayoutRevision = 5;
    QSettings settings(QStringLiteral("Flux"),QStringLiteral("FluxEncoder"));
    if(settings.value(QStringLiteral("workspace/layoutRevision")).toInt()!=kWorkspaceLayoutRevision){
        settings.setValue(QStringLiteral("workspace/layoutRevision"),kWorkspaceLayoutRevision);
        freshDefaultLayout_=true;
        // A layout revision bump must not forget the user's window size/position.
        const QByteArray savedGeometry=settings.value(QStringLiteral("workspaces/Default Workspace/geometry")).toByteArray();
        if(!savedGeometry.isEmpty()) restoreGeometry(savedGeometry);
        if(!defaultWorkspaceState_.isEmpty())restoreState(defaultWorkspaceState_,4);
        if(workspaceCombo_){const QSignalBlocker blocker(workspaceCombo_);workspaceCombo_->setCurrentText(flux_text("FluxEncoder.DefaultWorkspace"));}
        saveCurrentWorkspace(QStringLiteral("Default Workspace"));
        return;
    }
    const QString last=settings.value(QStringLiteral("workspace/last"),QStringLiteral("Default Workspace")).toString();
    if(settings.contains(QStringLiteral("workspaces/%1/state").arg(last)))applyWorkspace(last);else { freshDefaultLayout_=true; resetWorkspace(); }
}

void MainWindow::saveWorkspaceAs()
{
    bool ok=false;const QString name=QInputDialog::getText(this,flux_text("FluxEncoder.SaveWorkspace"),flux_text("FluxEncoder.WorkspaceName"),QLineEdit::Normal,currentWorkspace_,&ok).trimmed();if(ok&&!name.isEmpty())saveCurrentWorkspace(name);
}

void MainWindow::applyDefaultDockSizes()
{
    // Adobe Media Encoder proportions: browsers ~30% of the width, Queue above Encoding.
    if(!mediaDock_||!queueDock_||!presetDock_||!encodingDock_) return;
    const int w=std::max(width(),800), h=std::max(height(),600);
    resizeDocks({mediaDock_,queueDock_},{int(w*0.30),int(w*0.70)},Qt::Horizontal);
    resizeDocks({mediaDock_,presetDock_},{int(h*0.36),int(h*0.64)},Qt::Vertical);
    resizeDocks({queueDock_,encodingDock_},{int(h*0.46),int(h*0.54)},Qt::Vertical);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if(!pendingDefaultSizes_) return;
    pendingDefaultSizes_=false;
    // Sizes can only be applied once the window has its real size; capture the
    // result as the default so Reset Workspace keeps the same proportions.
    QTimer::singleShot(0,this,[this]{
        if(!freshDefaultLayout_||currentWorkspace_!=QStringLiteral("Default Workspace")) return;
        freshDefaultLayout_=false;
        applyDefaultDockSizes();
        defaultWorkspaceState_=saveState(4);
        saveCurrentWorkspace(QStringLiteral("Default Workspace"));
    });
}

void MainWindow::resetWorkspace()
{
    for(auto *dock:dockPanels_)dock->setFloating(false);
    if(!defaultWorkspaceState_.isEmpty())restoreState(defaultWorkspaceState_,4);
    if(isVisible()) applyDefaultDockSizes();
    if(workspaceCombo_){const QSignalBlocker blocker(workspaceCombo_);workspaceCombo_->setCurrentText(flux_text("FluxEncoder.DefaultWorkspace"));}
    saveCurrentWorkspace(QStringLiteral("Default Workspace"));
}

void MainWindow::setLayoutLocked(bool locked)
{
    layoutLocked_=locked;
    if(lockDocksAction_ && lockDocksAction_->isChecked()!=locked){const QSignalBlocker blocker(lockDocksAction_);lockDocksAction_->setChecked(locked);}
    for(auto *dock:dockPanels_)dock->setFeatures(locked?QDockWidget::NoDockWidgetFeatures:(QDockWidget::DockWidgetClosable|QDockWidget::DockWidgetMovable|QDockWidget::DockWidgetFloatable));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    saveCurrentWorkspace(currentWorkspace_);QMainWindow::closeEvent(event);
}



bool MainWindow::applyPresetToRows(const QString &profileUuid, const QList<int> &requestedRows, QString *error)
{
    const auto it=std::find_if(profiles_.cbegin(),profiles_.cend(),[&](const RenderProfile &p){return p.uuid==profileUuid;});
    if(it==profiles_.cend()){if(error)*error=flux_text("FluxEncoder.TheDroppedPresetNoLongerExists");return false;}
    const RenderProfile preset=*it;
    if(!preset.enabled && !preset.allowSoftwareFallback){if(error)*error=preset.unavailableReason.isEmpty()?flux_text("FluxEncoder.ThisHardwarePresetIsUnavailableOnThis"):preset.unavailableReason;return false;}
    QList<int> rows=requestedRows;
    rows.erase(std::remove_if(rows.begin(),rows.end(),[&](int row){return row<0||row>=jobs_.size();}),rows.end());
    if(rows.isEmpty()){if(error)*error=flux_text("FluxEncoder.SelectAQueueItemOrDropThe");return false;}
    int applied=0;
    for(int row:rows){auto &job=jobs_[row];if(!jobIsMutable(job))continue;QFileInfo output(job.outputPath);job.profileUuid=preset.uuid;job.profileRevision=preset.revision;job.profileSnapshot=preset;job.outputPath=output.dir().filePath(output.completeBaseName()+QStringLiteral(".")+preset.extension);job.status=JobStatus::Pending;job.progress=0.0;job.errorMessage.clear();job.updatedAt=QDateTime::currentDateTimeUtc();database_.saveJob(job);updateQueueRow(row);++applied;}
    if(applied==0){if(error)*error=flux_text("FluxEncoder.ActiveQueueItemsCannotBeChanged");return false;}
    statusBar()->showMessage(flux_text("FluxEncoder.AppliedToQueueItemS").arg(preset.name).arg(applied),3000);queueSelectionChanged();return true;
}

void MainWindow::refreshProviderStatus()
{
    if(!providerCatalog_||!addRenderProjectAction_)return;
    const bool available=providerCatalog_->hasUsableProvider();
    addRenderProjectAction_->setEnabled(available);
    addRenderProjectAction_->setToolTip(available?flux_text("FluxEncoder.AddAProjectHandledByAnInstalled"):flux_text("FluxEncoder.InstallAFluxEncoderRenderProviderTo"));
}

void MainWindow::addRenderProject()
{
    if(!providerCatalog_||!providerCatalog_->hasUsableProvider()){QMessageBox::information(this,flux_text("FluxEncoder.NoRenderProvider"),flux_text("FluxEncoder.NoFluxEncoderRenderProviderIsInstalled"));return;}
    const auto providers=providerCatalog_->providers();QStringList filters;for(const auto &p:providers)if(p.usable)filters+=p.projectExtensions;
    const QString filter=filters.isEmpty()?flux_text("FluxEncoder.RenderProjects"):flux_text("FluxEncoder.RenderProjects2").arg(filters.join(QLatin1Char(' ')));
    const QString path=QFileDialog::getOpenFileName(this,flux_text("FluxEncoder.AddRenderProject2"),QString(),filter);if(path.isEmpty())return;
    QString error;if(!addRenderProjectPath(path,&error)){QMessageBox::warning(this,flux_text("FluxEncoder.CouldNotAddRenderProject"),error);return;}runner_.setJobs(&jobs_);rebuildQueueTable();queueTable_->selectRow(jobs_.size()-1);queueSelectionChanged();
}

bool MainWindow::addRenderProjectPath(const QString &path, QString *error)
{
    if(!providerCatalog_){if(error)*error=flux_text("FluxEncoder.RenderProviderCatalogIsUnavailable");return false;}
    const auto *provider=providerCatalog_->providerForPath(path);
    if(!provider){if(error)*error=flux_text("FluxEncoder.NoInstalledProviderAcceptsThisProjectType");return false;}
    const auto inspection=inspectRenderProviderProject(provider->id,path,error);
    if(!inspection.valid)return false;
    QueueJob job;job.uuid=createUuid();job.sourcePath=QFileInfo(path).absoluteFilePath();job.sourceType=QStringLiteral("render-provider");job.providerId=provider->id;
    RenderSourceDescriptor descriptor=RenderSourceDescriptor::forProject(provider->id,job.sourcePath);descriptor.compositionId=inspection.compositionId;descriptor.renderOptions={
        {QStringLiteral("projectFilePath"),job.sourcePath},
        {QStringLiteral("projectName"),inspection.name},
        {QStringLiteral("sourceWidth"),inspection.format.width},
        {QStringLiteral("sourceHeight"),inspection.format.height},
        {QStringLiteral("sourceFrameRate"),inspection.format.frameRate},
        {QStringLiteral("sourceDurationMs"),inspection.format.durationMs},
        {QStringLiteral("hasAudio"),inspection.hasAudio},
        {QStringLiteral("externalDataMode"),QStringLiteral("snapshot")},
        {QStringLiteral("alphaMode"),QStringLiteral("straight")}};
    job.sourceDescriptor=descriptor.toJson();job.profileSnapshot=smartProfileForSource(path);job.profileSnapshot.width=inspection.format.width;job.profileSnapshot.height=inspection.format.height;job.profileSnapshot.frameRate=inspection.format.frameRate;job.profileUuid=job.profileSnapshot.uuid;job.profileRevision=job.profileSnapshot.revision;job.durationMs=inspection.format.durationMs;job.outputPath=JobBuilder::defaultOutputPath(path,job.profileSnapshot);
    QFileInfo outputInfo(job.outputPath);int suffix=2;while(QFileInfo::exists(job.outputPath))job.outputPath=outputInfo.dir().filePath(QStringLiteral("%1_%2.%3").arg(outputInfo.completeBaseName()).arg(suffix++).arg(outputInfo.suffix()));
    database_.saveJob(job);jobs_.push_back(job);runner_.setJobs(&jobs_);if(error)error->clear();return true;
}
} // namespace flux
