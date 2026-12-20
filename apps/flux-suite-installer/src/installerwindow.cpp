#include "installerwindow.h"
#include "flux-theme-tokens.h"
#include "flux-locale.h"
#include "update-security.h"
#include "flux-brand-card.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QStyle>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QDateTime>

#include <algorithm>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#endif

namespace {
class BrandMark final : public QWidget {
public:
    explicit BrandMark(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(34, 34);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QSvgRenderer renderer(QStringLiteral(":/flux/icons/flux-suite.svg"));
        renderer.render(&painter, QRectF(rect()));
    }
};

class ProductGlyph final : public QWidget {
public:
    ProductGlyph(QString icon, QString glyph, QColor accent, QWidget *parent = nullptr)
        : QWidget(parent), m_icon(std::move(icon)), m_glyph(std::move(glyph)),
          m_accent(std::move(accent))
    {
        setFixedSize(72, 72);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QSvgRenderer renderer(m_icon);
        if (renderer.isValid()) {
            renderer.render(&painter, QRectF(4, 4, 64, 64));
            return;
        }
        QPainterPath glow;
        glow.addRoundedRect(QRectF(4, 4, 64, 64), 17, 17);
        QLinearGradient gradient(4, 4, 68, 68);
        gradient.setColorAt(0, m_accent.lighter(125));
        gradient.setColorAt(1, m_accent.darker(115));
        painter.fillPath(glow, gradient);
        painter.setPen(QPen(QColor(255, 255, 255, 38), 1));
        painter.drawPath(glow);
        painter.setPen(Qt::white);
        painter.setFont(QFont(flux_text("FluxSetup.SegoeUI"), 17, QFont::Bold));
        painter.drawText(rect(), Qt::AlignCenter, m_glyph);
    }

private:
    QString m_icon;
    QString m_glyph;
    QColor m_accent;
};

class UninstallDialog final : public QDialog {
public:
    explicit UninstallDialog(const Product &product, QWidget *parent = nullptr)
        : QDialog(parent)
    {
        setObjectName(QStringLiteral("uninstallDialog"));
        setWindowTitle(flux_text("FluxSetup.Uninstall").arg(product.name));
        setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
        setModal(true);
        setFixedWidth(500);

        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(28, 26, 28, 24);
        layout->setSpacing(12);
        auto *eyebrow = new QLabel(flux_text("FluxSetup.REMOVEAPPLICATION"), this);
        eyebrow->setObjectName(QStringLiteral("dialogEyebrow"));
        layout->addWidget(eyebrow);
        auto *title = new QLabel(flux_text("FluxSetup.Uninstall2").arg(product.name), this);
        title->setObjectName(QStringLiteral("dialogTitle"));
        layout->addWidget(title);
        auto *message = new QLabel(
            flux_text("FluxSetup.TheInstalledApplicationFilesFileAssociationsAnd"), this);
        message->setObjectName(QStringLiteral("dialogMessage"));
        message->setWordWrap(true);
        layout->addWidget(message);

        layout->addSpacing(6);

        auto *buttons = new QDialogButtonBox(this);
        auto *uninstall = buttons->addButton(flux_text("FluxSetup.Uninstall3"), QDialogButtonBox::AcceptRole);
        uninstall->setObjectName(QStringLiteral("dialogDanger"));
        uninstall->setDefault(true);
        auto *cancel = buttons->addButton(flux_text("FluxSetup.Cancel"), QDialogButtonBox::RejectRole);
        cancel->setObjectName(QStringLiteral("dialogCancel"));
        layout->addWidget(buttons);

        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(uninstall, &QPushButton::clicked, this, &QDialog::accept);

        setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
            QDialog#uninstallDialog { background: @l_panel; border: 1px solid @l_border_dialog; border-radius: 14px; }
            #dialogEyebrow { color: @l_accent_text; font-size: 10px; font-weight: 800; letter-spacing: 1.5px; }
            #dialogTitle { color: @l_text; font-size: 22px; font-weight: 700; }
            #dialogMessage { color: @l_secondary; font-size: 12px; }
            #dialogCancel, #dialogPrimary, #dialogDanger { min-height: 34px; border-radius: 8px; padding: 0 14px; font-weight: 700; }
            #dialogCancel { color: @l_soft; background: transparent; border: 1px solid @l_border_dialog; }
            #dialogCancel:hover { background: @l_hover; color: white; }
            #dialogPrimary { color: @l_base; background: @l_text; border: 0; }
            #dialogPrimary:hover { background: white; }
            #dialogDanger { color: @l_danger_soft; background: @l_danger_bg; border: 1px solid @l_danger_border; }
            #dialogDanger:hover { background: @l_danger_bg_hover; }
        )CSS")));
    }

};

QString humanSize(qint64 bytes)
{
    if (bytes <= 0) {
        return flux_text("FluxSetup.PackageSizeUnavailable");
    }
    return QStringLiteral("%1 MB").arg(QString::number(bytes / 1024.0 / 1024.0, 'f', 1));
}

QString appDataEnvironment(const char *name, QStandardPaths::StandardLocation fallback)
{
    const QString value = qEnvironmentVariable(name);
    return value.isEmpty() ? QStandardPaths::writableLocation(fallback) : value;
}

QString powerShellQuote(QString value)
{
    value.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + value + QLatin1Char('\'');
}
}

InstallerWindow::InstallerWindow(const QString &manifestSource, QWidget *parent)
    : QMainWindow(parent), m_manifestSource(manifestSource), m_engine(this), m_selfUpdater(this)
{
    setWindowTitle(flux_text("FluxSetup.FluxSuite"));
#if defined(Q_OS_WIN)
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
#else
    // Native decorations provide reliable compositor-managed moving and
    // resizing on both X11 and Wayland. Frameless hit testing is implemented
    // through WM_NCHITTEST on Windows only and cannot be reused on Linux.
    setWindowFlags(Qt::Window | Qt::WindowTitleHint |
                   Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
#endif
    resize(1120, 730);
    setMinimumSize(920, 640);

    QSettings settings;
#if defined(Q_OS_WIN)
    const QString defaultRoot = QDir(appDataEnvironment("LOCALAPPDATA", QStandardPaths::AppLocalDataLocation))
                                    .filePath(flux_text("FluxSetup.FluxSuite"));
#else
    const QString defaultRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                                    .filePath(QStringLiteral("flux-suite"));
#endif
    m_applicationInstallRoot = settings.value(QStringLiteral("installation/root"), defaultRoot).toString();
    m_systemWideInstall = settings.value(QStringLiteral("installation/systemWide"), false).toBool();
#if !defined(Q_OS_WIN)
    m_systemWideInstall = false;
#endif
    const QSize savedSize = settings.value(QStringLiteral("window/size")).toSize();
    if (savedSize.isValid())
        resize(savedSize.expandedTo(minimumSize()));

    buildUi();
    loadManifest(manifestSource);
    if (manifestSource.isEmpty()) {
        QTimer::singleShot(100, this, &InstallerWindow::checkRemoteUpdates);
    }

    connect(&m_engine, &InstallEngine::stageChanged, this,
            [this](const QString &id, const QString &, const QString &detail) {
                setCardStage(id, detail);
            });
    connect(&m_engine, &InstallEngine::overallProgress, this,
            [this](const QString &id, int permille) { setCardProgress(id, permille); });
    connect(&m_engine, &InstallEngine::logLine, this,
            [this](const QString &id, const QString &line) { appendLog(id, line); });
    connect(&m_engine, &InstallEngine::finished, this,
            [this](const QString &id, bool success, const QString &message) {
                completeProduct(id, success, message);
            });
    connect(&m_selfUpdater, &SelfUpdater::progressChanged, this,
            [this](qint64 received, qint64 total) {
                setGlobalMessage(total > 0
                    ? flux_text("FluxSetup.DownloadingInstallerUpdate").arg((received * 100) / total)
                    : flux_text("FluxSetup.DownloadingInstallerUpdate2"));
            });
    connect(&m_selfUpdater, &SelfUpdater::finished, this,
            [this](bool success, const QString &path, const QString &sha256, const QString &message) {
                if (m_selfUpdate) m_selfUpdate->setEnabled(true);
                setGlobalMessage(message, !success);
                if (!success) return;
                QString error;
                if (!m_selfUpdater.applyDownloaded(path, sha256, &error)) {
                    setGlobalMessage(error, true);
                    return;
                }
                setGlobalMessage(flux_text("FluxSetup.OpeningTheVerifiedFluxSuiteSetupUpdate"));
                close();
            });
}

void InstallerWindow::buildUi()
{
    QWidget *surface = new QWidget(this);
    surface->setObjectName(QStringLiteral("surface"));
    setCentralWidget(surface);

    auto *root = new QVBoxLayout(surface);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *titleBar = new QWidget(surface);
    titleBar->setObjectName(QStringLiteral("titleBar"));
    titleBar->setFixedHeight(64);
    auto *titleLayout = new QHBoxLayout(titleBar);
    titleLayout->setContentsMargins(24, 0, 14, 0);
    titleLayout->setSpacing(12);
    titleLayout->addWidget(new BrandMark(titleBar));
    auto *brand = new QLabel(flux_text("FluxSetup.FluxSuite"), titleBar);
    brand->setObjectName(QStringLiteral("brand"));
    titleLayout->addWidget(brand);
    auto *channel = new QLabel(QStringLiteral("DESKTOP"), titleBar);
    channel->setObjectName(QStringLiteral("channelPill"));
    titleLayout->addWidget(channel);
    titleLayout->addStretch();

    auto *settingsButton = new QPushButton(QStringLiteral("⚙"), titleBar);
    settingsButton->setObjectName(QStringLiteral("windowButton"));
    settingsButton->setToolTip(flux_text("FluxSetup.InstallationLocationTooltip"));
    connect(settingsButton, &QPushButton::clicked, this, &InstallerWindow::chooseInstallLocation);
    titleLayout->addWidget(settingsButton);
    auto *aboutButton = new QPushButton(QStringLiteral("?"), titleBar);
    aboutButton->setObjectName(QStringLiteral("windowButton"));
    aboutButton->setToolTip(flux_text("FluxSetup.AboutFluxSuiteTooltip"));
    connect(aboutButton, &QPushButton::clicked, this, &InstallerWindow::showAbout);
    titleLayout->addWidget(aboutButton);
    auto *minimizeButton = new QPushButton(QStringLiteral("−"), titleBar);
    minimizeButton->setObjectName(QStringLiteral("windowButton"));
    connect(minimizeButton, &QPushButton::clicked, this, &QWidget::showMinimized);
    titleLayout->addWidget(minimizeButton);
    auto *closeButton = new QPushButton(QStringLiteral("×"), titleBar);
    closeButton->setObjectName(QStringLiteral("closeButton"));
    connect(closeButton, &QPushButton::clicked, this, &QWidget::close);
    titleLayout->addWidget(closeButton);
#if !defined(Q_OS_WIN)
    // The Linux window manager supplies these controls in its native frame.
    minimizeButton->hide();
    closeButton->hide();
#endif
    root->addWidget(titleBar);

    auto *scroll = new QScrollArea(surface);
    scroll->setObjectName(QStringLiteral("scroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("page"));
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(46, 32, 46, 32);
    pageLayout->setSpacing(22);

    auto *hero = new QFrame(page);
    hero->setObjectName(QStringLiteral("hero"));
    hero->setMinimumHeight(194);
    auto *heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(34, 26, 24, 26);
    auto *heroText = new QVBoxLayout;
    heroText->setSpacing(7);
    auto *eyebrow = new QLabel(flux_text("FluxSetup.YOURCREATIVEWORKSPACE"), hero);
    eyebrow->setObjectName(QStringLiteral("eyebrow"));
    heroText->addWidget(eyebrow);
    auto *headline = new QLabel(flux_text("FluxSetup.CreateEncodeGoLive"), hero);
    headline->setObjectName(QStringLiteral("headline"));
    heroText->addWidget(headline);
    auto *subhead = new QLabel(flux_text("FluxSetup.InstallAndKeepEveryFluxAppUp"), hero);
    subhead->setObjectName(QStringLiteral("subhead"));
    subhead->setWordWrap(true);
    heroText->addWidget(subhead);
    heroText->addStretch();
    auto *heroActions = new QHBoxLayout;
    heroActions->setSpacing(12);
    m_installAll = new QPushButton(flux_text("FluxSetup.InstallAll"), hero);
    m_installAll->setObjectName(QStringLiteral("primaryButton"));
    connect(m_installAll, &QPushButton::clicked, this, [this] {
        bool hasUpdates = false;
        for (const Product &product : m_manifest.products)
            hasUpdates = hasUpdates || stateFor(product) == ProductState::UpdateAvailable;
        m_updateAllOperation = hasUpdates;
        m_succeededProducts.clear();
        m_failedProducts.clear();
        m_requestedRelease.clear();
        for (const Product &product : m_manifest.products) {
            const ProductState state = stateFor(product);
            const bool requested = hasUpdates
                ? state == ProductState::UpdateAvailable
                : state == ProductState::NotInstalled;
            if (requested && !m_queue.contains(product.id)) {
                m_queue.append(product.id);
            }
        }
        for (const Product &product : m_manifest.products)
            refreshCard(product);
        startNextQueuedProduct();
    });
    heroActions->addWidget(m_installAll);
    m_suiteVersion = new QLabel(flux_text("FluxSetup.FluxSuite"), hero);
    m_suiteVersion->setObjectName(QStringLiteral("heroVersion"));
    heroActions->addWidget(m_suiteVersion);
    heroActions->addStretch();
    heroText->addLayout(heroActions);
    heroLayout->addLayout(heroText, 1);
    pageLayout->addWidget(hero);

    auto *sectionHeader = new QHBoxLayout;
    auto *appsTitle = new QLabel(flux_text("FluxSetup.Apps"), page);
    appsTitle->setObjectName(QStringLiteral("sectionTitle"));
    sectionHeader->addWidget(appsTitle);
    m_updateSummary = new QLabel(page);
    m_updateSummary->setObjectName(QStringLiteral("updateSummary"));
    sectionHeader->addWidget(m_updateSummary);
    sectionHeader->addStretch();
    m_selfUpdate = new QPushButton(flux_text("FluxSetup.UpdateFluxSuiteInstaller"), page);
    m_selfUpdate->setObjectName(QStringLiteral("secondaryButton"));
    m_selfUpdate->hide();
    connect(m_selfUpdate, &QPushButton::clicked, this, &InstallerWindow::beginSelfUpdate);
    sectionHeader->addWidget(m_selfUpdate);
    m_refreshUpdates = new QPushButton(flux_text("FluxSetup.CheckForUpdates"), page);
    m_refreshUpdates->setObjectName(QStringLiteral("textButton"));
    connect(m_refreshUpdates, &QPushButton::clicked, this, &InstallerWindow::checkRemoteUpdates);
    sectionHeader->addWidget(m_refreshUpdates);
    pageLayout->addLayout(sectionHeader);

    m_productLayout = new QVBoxLayout;
    m_productLayout->setSpacing(14);
    pageLayout->addLayout(m_productLayout);
    pageLayout->addStretch();
    scroll->setWidget(page);
    root->addWidget(scroll, 1);

    auto *statusBar = new QWidget(surface);
    statusBar->setObjectName(QStringLiteral("statusBar"));
    statusBar->setFixedHeight(42);
    auto *statusLayout = new QHBoxLayout(statusBar);
    statusLayout->setContentsMargins(22, 0, 22, 0);
    auto *onlineDot = new QLabel(QStringLiteral("●"), statusBar);
    onlineDot->setObjectName(QStringLiteral("onlineDot"));
    statusLayout->addWidget(onlineDot);
    m_globalStatus = new QLabel(flux_text("FluxSetup.Ready"), statusBar);
    m_globalStatus->setObjectName(QStringLiteral("globalStatus"));
    statusLayout->addWidget(m_globalStatus);
    statusLayout->addStretch();
    auto *build = new QLabel(flux_text("FluxSetup.Installer").arg(QCoreApplication::applicationVersion()), statusBar);
    build->setObjectName(QStringLiteral("buildLabel"));
    statusLayout->addWidget(build);
    root->addWidget(statusBar);

    setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
        * { color: @l_text; }
        #surface { background: @l_base; border: 1px solid @l_border_mid; border-radius: 13px; }
        #titleBar { background: @l_chrome; border-bottom: 1px solid @l_border; border-top-left-radius: 13px; border-top-right-radius: 13px; }
        #brand { font-size: 15px; font-weight: 700; letter-spacing: .3px; }
        #channelPill { color: @l_muted; background: @l_raised; border-radius: 8px; padding: 3px 8px; font-size: 9px; font-weight: 700; }
        #windowButton, #closeButton { border: 0; background: transparent; border-radius: 8px; min-width: 34px; min-height: 34px; font-size: 17px; color: @l_secondary; }
        #windowButton:hover { background: @l_hover; color: white; }
        #closeButton:hover { background: @l_danger; color: white; }
        #scroll, #page { background: @l_base; }
        QScrollBar:vertical { background: transparent; width: 9px; margin: 3px; }
        QScrollBar::handle:vertical { background: @l_border_strong; border-radius: 3px; min-height: 40px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        #hero { background: @l_hero; border: 1px solid @l_hover_strong; border-radius: 17px; }
        #eyebrow { color: @l_accent_text; font-size: 10px; font-weight: 800; letter-spacing: 1.8px; }
        #headline { font-size: 31px; font-weight: 700; }
        #subhead { color: @l_muted; font-size: 13px; }
        #primaryButton { background: @l_accent; border: 0; border-radius: 9px; padding: 9px 19px; font-weight: 700; }
        #primaryButton:hover { background: @l_accent_hover; }
        #primaryButton:disabled { background: @l_hover_strong; color: @l_disabled; }
        #heroVersion { color: @l_dim; padding-left: 4px; }
        #sectionTitle { font-size: 22px; font-weight: 700; }
        #updateSummary { color: @l_subtle; background: @l_card; border-radius: 9px; padding: 4px 10px; }
        #textButton { border: 0; color: @l_muted; background: transparent; padding: 7px 10px; }
        #textButton:hover { color: white; }
        #secondaryButton { background: @l_accent_fill; border: 1px solid @l_accent_border; border-radius: 8px; padding: 7px 12px; color: @l_accent_soft; font-weight: 700; }
        #secondaryButton:hover { background: @l_accent_selected; }
        #productCard { background: @l_panel; border: 1px solid @l_hover; border-radius: 14px; }
        #productCard:hover { border-color: @l_border_dialog; background: @l_hero; }
        #productName { font-size: 17px; font-weight: 700; }
        #tagline { color: @l_secondary; font-size: 12px; }
        #description { color: @l_dim; font-size: 11px; }
        #productVersion { color: @l_disabled; font-size: 10px; }
        #changelogLink { color: @l_accent_text; background: transparent; border: 0; padding: 0; font-size: 10px; text-decoration: underline; }
        #changelogLink:hover { color: @l_accent_soft; }
        QPushButton#stateReady, QPushButton#stateUpdate, QPushButton#stateQueued, QPushButton#stateFailed, QPushButton#stateMissing {
            background: transparent; border: 0; padding: 2px 0; text-align: right; }
        QPushButton[logLink="true"] { text-decoration: underline; }
        QPushButton[logLink="true"]:hover { color: white; }
        #cardProgressText { color: @l_muted; font-size: 11px; }
        #stateReady { color: @l_success_text; font-size: 11px; font-weight: 600; }
        #stateUpdate { color: @l_accent_soft; font-size: 11px; font-weight: 600; }
        #stateQueued { color: @l_warning; font-size: 11px; font-weight: 600; }
        #stateFailed { color: @l_danger_text; font-size: 11px; font-weight: 600; }
        #stateMissing { color: @l_dim; font-size: 11px; font-weight: 600; }
        #actionButton { background: @l_text; color: @l_chrome; border: 0; border-radius: 9px; padding: 8px 17px; min-width: 76px; font-weight: 700; }
        #actionButton:hover { background: white; }
        #actionButton:disabled { background: @l_border_strong; color: @l_dim; }
        #moreButton { background: transparent; border: 1px solid @l_border_button; border-radius: 9px; min-width: 34px; min-height: 32px; font-size: 18px; }
        #moreButton:hover { background: @l_hover; }
        #cardProgress { background: @l_hover; border: 0; border-radius: 3px; min-height: 6px; max-height: 6px; }
        #cardProgress::chunk { background: @l_accent; border-radius: 3px; }
        #statusBar { background: @l_chrome; border-top: 1px solid @l_raised; border-bottom-left-radius: 13px; border-bottom-right-radius: 13px; }
        #onlineDot { color: @l_success; font-size: 10px; }
        #globalStatus { color: @l_subtle; font-size: 10px; }
        #buildLabel { color: @l_faint; font-size: 10px; }
        QMenu { background: @l_card; border: 1px solid @l_border_button; border-radius: 8px; padding: 6px; }
        QMenu::item { padding: 7px 25px 7px 12px; border-radius: 5px; }
        QMenu::item:selected { background: @l_accent; }
        QMessageBox { background: @l_panel; }
        QMessageBox QLabel { color: @l_text; min-width: 320px; }
        QMessageBox QPushButton { background: @l_hover; color: @l_text; border: 1px solid @l_border_dialog; border-radius: 8px; min-width: 82px; min-height: 32px; padding: 0 10px; }
        QMessageBox QPushButton:hover { background: @l_border_button; }
    )CSS")));
}

void InstallerWindow::showAbout()
{
    flux::brand::CardSpec spec;
    spec.product = flux_text("FluxSetup.FluxSuite");
    spec.tagline = flux_text("FluxSetup.InstallUpdateAndManageFluxApps");
    spec.version = QCoreApplication::applicationVersion();
    spec.copyright = QStringLiteral("© 2026 OMNIATV. All rights reserved.");
    spec.aboutTitle = flux_text("FluxSetup.AboutTitle");
    spec.iconPath = QStringLiteral(":/flux/icons/flux-suite.svg");
    spec.accent = QColor(0xff, 0x6b, 0x5f);
    flux::brand::showAbout(this, spec, windowIcon());
}

bool InstallerWindow::saveUninstallDialogScreenshot(const QString &destination)
{
    if (m_manifest.products.isEmpty()) return false;
    UninstallDialog dialog(m_manifest.products.constFirst(), this);
    dialog.show();
    QApplication::processEvents();
    QDir().mkpath(QFileInfo(destination).absolutePath());
    const bool saved = dialog.grab().save(destination, "PNG");
    dialog.close();
    return saved;
}

void InstallerWindow::loadManifest(const QString &source)
{
    QString error;
    QString resolved = source;
    if (resolved.isEmpty()) {
        const QString external = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("manifest.json"));
        resolved = QFileInfo(external).isFile() ? external : QStringLiteral(":/flux/manifest.json");
    }
    Manifest manifest = Manifest::load(resolved, &error);
    const bool remoteRequest = QUrl(resolved).scheme() == QStringLiteral("https");
    if (!manifest.isValid() && remoteRequest && m_manifest.isValid()) {
        setGlobalMessage(flux_text("FluxSetup.SecureUpdateFeedUnavailableKeepingTheVerified")
                             .arg(error), true);
        return;
    }
    if (!manifest.isValid() && resolved != QStringLiteral(":/flux/manifest.json")) {
        manifest = Manifest::load(QStringLiteral(":/flux/manifest.json"), &error);
        setGlobalMessage(flux_text("FluxSetup.UpdateFeedUnavailableUsingBundledCatalog"), true);
    }
    if (!manifest.isValid()) {
        setGlobalMessage(error, true);
        return;
    }
    if (manifest.trustedRemote) {
        QSettings settings;
        const QDateTime lastTrusted = QDateTime::fromString(
            settings.value(QStringLiteral("updates/latestPublishedAt")).toString(), Qt::ISODate);
        if (lastTrusted.isValid() && manifest.publishedAt < lastTrusted) {
            setGlobalMessage(flux_text("FluxSetup.TheUpdateCatalogWasRejectedBecauseIt"), true);
            return;
        }
        settings.setValue(QStringLiteral("updates/latestPublishedAt"),
                          manifest.publishedAt.toUTC().toString(Qt::ISODate));
    }
    m_manifest = std::move(manifest);
    m_suiteVersion->setText(flux_text("FluxSetup.Channel").arg(m_manifest.channel, m_manifest.suiteVersion));
    const QString currentInstallerVersion = QCoreApplication::applicationVersion();
    const QString currentApplicationHash =
        m_manifest.installer.applicationSha256.size() == 64
            ? m_manifest.installer.applicationSha256
            : m_manifest.installer.sha256;
    const bool sameVersionRebuild = m_manifest.installer.version.trimmed()
            == currentInstallerVersion.trimmed()
        && !UpdateSecurity::verifyFileSha256(QCoreApplication::applicationFilePath(),
                                             currentApplicationHash, nullptr);
    const bool selfUpdateAvailable = m_manifest.trustedRemote && m_manifest.installer.isValid()
        && (SelfUpdater::isNewerVersion(m_manifest.installer.version, currentInstallerVersion)
            || sameVersionRebuild);
    m_installerUpdateAvailable = selfUpdateAvailable;
    populateProducts();
    m_selfUpdate->setVisible(selfUpdateAvailable);
    if (selfUpdateAvailable && m_notifiedInstallerVersion != m_manifest.installer.version) {
        m_notifiedInstallerVersion = m_manifest.installer.version;
        QTimer::singleShot(0, this, [this] {
            if (confirmInstallerUpdate(m_manifest.installer.version))
                beginSelfUpdate();
        });
    }
    setGlobalMessage(m_manifest.trustedRemote
        ? flux_text("FluxSetup.SignedCatalogVerified").arg(m_manifest.suiteVersion)
        : flux_text("FluxSetup.OfflineCatalogReady").arg(m_manifest.suiteVersion));
}

void InstallerWindow::checkRemoteUpdates()
{
    if (m_refreshUpdates)
        m_refreshUpdates->setEnabled(false);
    setGlobalMessage(flux_text("FluxSetup.CheckingTheSignedUpdateCatalog"));
    loadManifest(m_manifestSource.isEmpty() ? UpdateSecurity::defaultFeedUrl() : m_manifestSource);
    if (m_refreshUpdates)
        m_refreshUpdates->setEnabled(true);
}

void InstallerWindow::populateProducts()
{
    while (QLayoutItem *item = m_productLayout->takeAt(0)) {
        if (item->widget()) {
            item->widget()->deleteLater();
        }
        delete item;
    }
    m_cards.clear();
    for (const Product &product : m_manifest.products) {
        m_productLayout->addWidget(createProductCard(product));
    }
    updateHeroStatus();
}

void InstallerWindow::updateHeroStatus()
{
    int updates = 0;
    int missing = 0;
    for (const Product &product : m_manifest.products) {
        const ProductState state = stateFor(product);
        if (state == ProductState::UpdateAvailable || state == ProductState::Failed) ++updates;
        else if (state == ProductState::NotInstalled) ++missing;
    }
    const int actionable = updates + missing;
    if (!m_working.isEmpty()) {
        m_updateSummary->setText(flux_text("FluxSetup.InstallingNApps").arg(m_working.size()));
        m_installAll->setText(flux_text("FluxSetup.InstallingStatus"));
        m_installAll->setEnabled(false);
        return;
    }
    if (m_installerUpdateAvailable) {
        m_updateSummary->setText(actionable == 0
            ? flux_text("FluxSetup.InstallerUpdateAvailable")
            : flux_text("FluxSetup.InstallerAppUpdateS").arg(actionable));
    } else {
        m_updateSummary->setText(actionable == 0
            ? flux_text("FluxSetup.AllAppsAreCurrent")
            : QStringLiteral("%1 available").arg(actionable));
    }
    m_installAll->setText(actionable == 0 ? flux_text("FluxSetup.EverythingIsUpToDate")
        : updates > 0 ? flux_text("FluxSetup.UpdateAll") : flux_text("FluxSetup.InstallAll2"));
    m_installAll->setEnabled(actionable > 0 && !isBusy());
}

QWidget *InstallerWindow::createProductCard(const Product &product)
{
    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("productCard"));
    card->setMinimumHeight(124);
    auto *outer = new QVBoxLayout(card);
    outer->setContentsMargins(18, 14, 18, 11);
    outer->setSpacing(9);
    auto *row = new QHBoxLayout;
    row->setSpacing(17);
    row->addWidget(new ProductGlyph(product.icon, product.glyph, product.accent, card));

    auto *copy = new QVBoxLayout;
    copy->setSpacing(2);
    auto *name = new QLabel(product.name, card);
    name->setObjectName(QStringLiteral("productName"));
    copy->addWidget(name);
    auto *tagline = new QLabel(product.tagline, card);
    tagline->setObjectName(QStringLiteral("tagline"));
    copy->addWidget(tagline);
    auto *description = new QLabel(product.description, card);
    description->setObjectName(QStringLiteral("description"));
    description->setWordWrap(true);
    copy->addWidget(description);
    auto *versionRow = new QHBoxLayout;
    versionRow->setSpacing(8);
    auto *version = new QLabel(card);
    version->setObjectName(QStringLiteral("productVersion"));
    versionRow->addWidget(version);
    auto *changelog = new QPushButton(flux_text("FluxSetup.LatestChangelog"), card);
    changelog->setObjectName(QStringLiteral("changelogLink"));
    changelog->setFlat(true);
    versionRow->addWidget(changelog);
    versionRow->addStretch();
    copy->addLayout(versionRow);
    row->addLayout(copy, 1);

    auto *stateColumn = new QVBoxLayout;
    stateColumn->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto *status = new QPushButton(card);
    status->setFlat(true);
    status->setFocusPolicy(Qt::NoFocus);
    status->setProperty("logLink", false);
    stateColumn->addWidget(status, 0, Qt::AlignRight);
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto *action = new QPushButton(card);
    action->setObjectName(QStringLiteral("actionButton"));
    buttons->addWidget(action);
    auto *more = new QPushButton(QStringLiteral("···"), card);
    more->setObjectName(QStringLiteral("moreButton"));
    buttons->addWidget(more);
    stateColumn->addLayout(buttons);
    row->addLayout(stateColumn);
    outer->addLayout(row);

    auto *progressText = new QLabel(card);
    progressText->setObjectName(QStringLiteral("cardProgressText"));
    progressText->hide();
    outer->addWidget(progressText);
    auto *progress = new QProgressBar(card);
    progress->setObjectName(QStringLiteral("cardProgress"));
    progress->setTextVisible(false);
    progress->setRange(0, 1000);
    progress->hide();
    outer->addWidget(progress);

    CardWidgets widgets;
    widgets.card = card;
    widgets.status = status;
    widgets.version = version;
    widgets.progressText = progressText;
    widgets.progress = progress;
    widgets.action = action;
    widgets.changelog = changelog;
    widgets.more = more;
    m_cards.insert(product.id, widgets);

    connect(action, &QPushButton::clicked, this, [this, id = product.id] {
        const Product *selected = findProduct(id);
        if (!selected) {
            return;
        }
        const ProductState state = stateFor(*selected);
        if (state == ProductState::Installed || state == ProductState::Succeeded) {
            launchProduct(*selected);
        } else {
            // Retry repeats a failed older release; anything else installs the latest.
            if (state != ProductState::Failed) m_requestedRelease.remove(id);
            startProduct(id);
        }
    });
    connect(status, &QPushButton::clicked, this, [this, id = product.id] {
        if (const Product *selected = findProduct(id)) showInstallLog(*selected);
    });
    connect(more, &QPushButton::clicked, this, [this, id = product.id, more] {
        if (const Product *selected = findProduct(id)) {
            showProductMenu(*selected, more);
        }
    });
    connect(changelog, &QPushButton::clicked, this, [this, id = product.id] {
        if (const Product *selected = findProduct(id)) showChangelog(*selected);
    });
    refreshCard(product);
    return card;
}

QString InstallerWindow::installPathFor(const Product &product) const
{
    if (product.kind == QStringLiteral("streamdeck-plugin")) {
        // Stream Deck reads the plugins of the signed-in user only.
        const QString roaming = appDataEnvironment("APPDATA", QStandardPaths::AppDataLocation);
        return QDir(roaming).filePath(QStringLiteral("Elgato/StreamDeck/Plugins/") + product.installFolder);
    }
    if (product.kind == QStringLiteral("obs-plugin")) {
#if defined(Q_OS_WIN)
        // This is the current OBS-recommended Windows plugin location. Unlike
        // the old roaming-profile location, OBS scans this directory directly.
        const QString common = appDataEnvironment("ProgramData", QStandardPaths::GenericDataLocation);
        return QDir(common).filePath(QStringLiteral("obs-studio/plugins/") + product.installFolder);
#else
        const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        return QDir(config).filePath(QStringLiteral("obs-studio/plugins/") + product.installFolder);
#endif
    }
    if (m_systemWideInstall) {
#if defined(Q_OS_WIN)
        const QString programFiles = qEnvironmentVariable("ProgramFiles");
        return QDir(programFiles).filePath(QStringLiteral("Flux Suite/") + product.installFolder);
#else
        return QDir(QStringLiteral("/opt/flux-suite")).filePath(product.installFolder);
#endif
    }
    return QDir(m_applicationInstallRoot).filePath(product.installFolder);
}

QStringList InstallerWindow::installCandidatesFor(const Product &product) const
{
    QStringList raw{installPathFor(product)};
    if (product.kind == QStringLiteral("streamdeck-plugin")) {
        return raw;
    } else if (product.kind == QStringLiteral("obs-plugin")) {
        for (const auto &root : {
                 appDataEnvironment("ProgramData", QStandardPaths::GenericDataLocation),
                 appDataEnvironment("APPDATA", QStandardPaths::AppDataLocation)}) {
            const QDir plugins(QDir(root).filePath(QStringLiteral("obs-studio/plugins")));
            raw << plugins.filePath(product.installFolder)
                << plugins.filePath(QStringLiteral("broadcast-graphics-live"));
        }
    } else {
        const QString programFiles = qEnvironmentVariable("ProgramFiles");
        const QString localAppData = appDataEnvironment(
            "LOCALAPPDATA", QStandardPaths::AppLocalDataLocation);
        if (!programFiles.isEmpty())
            raw << QDir(programFiles).filePath(
                QStringLiteral("Flux Suite/") + product.installFolder);
        raw << QDir(localAppData).filePath(
            QStringLiteral("Flux Suite/") + product.installFolder);
    }
    QStringList result;
    QSet<QString> seen;
    for (const QString &path : raw) {
        const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        if (!seen.contains(clean.toCaseFolded())) {
            seen.insert(clean.toCaseFolded());
            result.append(clean);
        }
    }
    return result;
}

QStringList InstallerWindow::installedPathsFor(const Product &product) const
{
    QStringList result;
    for (const QString &root : installCandidatesFor(product)) {
        const bool current = QFileInfo(
            QDir(root).filePath(product.executable)).isFile();
        const bool legacy = product.kind == QStringLiteral("obs-plugin") &&
            (QFileInfo(QDir(root).filePath(QStringLiteral(
                "bin/64bit/broadcast-graphics-live.dll"))).isFile() ||
             QFileInfo(QDir(root).filePath(QStringLiteral(
                "bin/64bit/flux-motion.dll"))).isFile());
        if (current || legacy)
            result.append(root);
    }
    return result;
}

QString InstallerWindow::installedPathFor(const Product &product) const
{
    const QString selected = QDir::cleanPath(
        QFileInfo(installPathFor(product)).absoluteFilePath());
    const QStringList installed = installedPathsFor(product);
    for (const QString &root : installed) {
        if (root.compare(selected, Qt::CaseInsensitive) == 0)
            return root;
    }
    return installed.isEmpty() ? QString() : installed.first();
}

QString InstallerWindow::installedVersion(const Product &product) const
{
    const QString root = installedPathFor(product);
    if (root.isEmpty()) {
        return {};
    }
    QFile receipt(QDir(root).filePath(QStringLiteral(".flux-install.json")));
    if (receipt.open(QIODevice::ReadOnly)) {
        const QString version = QJsonDocument::fromJson(receipt.readAll()).object()
                                    .value(QStringLiteral("version")).toString();
        if (!version.isEmpty()) {
            return version;
        }
    }
    QFile versionFile(QDir(root).filePath(QStringLiteral("VERSION.txt")));
    if (versionFile.open(QIODevice::ReadOnly)) {
        /* Line 1 is the release label; later lines (Development Version)
         * are build bookkeeping. */
        return QString::fromUtf8(versionFile.readLine()).trimmed();
    }
    return flux_text("FluxSetup.UnknownVersion");
}

QString InstallerWindow::installedPackageHash(const Product &product) const
{
    QFile receipt(QDir(installedPathFor(product)).filePath(QStringLiteral(".flux-install.json")));
    if (!receipt.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(receipt.readAll()).object()
        .value(QStringLiteral("sha256")).toString().toLower();
}

ProductState InstallerWindow::stateFor(const Product &product) const
{
    if (m_working.contains(product.id)) return ProductState::Working;
    if (m_queue.contains(product.id)) return ProductState::Queued;
    if (m_failedProducts.contains(product.id)) return ProductState::Failed;
    if (m_succeededProducts.contains(product.id)) return ProductState::Succeeded;
    const QString installed = installedVersion(product);
    if (installed.isEmpty()) {
        return ProductState::NotInstalled;
    }
    const QString installedHash = installedPackageHash(product);
    // Legacy/manual installations have no trusted package receipt. Offer one
    // repair/update so they acquire a verifiable build identity.
    const bool sameBuild = !product.sha256.isEmpty()
        && installedHash == product.sha256.toLower();
    const bool duplicateInstall = installedPathsFor(product).size() > 1;
    return installed == product.version && sameBuild && !duplicateInstall
        ? ProductState::Installed : ProductState::UpdateAvailable;
}

void InstallerWindow::refreshCard(const Product &product)
{
    if (!m_cards.contains(product.id)) {
        return;
    }
    CardWidgets &card = m_cards[product.id];
    const ProductState state = stateFor(product);
    card.state = state;
    card.action->setEnabled(state != ProductState::Working);
    card.more->setEnabled(state != ProductState::Working);
    // Release notes remain useful after an update completes. Their visibility
    // depends only on whether the catalog supplies them, not installation state.
    card.changelog->setVisible(!product.changelog.isEmpty());
    const QString current = installedVersion(product);
    if (state == ProductState::Installed) {
        card.status->setObjectName(QStringLiteral("stateReady"));
        card.status->setText(flux_text("FluxSetup.Installed"));
        card.action->setText(product.kind == QStringLiteral("application") ? flux_text("FluxSetup.Open")
                                                                           : QStringLiteral("Installed"));
        card.action->setEnabled(product.kind == QStringLiteral("application"));
        card.version->setText(flux_text("FluxSetup.Version").arg(product.version, humanSize(product.size)));
    } else if (state == ProductState::UpdateAvailable) {
        card.status->setObjectName(QStringLiteral("stateUpdate"));
        card.status->setText(m_olderInstalled.contains(product.id)
            ? flux_text("FluxSetup.OlderReleaseInstalled") : flux_text("FluxSetup.UpdateAvailable"));
        card.action->setText(flux_text("FluxSetup.Update"));
        card.version->setText(current == product.version
            ? QStringLiteral("A newer %1 build is available").arg(product.version)
            : flux_text("FluxSetup.Installed2").arg(current, product.version));
    } else if (state == ProductState::Queued) {
        card.status->setObjectName(QStringLiteral("stateQueued"));
        card.status->setText(flux_text("FluxSetup.QueuedToUpdate"));
        card.action->setText(flux_text("FluxSetup.Queued"));
        card.action->setEnabled(false);
        card.version->setText(flux_text("FluxSetup.WaitingFor").arg(product.version));
    } else if (state == ProductState::Working) {
        card.status->setObjectName(QStringLiteral("stateUpdate"));
        card.status->setText(m_updateAllOperation
            ? flux_text("FluxSetup.CurrentlyUpdating") : flux_text("FluxSetup.InstallingStatus"));
        card.action->setText(flux_text("FluxSetup.Working"));
        card.version->setText(flux_text("FluxSetup.Version").arg(product.version, humanSize(product.size)));
    } else if (state == ProductState::Succeeded) {
        card.status->setObjectName(QStringLiteral("stateReady"));
        card.status->setText(flux_text("FluxSetup.SuccessfullyUpdated"));
        card.action->setText(product.kind == QStringLiteral("application")
            ? QStringLiteral("Open") : QStringLiteral("Installed"));
        card.action->setEnabled(product.kind == QStringLiteral("application"));
        card.version->setText(flux_text("FluxSetup.Version2").arg(product.version));
    } else if (state == ProductState::Failed) {
        card.status->setObjectName(QStringLiteral("stateFailed"));
        card.status->setText(flux_text("FluxSetup.FailedToUpdate"));
        card.action->setText(flux_text("FluxSetup.Retry"));
        card.version->setText(flux_text("FluxSetup.UpdateToFailed").arg(product.version));
    } else {
        card.status->setObjectName(QStringLiteral("stateMissing"));
        card.status->setText(flux_text("FluxSetup.NotInstalled"));
        card.action->setText(flux_text("FluxSetup.Install"));
        card.version->setText(flux_text("FluxSetup.Version").arg(product.version, humanSize(product.size)));
    }
    // The status text opens the installation log of the last operation.
    const bool hasLog = !m_logs.value(product.id).isEmpty();
    card.status->setProperty("logLink", hasLog);
    card.status->setCursor(hasLog ? Qt::PointingHandCursor : Qt::ArrowCursor);
    card.status->setToolTip(hasLog ? flux_text("FluxSetup.ShowTheInstallationLog") : QString());
    const bool working = state == ProductState::Working;
    card.progress->setVisible(working);
    card.progressText->setVisible(working);
    if (working) {
        const int permille = m_progress.value(product.id, -1);
        if (permille < 0) card.progress->setRange(0, 0);
        else { card.progress->setRange(0, 1000); card.progress->setValue(permille); }
        card.progressText->setText(m_progressText.value(product.id,
            flux_text("FluxSetup.Preparing").arg(product.name)));
    }
    card.status->style()->unpolish(card.status);
    card.status->style()->polish(card.status);
}

bool InstallerWindow::isBusy() const
{
    return m_engine.isBusy() || m_elevatedProcess;
}

void InstallerWindow::startProduct(const QString &productId)
{
    const Product *product = findProduct(productId);
    if (!product) {
        return;
    }
    m_succeededProducts.remove(productId);
    m_failedProducts.remove(productId);
    m_olderInstalled.remove(productId);
    if (isBusy()) {
        if (!m_queue.contains(productId)) {
            m_queue.append(productId);
            setGlobalMessage(flux_text("FluxSetup.AddedToTheInstallQueue").arg(product->name));
            refreshCard(*product);
        }
        return;
    }
    Product release = *product;
    // An older release the user picked replaces the catalog entry for this run
    // only; its own version, package, size and hash are what get installed.
    if (m_requestedRelease.contains(productId)) {
        const ArchivedRelease &older = m_requestedRelease[productId];
        release.version = older.version;
        release.package.clear();
        release.url = older.url;
        release.sha256 = older.sha256;
        release.size = older.size;
        release.packageRoot = older.packageRoot;
    }
    startProductRelease(release);
}

void InstallerWindow::startProductRelease(const Product &product)
{
    if (isBusy()) return;
    m_queue.removeAll(product.id);
    const Product *current = findProduct(product.id);
    const bool older = current && current->sha256 != product.sha256;
    beginOperation(product, older ? flux_text("FluxSetup.InstallingOlderRelease") : flux_text("FluxSetup.InstallingRelease"));
    m_working.insert(product.id);
    m_progress[product.id] = -1;
    m_progressText[product.id] = flux_text("FluxSetup.Preparing").arg(product.name);
    if (current) refreshCard(*current);
    updateHeroStatus();
    if ((m_systemWideInstall && product.kind != QStringLiteral("streamdeck-plugin"))
#if defined(Q_OS_WIN)
        || product.kind == QStringLiteral("obs-plugin")
#endif
    ) {
        startElevatedProductInstall(product);
        return;
    }
    m_engine.start(product, QCoreApplication::applicationDirPath(), installPathFor(product));
}

void InstallerWindow::startElevatedProductInstall(const Product &product)
{
#if defined(Q_OS_WIN)
    const QString source = m_manifestSource.isEmpty()
        ? UpdateSecurity::defaultFeedUrl() : m_manifestSource;
    const QString logPath = QDir(QDir::tempPath()).filePath(
        QStringLiteral("FluxSuite-install-%1-%2.log").arg(product.id,
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMddHHmmsszzz"))));
    QFile::remove(logPath);
    m_elevatedReader = std::make_unique<InstallLog::Reader>(logPath);
    m_elevatedResultSeen = false;
    m_elevatedSuccess = false;
    m_elevatedMessage.clear();
    m_elevatedErrorOutput.clear();

    QStringList childArguments = {
        QStringLiteral("--install-product"), product.id,
        QStringLiteral("--target"), installPathFor(product),
        QStringLiteral("--manifest"), source,
        QStringLiteral("--log"), logPath
    };
    // The child reloads the catalog itself, so an older release is passed as
    // the hash of the archive entry it has to install.
    const Product *current = findProduct(product.id);
    if (current && current->sha256 != product.sha256) {
        childArguments << QStringLiteral("--release") << product.sha256;
    }
    QStringList quotedArguments;
    for (QString argument : childArguments) {
        argument.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        quotedArguments.append(QLatin1Char('"') + argument + QLatin1Char('"'));
    }
    const QString command = QStringLiteral(
        "$p=Start-Process -FilePath %1 -ArgumentList %2 -Verb RunAs -Wait -PassThru; exit $p.ExitCode")
        .arg(powerShellQuote(QCoreApplication::applicationFilePath()),
             powerShellQuote(quotedArguments.join(QLatin1Char(' '))));
    m_elevatedProductId = product.id;
    appendLog(product.id, InstallLog::stamp() + QStringLiteral("  Asking Windows for administrator permission"));
    setCardStage(product.id, flux_text("FluxSetup.WaitingForAdministrator"));

    m_elevatedProcess = new QProcess(this);
    connect(m_elevatedProcess, &QProcess::readyReadStandardError, this, [this] {
        if (m_elevatedProcess)
            m_elevatedErrorOutput += QString::fromLocal8Bit(m_elevatedProcess->readAllStandardError());
    });
    connect(m_elevatedProcess, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) { finishElevatedInstall(exitCode, status); });
    m_elevatedTimer = new QTimer(this);
    m_elevatedTimer->setInterval(200);
    connect(m_elevatedTimer, &QTimer::timeout, this, &InstallerWindow::pollElevatedInstall);
    m_elevatedTimer->start();
    m_elevatedProcess->start(QStringLiteral("powershell.exe"),
        {QStringLiteral("-NoLogo"), QStringLiteral("-NoProfile"),
         QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), command});
#else
    m_engine.start(product, QCoreApplication::applicationDirPath(), installPathFor(product));
#endif
}

void InstallerWindow::pollElevatedInstall()
{
    if (!m_elevatedReader) return;
    const QString id = m_elevatedProductId;
    const QStringList lines = m_elevatedReader->readNew();
    for (const QString &line : lines) {
        if (line.startsWith(QStringLiteral("L|"))) {
            appendLog(id, line.mid(2));
        } else if (line.startsWith(QStringLiteral("S|"))) {
            const QString rest = line.mid(2);
            setCardStage(id, rest.mid(rest.indexOf(QLatin1Char('|')) + 1));
        } else if (line.startsWith(QStringLiteral("P|"))) {
            setCardProgress(id, line.mid(2).toInt());
        } else if (line.startsWith(QStringLiteral("R|"))) {
            const QString rest = line.mid(2);
            m_elevatedResultSeen = true;
            m_elevatedSuccess = rest.startsWith(QLatin1Char('1'));
            m_elevatedMessage = rest.mid(rest.indexOf(QLatin1Char('|')) + 1);
        }
    }
}

void InstallerWindow::finishElevatedInstall(int exitCode, QProcess::ExitStatus status)
{
    if (m_elevatedTimer) {
        m_elevatedTimer->stop();
        m_elevatedTimer->deleteLater();
        m_elevatedTimer = nullptr;
    }
    pollElevatedInstall();
    const QString id = m_elevatedProductId;
    const QString logPath = m_elevatedReader ? m_elevatedReader->path() : QString();
    bool success = false;
    QString message;
    if (m_elevatedResultSeen) {
        success = m_elevatedSuccess;
        message = m_elevatedMessage;
    } else {
        const QString errors = m_elevatedErrorOutput.trimmed();
        if (status == QProcess::NormalExit && exitCode == 0) {
            success = true;
            message = flux_text("FluxSetup.SystemWideInstallationCompleted");
        } else if (errors.contains(QStringLiteral("canceled by the user"), Qt::CaseInsensitive)
                   || errors.contains(QStringLiteral("cancelled by the user"), Qt::CaseInsensitive)) {
            message = flux_text("FluxSetup.AdministratorPermissionWasNotGranted");
        } else {
            message = flux_text("FluxSetup.TheAdministratorInstallerEndedWithoutAResult").arg(exitCode);
        }
        if (!errors.isEmpty()) {
            for (const QString &line : errors.split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                appendLog(id, InstallLog::stamp() + QStringLiteral("  ") + line.trimmed());
        }
    }
    if (!logPath.isEmpty()) QFile::remove(logPath);
    m_elevatedReader.reset();
    m_elevatedProductId.clear();
    if (m_elevatedProcess) {
        m_elevatedProcess->deleteLater();
        m_elevatedProcess = nullptr;
    }
    completeProduct(id, success, message);
}

void InstallerWindow::beginOperation(const Product &product, const QString &action)
{
    m_logs[product.id].clear();
    appendLog(product.id, QStringLiteral("=== %1 · %2 · %3 ===").arg(
        product.name, action.arg(product.version),
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
}

void InstallerWindow::appendLog(const QString &productId, const QString &line)
{
    QStringList &lines = m_logs[productId];
    lines.append(line);
    if (lines.size() > 4000) lines.removeFirst();
    if (m_cards.contains(productId) && lines.size() == 1)
        if (const Product *product = findProduct(productId)) refreshCard(*product);
}

void InstallerWindow::setCardStage(const QString &productId, const QString &detail)
{
    m_progressText[productId] = detail;
    if (m_cards.contains(productId)) m_cards[productId].progressText->setText(detail);
    if (const Product *product = findProduct(productId))
        setGlobalMessage(QStringLiteral("%1 — %2").arg(product->name, detail));
}

void InstallerWindow::setCardProgress(const QString &productId, int permille)
{
    m_progress[productId] = permille;
    if (!m_cards.contains(productId)) return;
    QProgressBar *bar = m_cards[productId].progress;
    if (permille < 0) {
        bar->setRange(0, 0);
    } else {
        bar->setRange(0, 1000);
        bar->setValue(qBound(0, permille, 1000));
    }
}

void InstallerWindow::completeProduct(const QString &productId, bool success, const QString &message)
{
    const bool uninstall = m_uninstalling.remove(productId);
    m_working.remove(productId);
    m_progress.remove(productId);
    m_progressText.remove(productId);
    appendLog(productId, InstallLog::stamp() + QStringLiteral("  Result: ") + message);
    saveLogToDisk(productId);
    if (success) {
        m_failedProducts.remove(productId);
        if (m_requestedRelease.contains(productId) && !uninstall) {
            // An older release is installed on purpose: do not report it as the update.
            m_olderInstalled.insert(productId);
            m_succeededProducts.remove(productId);
            m_requestedRelease.remove(productId);
        } else if (!uninstall) {
            m_succeededProducts.insert(productId);
        } else {
            m_succeededProducts.remove(productId);
        }
    } else {
        m_failedProducts.insert(productId);
        m_succeededProducts.remove(productId);
    }
    if (const Product *product = findProduct(productId)) refreshCard(*product);
    updateHeroStatus();
    setGlobalMessage(message, !success);
    QTimer::singleShot(180, this, &InstallerWindow::startNextQueuedProduct);
}

QString InstallerWindow::logDirectory() const
{
    return QDir(appDataEnvironment("LOCALAPPDATA", QStandardPaths::AppLocalDataLocation))
        .filePath(QStringLiteral("Flux Suite/logs"));
}

void InstallerWindow::saveLogToDisk(const QString &productId)
{
    const QStringList lines = m_logs.value(productId);
    if (lines.isEmpty()) return;
    const QDir directory(logDirectory());
    if (!QDir().mkpath(directory.absolutePath())) return;
    QFile file(directory.filePath(QStringLiteral("%1-%2.log").arg(productId,
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")))));
    if (file.open(QIODevice::WriteOnly | QIODevice::Text))
        file.write(lines.join(QLatin1Char('\n')).toUtf8() + '\n');
    const QFileInfoList old = directory.entryInfoList({QStringLiteral("*.log")}, QDir::Files, QDir::Time);
    for (int index = 30; index < old.size(); ++index) QFile::remove(old.at(index).absoluteFilePath());
}

void InstallerWindow::startNextQueuedProduct()
{
    if (isBusy()) {
        QTimer::singleShot(120, this, &InstallerWindow::startNextQueuedProduct);
        return;
    }
    if (m_queue.isEmpty()) {
        populateProducts();
        return;
    }
    const QString next = m_queue.takeFirst();
    startProduct(next);
}

void InstallerWindow::launchProduct(const Product &product)
{
    const QString executable = QDir(installedPathFor(product)).filePath(product.executable);
    if (!QProcess::startDetached(executable, {}, QFileInfo(executable).absolutePath())) {
        setGlobalMessage(flux_text("FluxSetup.CouldNotOpen").arg(product.name), true);
    }
}

void InstallerWindow::showChangelog(const Product &product)
{
    if (product.changelog.isEmpty()) return;
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("changelogDialog"));
    dialog.setWindowTitle(flux_text("FluxSetup.Changelog").arg(product.name));
    dialog.setModal(true);
    dialog.resize(650, 460);

    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(26, 24, 26, 22);
    layout->setSpacing(12);
    auto *title = new QLabel(flux_text("FluxSetup.Changelog2").arg(product.name), &dialog);
    title->setObjectName(QStringLiteral("dialogTitle"));
    layout->addWidget(title);
    const QString from = product.changelog.fromVersion.isEmpty()
        ? installedVersion(product) : product.changelog.fromVersion;
    const QString to = product.changelog.version.isEmpty()
        ? product.version : product.changelog.version;
    auto *range = new QLabel(QStringLiteral("%1  →  %2").arg(from, to), &dialog);
    range->setObjectName(QStringLiteral("changelogRange"));
    layout->addWidget(range);
    auto *body = new QTextBrowser(&dialog);
    body->setObjectName(QStringLiteral("changelogBody"));
    QString html = QStringLiteral("<ul>");
    for (const QString &entry : product.changelog.entries)
        html += QStringLiteral("<li>%1</li>").arg(entry.toHtmlEscaped());
    html += QStringLiteral("</ul>");
    body->setHtml(html);
    layout->addWidget(body, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    auto *close = buttons->addButton(flux_text("FluxSetup.Close"), QDialogButtonBox::AcceptRole);
    close->setObjectName(QStringLiteral("dialogPrimary"));
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog.setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
        QDialog#changelogDialog { background:@l_panel; color:@l_text; }
        #dialogTitle { color:@l_text; font-size:22px; font-weight:700; }
        #changelogRange { color:@l_accent_text; font-size:11px; font-weight:700; }
        #changelogBody { color:@l_soft; background:@l_base; border:1px solid @l_border_strong; border-radius:9px; padding:12px; font-size:12px; }
        #dialogPrimary { color:@l_base; background:@l_text; border:0; border-radius:8px; min-height:34px; padding:0 18px; font-weight:700; }
    )CSS")));
    dialog.exec();
}

void InstallerWindow::showProductMenu(const Product &product, QPushButton *anchor)
{
    QMenu menu(this);
    QAction *folder = menu.addAction(flux_text("FluxSetup.OpenInstallationFolder"));
    QAction *reinstall = menu.addAction(flux_text("FluxSetup.RepairReinstall"));
    const bool installed = !installedVersion(product).isEmpty();
    folder->setEnabled(installed);
    reinstall->setEnabled(installed);

    QHash<QAction *, ArchivedRelease> releaseActions;
    if (!product.archives.isEmpty()) {
        QMenu *older = menu.addMenu(flux_text("FluxSetup.InstallOlderRelease"));
        for (const ArchivedRelease &release : product.archives) {
            QAction *action = older->addAction(release.version);
            releaseActions.insert(action, release);
        }
    }
    QAction *uninstall = installed ? menu.addAction(flux_text("FluxSetup.Uninstall4")) : nullptr;
    menu.addSeparator();
    QAction *copyVersion = menu.addAction(flux_text("FluxSetup.CopyVersion"));
    QAction *selected = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height() + 5)));
    if (selected == folder) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(installedPathFor(product)));
    } else if (selected == reinstall) {
        m_requestedRelease.remove(product.id);
        startProduct(product.id);
    } else if (uninstall && selected == uninstall) {
        uninstallProduct(product);
    } else if (releaseActions.contains(selected)) {
        m_requestedRelease.insert(product.id, releaseActions.value(selected));
        startProduct(product.id);
    } else if (selected == copyVersion) {
        QApplication::clipboard()->setText(product.version);
        setGlobalMessage(flux_text("FluxSetup.VersionCopiedToClipboard"));
    }
}

void InstallerWindow::uninstallProduct(const Product &product)
{
    UninstallDialog prompt(product, this);
    if (prompt.exec() != QDialog::Accepted) return;
    if (isBusy()) {
        setGlobalMessage(flux_text("FluxSetup.AnotherInstallationIsRunning"), true);
        return;
    }
    beginOperation(product, flux_text("FluxSetup.Uninstalling"));
    m_working.insert(product.id);
    m_uninstalling.insert(product.id);
    m_progress[product.id] = -1;
    m_progressText[product.id] = flux_text("FluxSetup.Removing").arg(product.name);
    refreshCard(product);
    m_installAll->setEnabled(false);
    m_engine.startUninstall(product, installedPathFor(product));
}

void InstallerWindow::beginSelfUpdate()
{
    if (!m_manifest.trustedRemote || !m_manifest.installer.isValid() || m_selfUpdater.isBusy()) return;
    m_selfUpdate->setEnabled(false);
    setGlobalMessage(flux_text("FluxSetup.DownloadingTheSignedFluxSuiteSetupUpdate"));
    m_selfUpdater.download(m_manifest.installer);
}

bool InstallerWindow::confirmInstallerUpdate(const QString &version)
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("updateDialog"));
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setModal(true);
    dialog.setFixedSize(570, 310);

    auto *surface = new QFrame(&dialog);
    surface->setObjectName(QStringLiteral("updateSurface"));
    auto *outer = new QVBoxLayout(&dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(surface);
    auto *layout = new QVBoxLayout(surface);
    layout->setContentsMargins(30, 26, 30, 26);
    layout->setSpacing(13);

    auto *header = new QHBoxLayout;
    header->addWidget(new BrandMark(surface));
    auto *brand = new QLabel(flux_text("FluxSetup.FLUXSUITEUPDATE"), surface);
    brand->setObjectName(QStringLiteral("updateEyebrow"));
    header->addWidget(brand);
    header->addStretch();
    auto *close = new QPushButton(QStringLiteral("×"), surface);
    close->setObjectName(QStringLiteral("updateClose"));
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    header->addWidget(close);
    layout->addLayout(header);

    auto *title = new QLabel(flux_text("FluxSetup.ANewFluxSuiteInstallerIsReady"), surface);
    title->setObjectName(QStringLiteral("updateTitle"));
    layout->addWidget(title);
    auto *description = new QLabel(
        flux_text("FluxSetup.FluxSuiteWillDownloadTheSignedSelf"),
        surface);
    description->setObjectName(QStringLiteral("updateDescription"));
    description->setWordWrap(true);
    layout->addWidget(description);
    auto *versionLabel = new QLabel(flux_text("FluxSetup.VERSION").arg(version), surface);
    versionLabel->setObjectName(QStringLiteral("updateVersion"));
    layout->addWidget(versionLabel, 0, Qt::AlignLeft);
    layout->addStretch();

    auto *actions = new QHBoxLayout;
    actions->addStretch();
    auto *later = new QPushButton(flux_text("FluxSetup.Later"), surface);
    later->setObjectName(QStringLiteral("updateLater"));
    connect(later, &QPushButton::clicked, &dialog, &QDialog::reject);
    actions->addWidget(later);
    auto *install = new QPushButton(flux_text("FluxSetup.DownloadAndUpdate"), surface);
    install->setObjectName(QStringLiteral("updateInstall"));
    install->setDefault(true);
    connect(install, &QPushButton::clicked, &dialog, &QDialog::accept);
    actions->addWidget(install);
    layout->addLayout(actions);

    dialog.setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
        #updateSurface { background:@l_panel; border:1px solid @l_border_dialog; border-radius:15px; }
        #updateEyebrow { color:@l_accent_text; font-size:10px; font-weight:800; letter-spacing:1.5px; }
        #updateTitle { color:@l_text; font-size:23px; font-weight:700; }
        #updateDescription { color:@l_muted; font-size:12px; }
        #updateVersion { color:@l_accent_soft; background:@l_accent_fill; border:1px solid @l_accent_border; border-radius:8px; padding:6px 10px; font-size:10px; font-weight:700; }
        #updateClose { color:@l_secondary; background:transparent; border:0; border-radius:7px; min-width:32px; min-height:32px; font-size:18px; }
        #updateClose:hover { color:white; background:@l_danger; }
        #updateLater, #updateInstall { min-height:38px; border-radius:9px; padding:0 17px; font-weight:700; }
        #updateLater { color:@l_soft; background:transparent; border:1px solid @l_border_dialog; }
        #updateLater:hover { color:white; background:@l_hover; }
        #updateInstall { color:white; background:@l_accent; border:0; }
        #updateInstall:hover { background:@l_accent_hover; }
    )CSS")));
    return dialog.exec() == QDialog::Accepted;
}

void InstallerWindow::chooseInstallLocation()
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("scopeDialog"));
    dialog.setWindowTitle(flux_text("FluxSetup.InstallationScope"));
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setModal(true);
    dialog.setFixedWidth(540);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(28, 26, 28, 24);
    layout->setSpacing(12);
    auto *eyebrow = new QLabel(flux_text("FluxSetup.INSTALLATIONSETTINGS"), &dialog);
    eyebrow->setObjectName(QStringLiteral("scopeEyebrow"));
    layout->addWidget(eyebrow);
    auto *title = new QLabel(flux_text("FluxSetup.ChooseInstallationScope"), &dialog);
    title->setObjectName(QStringLiteral("scopeTitle"));
    layout->addWidget(title);
    auto *description = new QLabel(
        flux_text("FluxSetup.ChooseWhereFluxApplicationsWillBeInstalled"),
        &dialog);
    description->setObjectName(QStringLiteral("scopeMessage"));
    description->setWordWrap(true);
    layout->addWidget(description);
    layout->addSpacing(4);
    auto *currentUser = new QRadioButton(flux_text("FluxSetup.InstallAppsForTheCurrentUser"), &dialog);
    auto *allUsers = new QRadioButton(flux_text("FluxSetup.InstallAppsSystemWideRequiresAdministratorApproval"), &dialog);
    currentUser->setObjectName(QStringLiteral("scopeOption"));
    allUsers->setObjectName(QStringLiteral("scopeOption"));
    currentUser->setChecked(!m_systemWideInstall);
    allUsers->setChecked(m_systemWideInstall);
#if !defined(Q_OS_WIN)
    // Privileged installation is intentionally not attempted through a shell.
    // Linux packages and this dashboard use per-user prefixes; distro package
    // maintainers can use CMake's install prefix for system-wide deployment.
    allUsers->setEnabled(false);
    allUsers->setToolTip(flux_text("FluxSetup.UseCmakeInstallWithAnAdministratorSelectedTooltip"));
#endif
    layout->addWidget(currentUser);
    layout->addWidget(allUsers);
    auto *note = new QLabel(
#if defined(Q_OS_WIN)
        QStringLiteral("The OBS plugin uses OBS Studio's recommended C:\\ProgramData\\obs-studio\\plugins location and always requires administrator approval."),
#else
        flux_text("FluxSetup.TheOBSPluginIsInstalledForThe"),
#endif
        &dialog);
    note->setObjectName(QStringLiteral("scopeNote"));
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *location = new QPushButton(flux_text("FluxSetup.ChooseCurrentUserAppsFolder"), &dialog);
    location->setObjectName(QStringLiteral("scopeLocation"));
    location->setEnabled(currentUser->isChecked());
    layout->addWidget(location, 0, Qt::AlignLeft);
    auto *pathLabel = new QLabel(QDir::toNativeSeparators(m_applicationInstallRoot), &dialog);
    pathLabel->setObjectName(QStringLiteral("scopePath"));
    pathLabel->setWordWrap(true);
    layout->addWidget(pathLabel);
    layout->addSpacing(6);
    auto *buttons = new QDialogButtonBox(&dialog);
    auto *apply = buttons->addButton(flux_text("FluxSetup.Apply"), QDialogButtonBox::AcceptRole);
    apply->setObjectName(QStringLiteral("scopeApply"));
    apply->setDefault(true);
    auto *cancel = buttons->addButton(flux_text("FluxSetup.Cancel"), QDialogButtonBox::RejectRole);
    cancel->setObjectName(QStringLiteral("scopeCancel"));
    layout->addWidget(buttons);
    connect(currentUser, &QRadioButton::toggled, location, &QWidget::setEnabled);
    connect(location, &QPushButton::clicked, &dialog, [&] {
        const QString selected = QFileDialog::getExistingDirectory(
            &dialog, flux_text("FluxSetup.ChooseFluxAppsLocation"), m_applicationInstallRoot);
        if (!selected.isEmpty()) {
            m_applicationInstallRoot = QDir::cleanPath(selected);
            pathLabel->setText(QDir::toNativeSeparators(m_applicationInstallRoot));
        }
    });
    connect(apply, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    dialog.setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
        QDialog#scopeDialog { background: @l_panel; border: 1px solid @l_border_dialog; border-radius: 14px; }
        #scopeEyebrow { color: @l_accent_text; font-size: 10px; font-weight: 800; letter-spacing: 1.5px; }
        #scopeTitle { color: @l_text; font-size: 22px; font-weight: 700; }
        #scopeMessage { color: @l_secondary; font-size: 12px; }
        QRadioButton#scopeOption { color: @l_light; background: @l_card; border: 1px solid @l_hover_strong; border-radius: 9px; padding: 13px; spacing: 10px; font-weight: 600; }
        QRadioButton#scopeOption:hover { border-color: @l_accent_border; background: @l_raised; }
        QRadioButton#scopeOption:checked { border-color: @l_accent; background: @l_accent_selected; }
        QRadioButton#scopeOption::indicator { width: 16px; height: 16px; }
        #scopeNote { color: @l_muted; background: @l_card; border: 1px solid @l_hover_strong; border-radius: 8px; padding: 10px; font-size: 11px; }
        #scopePath { color: @l_disabled; font-size: 10px; padding-left: 2px; }
        #scopeLocation { color: @l_accent_soft; background: @l_accent_fill; border: 1px solid @l_accent_border; border-radius: 8px; min-height: 32px; padding: 0 12px; font-weight: 700; }
        #scopeLocation:hover { background: @l_accent_selected; }
        #scopeLocation:disabled { color: @l_faint; background: @l_card; border-color: @l_hover_strong; }
        #scopeCancel, #scopeApply { min-height: 34px; border-radius: 8px; padding: 0 16px; font-weight: 700; }
        #scopeCancel { color: @l_soft; background: transparent; border: 1px solid @l_border_dialog; }
        #scopeCancel:hover { background: @l_hover; color: white; }
        #scopeApply { color: @l_base; background: @l_text; border: 0; }
        #scopeApply:hover { background: white; }
    )CSS")));
    if (dialog.exec() != QDialog::Accepted) return;
    m_systemWideInstall = allUsers->isChecked();
    QSettings settings;
    settings.setValue(QStringLiteral("installation/root"), m_applicationInstallRoot);
    settings.setValue(QStringLiteral("installation/systemWide"), m_systemWideInstall);
    populateProducts();
    setGlobalMessage(m_systemWideInstall
#if defined(Q_OS_WIN)
        ? flux_text("FluxSetup.NewAppsWillInstallSystemWideUnder")
#else
        ? flux_text("FluxSetup.NewAppsWillInstallSystemWideUnder2")
#endif
        : flux_text("FluxSetup.NewAppsWillInstallTo").arg(QDir::toNativeSeparators(m_applicationInstallRoot)));
}

void InstallerWindow::setGlobalMessage(const QString &message, bool error)
{
    m_globalStatus->setText(message);
    m_globalStatus->setStyleSheet(error ? flux::theme::apply_suite_tokens(QStringLiteral("color: @l_danger_text;")) : QString());
}

const Product *InstallerWindow::findProduct(const QString &id) const
{
    for (const Product &product : m_manifest.products) {
        if (product.id == id) {
            return &product;
        }
    }
    return nullptr;
}

bool InstallerWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef Q_OS_WIN
    Q_UNUSED(eventType)
    MSG *nativeMessage = static_cast<MSG *>(message);
    if (nativeMessage && nativeMessage->message == WM_NCHITTEST && !isMaximized()) {
        RECT windowRect{};
        if (GetWindowRect(reinterpret_cast<HWND>(winId()), &windowRect)) {
            const int x = GET_X_LPARAM(nativeMessage->lParam);
            const int y = GET_Y_LPARAM(nativeMessage->lParam);
            const int border = qMax(6, qRound(8.0 * devicePixelRatioF()));
            const bool left = x >= windowRect.left && x < windowRect.left + border;
            const bool right = x <= windowRect.right && x > windowRect.right - border;
            const bool top = y >= windowRect.top && y < windowRect.top + border;
            const bool bottom = y <= windowRect.bottom && y > windowRect.bottom - border;
            if (top && left) *result = HTTOPLEFT;
            else if (top && right) *result = HTTOPRIGHT;
            else if (bottom && left) *result = HTBOTTOMLEFT;
            else if (bottom && right) *result = HTBOTTOMRIGHT;
            else if (left) *result = HTLEFT;
            else if (right) *result = HTRIGHT;
            else if (top) *result = HTTOP;
            else if (bottom) *result = HTBOTTOM;
            else return QMainWindow::nativeEvent(eventType, message, result);
            return true;
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void InstallerWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && event->position().y() <= 64) {
        m_dragOffset = event->globalPosition().toPoint() - frameGeometry().topLeft();
        m_dragging = true;
        event->accept();
        return;
    }
    QMainWindow::mousePressEvent(event);
}

void InstallerWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - m_dragOffset);
        event->accept();
        return;
    }
    QMainWindow::mouseMoveEvent(event);
}

void InstallerWindow::mouseReleaseEvent(QMouseEvent *event)
{
    m_dragging = false;
    QMainWindow::mouseReleaseEvent(event);
}

void InstallerWindow::closeEvent(QCloseEvent *event)
{
    if (!m_engine.isBusy()) {
        QSettings().setValue(QStringLiteral("window/size"), size());
        event->accept();
        return;
    }
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, flux_text("FluxSetup.CancelInstallation"),
        flux_text("FluxSetup.FluxSuiteIsStillInstallingFilesDo"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes) {
        m_engine.cancel();
        QSettings().setValue(QStringLiteral("window/size"), size());
        event->accept();
    } else {
        event->ignore();
    }
}


void InstallerWindow::showInstallLog(const Product &product, const QString &screenshotPath)
{
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("installLogDialog"));
    dialog.setWindowTitle(flux_text("FluxSetup.InstallationLogTitle").arg(product.name));
    dialog.resize(760, 520);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(12);
    auto *title = new QLabel(flux_text("FluxSetup.InstallationLogTitle").arg(product.name), &dialog);
    title->setObjectName(QStringLiteral("dialogTitle"));
    layout->addWidget(title);
    auto *view = new QPlainTextEdit(&dialog);
    view->setObjectName(QStringLiteral("logBody"));
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSize(9);
    view->setFont(mono);
    layout->addWidget(view, 1);

    const QString id = product.id;
    auto refresh = [this, view, id] {
        const QStringList lines = m_logs.value(id);
        const QString text = lines.isEmpty() ? flux_text("FluxSetup.NoLogYet") : lines.join(QLatin1Char('\n'));
        if (view->toPlainText() == text) return;
        QScrollBar *bar = view->verticalScrollBar();
        const bool atEnd = bar->value() >= bar->maximum() - 4;
        view->setPlainText(text);
        if (atEnd) bar->setValue(bar->maximum());
    };
    refresh();
    view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());

    auto *row = new QHBoxLayout;
    auto *copy = new QPushButton(flux_text("FluxSetup.CopyLog"), &dialog);
    auto *folder = new QPushButton(flux_text("FluxSetup.OpenLogFolder"), &dialog);
    auto *close = new QPushButton(flux_text("FluxSetup.Close"), &dialog);
    copy->setObjectName(QStringLiteral("dialogCancel"));
    folder->setObjectName(QStringLiteral("dialogCancel"));
    close->setObjectName(QStringLiteral("dialogPrimary"));
    row->addWidget(copy);
    row->addWidget(folder);
    row->addStretch(1);
    row->addWidget(close);
    layout->addLayout(row);
    connect(copy, &QPushButton::clicked, &dialog, [view] { QGuiApplication::clipboard()->setText(view->toPlainText()); });
    connect(folder, &QPushButton::clicked, &dialog, [this] {
        QDir().mkpath(logDirectory());
        QDesktopServices::openUrl(QUrl::fromLocalFile(logDirectory()));
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    auto *timer = new QTimer(&dialog);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, &dialog, refresh);
    timer->start();

    dialog.setStyleSheet(flux::theme::apply_suite_tokens(QStringLiteral(R"CSS(
        QDialog#installLogDialog { background:@l_panel; color:@l_text; }
        #dialogTitle { color:@l_text; font-size:20px; font-weight:700; }
        #logBody { color:@l_soft; background:@l_base; border:1px solid @l_border_strong; border-radius:9px; padding:8px; selection-background-color:@l_hover; }
        #dialogCancel { color:@l_soft; background:transparent; border:1px solid @l_border_dialog; border-radius:8px; min-height:34px; padding:0 14px; font-weight:700; }
        #dialogCancel:hover { background:@l_hover; color:white; }
        #dialogPrimary { color:@l_base; background:@l_text; border:0; border-radius:8px; min-height:34px; padding:0 18px; font-weight:700; }
    )CSS")));
    if (!screenshotPath.isEmpty()) {
        dialog.show();
        QApplication::processEvents();
        QDir().mkpath(QFileInfo(screenshotPath).absolutePath());
        dialog.grab().save(screenshotPath, "PNG");
        return;
    }
    dialog.exec();
}

bool InstallerWindow::saveLogDialogScreenshot(const QString &destination)
{
    if (m_manifest.products.isEmpty()) return false;
    showInstallLog(m_manifest.products.constFirst(), destination);
    return QFileInfo::exists(destination);
}

void InstallerWindow::applyDemoState(const QString &state)
{
    // Preview only: fills the cards with a fake state so the new UI can be
    // photographed without running an installation.
    if (m_manifest.products.size() < 3) return;
    const QString a = m_manifest.products.at(0).id;
    const QString b = m_manifest.products.at(1).id;
    const QString c = m_manifest.products.at(2).id;
    const QStringList sample = {
        QStringLiteral("=== Flux Motion Plugin for OBS · Installing 0.8.60-alpha ==="),
        InstallLog::stamp() + QStringLiteral("  Downloading package (44.7 MB)"),
        InstallLog::stamp() + QStringLiteral("  SHA-256 verified"),
        InstallLog::stamp() + QStringLiteral("  Extracting 604 files"),
        InstallLog::stamp() + QStringLiteral("  Rename attempt 1/8 failed: Access is denied"),
        InstallLog::stamp() + QStringLiteral("  Result: Could not replace the old folder. A file in it is open in another program.")};
    for (const QString &id : {a, b, c}) m_logs[id] = sample;
    if (state == QStringLiteral("working")) {
        m_working.insert(a);
        m_progress[a] = 640;
        m_progressText[a] = QStringLiteral("Extracting files… 386 of 604");
        m_working.insert(b);
        m_progress[b] = 310;
        m_progressText[b] = QStringLiteral("Downloading 14.1 MB of 44.7 MB");
    } else if (state == QStringLiteral("result")) {
        m_succeededProducts.insert(a);
        m_failedProducts.insert(b);
        m_olderInstalled.insert(c);
    }
    for (const Product &product : m_manifest.products) {
        refreshCard(product);
        if (m_cards.contains(product.id)) {
            m_cards[product.id].progressText->setText(m_progressText.value(product.id));
            setCardProgress(product.id, m_progress.value(product.id, 0));
        }
    }
    updateHeroStatus();
}
