/* The frame of the main window: its header, the menu of its layouts and its
 * settings. The look is shared with Flux Motion: flux-workspace-widgets.h. */
#include "app/main-window.h"
#include "flux-locale.h"
#include "flux-workspace-widgets.h"
#include "providers/provider-catalog.h"
#include "ui/flux-branding.h"
#include "ui/flux/flux-icons.h"
#include "ui/flux/flux-modern-controls.h"

#include <QButtonGroup>
#include <QListView>
#include <QListWidget>
#include <QSettings>

namespace flux {
namespace {

QSettings &store()
{
    static QSettings settings(QStringLiteral("Flux"), QStringLiteral("FluxEncoder"));
    return settings;
}

const QString kDefaultLayout = QStringLiteral("Default Workspace");

} // namespace

workspace::DockTitleBar::Texts dockTexts()
{
    return {flux_text("FluxEncoder.Floating"), flux_text("FluxEncoder.ClosePanel"), flux_text("FluxEncoder.DockTip")};
}

void MainWindow::buildHeader()
{
    header_ = new workspace::AppHeader(ui::fluxEncoderIcon(), QStringLiteral("Flux Encoder"), this);
    const QColor tint = theme::workspace_color("@accent_text", theme::kEncoderAccent);
    queueChip_ = header_->addLeft(new workspace::HeaderChip(ui::fluxIcon(QStringLiteral("playlist"), tint),
                                                            flux_text("FluxEncoder.Queue"), header_));
    auto *queue = new QMenu(queueChip_);
    connect(queue, &QMenu::aboutToShow, this, [this, queue]() {
        queue->clear();
        queue->addAction(ui::fluxIcon(QStringLiteral("plus")), flux_text("FluxEncoder.AddSource"), this, &MainWindow::addFiles);
        queue->addAction(addRenderProjectAction_);
        queue->addSeparator();
        queue->addAction(ui::fluxIcon(QStringLiteral("folder")), flux_text("FluxEncoder.SetOutputFolder"), this,
                         &MainWindow::chooseOutputFolderForSelection)->setEnabled(!selectedJobRows().isEmpty());
        queue->addAction(ui::fluxIcon(QStringLiteral("refresh")), flux_text("FluxEncoder.RetrySelectedItems"), this,
                         &MainWindow::retrySelectedJobs)->setEnabled(!selectedJobRows().isEmpty());
    });
    queueChip_->setMenu(queue);
    menuBar_ = header_->addLeft(new QMenuBar(header_));
    menuBar_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    auto *settings = header_->addRight(workspace::make_icon_button(ui::fluxIcon(QStringLiteral("settings")),
                                                                   flux_text("FluxEncoder.SettingsTip"), header_));
    settings->setFixedSize(32, 32);
    settings->setIconSize(QSize(18, 18));
    connect(settings, &QToolButton::clicked, this, &MainWindow::showSettings);
    auto *layout = header_->addButton(ui::fluxIcon(QStringLiteral("layout")), flux_text("FluxEncoder.Layout"),
                                      flux_text("FluxEncoder.LayoutTip"));
    auto *layout_menu = new QMenu(layout);
    connect(layout_menu, &QMenu::aboutToShow, this, [this, layout_menu]() { fillLayoutMenu(layout_menu); });
    layout->setMenu(layout_menu);
    header_->addRight(workspace::make_rule(header_, true));
    queueStartButton_ = header_->addButton(ui::fluxIcon(QStringLiteral("player-play"), Qt::white), flux_text("FluxEncoder.Start"),
                                           flux_text("FluxEncoder.StartQueueRunAllReadyItemsIn"), true);
    queueStartButton_->setObjectName(QStringLiteral("QueueStartButton"));
    connect(queueStartButton_, &QPushButton::clicked, this, &MainWindow::startQueue);
    setMenuWidget(header_);
    updateQueueChip();
}

void MainWindow::updateQueueChip()
{
    if (queueChip_)
        queueChip_->setValue(jobs_.isEmpty() ? flux_text("FluxEncoder.QueueEmpty")
                             : jobs_.size() == 1 ? flux_text("FluxEncoder.QueueItem")
                                                 : flux_text("FluxEncoder.QueueItems").arg(jobs_.size()));
}

/* The panels, then the saved arrangements of them. */
void MainWindow::fillLayoutMenu(QMenu *menu)
{
    menu->clear();
    for (QMenu *old : menu->findChildren<QMenu *>(Qt::FindDirectChildrenOnly))
        old->deleteLater();
    menu->addSection(flux_text("FluxEncoder.Panels"));
    for (QDockWidget *dock : dockPanels_)
        menu->addAction(dock->toggleViewAction());
    menu->addSection(flux_text("FluxEncoder.Layouts"));
    store().sync();
    store().beginGroup(QStringLiteral("workspaces"));
    QStringList names = store().childGroups();
    store().endGroup();
    names.removeAll(kDefaultLayout);
    names.sort(Qt::CaseInsensitive);
    const QStringList own = names;
    names.prepend(kDefaultLayout);
    for (const QString &name : names) {
        /* An "&" in a name is not the letter that picks it. */
        QString shown = name == kDefaultLayout ? flux_text("FluxEncoder.DefaultWorkspace") : name;
        QAction *action = menu->addAction(shown.replace(QLatin1Char('&'), QLatin1String("&&")));
        action->setCheckable(true);
        action->setChecked(name == currentWorkspace_);
        connect(action, &QAction::triggered, this, [this, name]() {
            if (name != currentWorkspace_)
                saveCurrentWorkspace(currentWorkspace_);
            applyWorkspace(name);
        });
    }
    menu->addAction(ui::fluxIcon(QStringLiteral("plus")), flux_text("FluxEncoder.SaveWorkspaceAs"), this, &MainWindow::saveWorkspaceAs);
    if (!own.isEmpty()) {
        QMenu *remove = menu->addMenu(ui::fluxIcon(QStringLiteral("remove")), flux_text("FluxEncoder.DeleteLayout"));
        for (const QString &name : own)
            remove->addAction(QString(name).replace(QLatin1Char('&'), QLatin1String("&&")), this, [this, name]() {
                if (name == currentWorkspace_)
                    resetWorkspace();
                store().remove(QStringLiteral("workspaces/") + name);
                store().sync();
            });
    }
    menu->addSeparator();
    menu->addAction(lockDocksAction_);
    menu->addAction(ui::fluxIcon(QStringLiteral("refresh")), flux_text("FluxEncoder.ResetToDefaultWorkspace"), this, &MainWindow::resetWorkspace);
}

void MainWindow::showSettings()
{
    fillProviders();
    settings_->show();
    settings_->raise();
    settings_->activateWindow();
}

void MainWindow::buildSettings()
{
    using workspace::SettingsWindow;
    settings_ = new SettingsWindow(flux_text("FluxEncoder.SettingsTitle"), flux_text("FluxEncoder.Close"), this);
    settings_->setWindowTitle(QStringLiteral("Flux Encoder – ") + flux_text("FluxEncoder.SettingsTitle"));

    /* Encoding. */
    QVBoxLayout *page = settings_->addPage(ui::fluxIcon(QStringLiteral("encode")), flux_text("FluxEncoder.SettingsEncoding"),
                                           flux_text("FluxEncoder.SettingsEncodingAbout"));
    SettingsWindow::add_heading(page, flux_text("FluxEncoder.SettingsNewItems"));
    auto *choices = new QButtonGroup(settings_);
    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    QLabel *about = nullptr;
    const auto choice = [&](const char *text, int id) {
        auto *button = new QPushButton(flux_text(text), settings_);
        button->setProperty("fluxRole", QStringLiteral("choice"));
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setFixedHeight(32);
        choices->addButton(button, id);
        row->addWidget(button, 1);
    };
    choice("FluxEncoder.SettingsAutomatic", 0);
    choice("FluxEncoder.SettingsSoftware", 1);
    page->addLayout(row);
    about = SettingsWindow::add_hint(page, QString());
    const auto describe = [about](int id) {
        about->setText(flux_text(id ? "FluxEncoder.SettingsSoftwareHint" : "FluxEncoder.SettingsAutomaticHint"));
    };
    const int chosen = store().value(QStringLiteral("encoding/newItems")).toString() == QStringLiteral("software") ? 1 : 0;
    choices->button(chosen)->setChecked(true);
    describe(chosen);
    connect(choices, &QButtonGroup::idClicked, this, [describe](int id) {
        store().setValue(QStringLiteral("encoding/newItems"), id ? QStringLiteral("software") : QStringLiteral("auto"));
        store().sync();
        describe(id);
    });
    auto *fallback = new FluxSwitch(flux_text("FluxEncoder.UseSoftwareEncodingIfHardwareFails"), settings_);
    fallback->setChecked(store().value(QStringLiteral("encoding/softwareFallback"), true).toBool());
    connect(fallback, &FluxSwitch::toggled, this, [](bool on) {
        store().setValue(QStringLiteral("encoding/softwareFallback"), on);
        store().sync();
    });
    SettingsWindow::add_switch(page, fallback, flux_text("FluxEncoder.SettingsFallbackHint"));
    page->addStretch(1);

    /* The same list as the dock's: one model, one selection. */
    page = settings_->addPage(ui::fluxIcon(QStringLiteral("eye")), flux_text("FluxEncoder.WatchFolders"),
                              flux_text("FluxEncoder.SettingsWatchAbout"));
    auto *folders = new QListView(settings_);
    folders->setModel(watchFolders_->model());
    folders->setSelectionModel(watchFolders_->selectionModel());
    folders->setEditTriggers(QAbstractItemView::NoEditTriggers);
    page->addWidget(folders, 1);
    auto *actions = new QHBoxLayout;
    actions->setSpacing(8);
    auto *add = new QPushButton(ui::fluxIcon(QStringLiteral("folder-plus")), flux_text("FluxEncoder.AddFolder"), settings_);
    auto *remove = new QPushButton(ui::fluxIcon(QStringLiteral("remove")), flux_text("FluxEncoder.Remove"), settings_);
    for (QPushButton *button : {add, remove}) {
        button->setAutoDefault(false);
        actions->addWidget(button);
    }
    actions->addStretch(1);
    page->addLayout(actions);
    connect(add, &QPushButton::clicked, this, &MainWindow::addWatchFolder);
    connect(remove, &QPushButton::clicked, this, &MainWindow::removeWatchFolder);
    const auto selected = [this, remove]() { remove->setEnabled(watchFolders_->selectionModel()->hasSelection()); };
    connect(watchFolders_->selectionModel(), &QItemSelectionModel::selectionChanged, remove, selected);
    selected();

    page = settings_->addPage(ui::fluxIcon(QStringLiteral("layout")), flux_text("FluxEncoder.SettingsInterface"),
                              flux_text("FluxEncoder.SettingsInterfaceAbout"));
    page->addWidget(workspace::make_rule(settings_));
    auto *lock = new FluxSwitch(flux_text("FluxEncoder.LockDocks"), settings_);
    lock->setChecked(lockDocksAction_->isChecked());
    connect(lock, &FluxSwitch::toggled, lockDocksAction_, &QAction::setChecked);
    connect(lockDocksAction_, &QAction::changed, lock, [this, lock]() { lock->setChecked(lockDocksAction_->isChecked()); });
    SettingsWindow::add_switch(page, lock, flux_text("FluxEncoder.SettingsLockHint"));
    auto *reset = new QPushButton(flux_text("FluxEncoder.SettingsReset"), settings_);
    reset->setAutoDefault(false);
    connect(reset, &QPushButton::clicked, this, &MainWindow::resetWorkspace);
    SettingsWindow::add_field(page, flux_text("FluxEncoder.SettingsResetLabel"), reset, {}, 160);
    page->addStretch(1);

    page = settings_->addPage(ui::fluxIcon(QStringLiteral("database")), flux_text("FluxEncoder.SettingsComponents"),
                              flux_text("FluxEncoder.SettingsComponentsAbout"));
    SettingsWindow::add_heading(page, QStringLiteral("FFmpeg"));
    capabilityLabel_ = new QLabel(flux_text("FluxEncoder.DetectingFFmpegAndGPUCapabilities"), settings_);
    capabilityLabel_->setWordWrap(true);
    page->addWidget(capabilityLabel_);
    SettingsWindow::add_heading(page, flux_text("FluxEncoder.SettingsProviders"));
    providersList_ = new QVBoxLayout;
    providersList_->setSpacing(10);
    page->addLayout(providersList_);
    page->addStretch(1);

    page = settings_->addPage(ui::fluxIcon(QStringLiteral("app-window")), flux_text("FluxEncoder.SettingsAbout"));
    auto *brand = new QHBoxLayout;
    brand->setSpacing(14);
    auto *picture = new QLabel(settings_);
    picture->setPixmap(ui::fluxEncoderIcon().pixmap(QSize(48, 48), devicePixelRatioF()));
    brand->addWidget(picture);
    auto *names = new QVBoxLayout;
    names->setSpacing(2);
    names->addWidget(workspace::make_label(QStringLiteral("Flux Encoder"), "brand", settings_));
    names->addWidget(workspace::make_label(flux_text("FluxEncoder.SettingsVersion")
        .arg(QStringLiteral(FLUX_ENCODER_VERSION)), "hint", settings_));
    brand->addLayout(names, 1);
    page->addLayout(brand);
    auto *more = new QPushButton(flux_text("FluxEncoder.AboutFluxEncoder"), settings_);
    more->setAutoDefault(false);
    connect(more, &QPushButton::clicked, this, [this]() { ui::showFluxEncoderAbout(settings_); });
    page->addWidget(more, 0, Qt::AlignLeft);
    page->addStretch(1);
}

void MainWindow::fillProviders()
{
    while (QLayoutItem *item = providersList_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    const auto providers = providerCatalog_ ? providerCatalog_->providers() : QList<ProviderManifest>();
    for (const ProviderManifest &provider : providers) {
        auto *text = new QLabel(QStringLiteral("<b>%1</b> %2<br><span style='color:%3'>%4</span>")
            .arg(provider.name.toHtmlEscaped(), provider.version.toHtmlEscaped(),
                 theme::workspace_color(provider.usable ? "@success_text" : "@warning_text", theme::kEncoderAccent).name(),
                 (provider.usable ? flux_text("FluxEncoder.SettingsAvailable") : provider.unavailableReason).toHtmlEscaped()), settings_);
        text->setWordWrap(true);
        providersList_->addWidget(text);
    }
    if (providers.isEmpty())
        providersList_->addWidget(workspace::make_label(flux_text("FluxEncoder.SettingsNoProviders"), "hint", settings_));
}

} // namespace flux
