#include "standalone-welcome-screen.h"
#include "flux-theme-tokens.h"
#include "flux-workspace-widgets.h"
#include "title-localization.h"

#include "build-info.h"

#include "recent-projects.h"
#include "title-assets.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QIcon>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QSettings>
#include <QScreen>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

namespace fxm::editor {
namespace {

constexpr auto kMainWindowGroup = "StandaloneMainWindow";
constexpr auto kMainWindowGeometryKey = "geometry";
constexpr auto kMainWindowScreenKey = "screen";
constexpr auto kMainWindowScreenOffsetKey = "screenOffset";
constexpr auto kMainWindowNormalSizeKey = "normalSize";
constexpr auto kMainWindowMaximizedKey = "maximized";
constexpr auto kMainWindowFullScreenKey = "fullScreen";

QPushButton *make_side_button(const char *icon, const QString &text, const char *role, QWidget *parent)
{
    auto *button = new QPushButton(
        QLatin1String(role) == QLatin1String("primary") ? fxm_icon(icon, Qt::white) : fxm_icon(icon), text, parent);
    button->setProperty("fluxRole", QString::fromLatin1(role));
    button->setFixedHeight(36);
    button->setIconSize(QSize(16, 16));
    button->setFocusPolicy(Qt::NoFocus);
    return button;
}

enum ProjectRole { ProjectPath = Qt::UserRole, ProjectFolder, ProjectOpened };

/* A project: its picture, its name, its folder and when it was open. */
class ProjectRowDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return QSize(200, 62); }
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        namespace theme = flux::theme;
        const auto color = [](const char *token) { return theme::workspace_color(token, theme::kMotionAccent); };
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        const QRect row = option.rect.adjusted(0, 1, -8, -1);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        if (hovered || (option.state.testFlag(QStyle::State_Selected) && option.state.testFlag(QStyle::State_HasFocus))) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color(hovered ? "@hover" : "@selection"));
            painter->drawRoundedRect(row, 6, 6);
        }
        const QRect frame(row.left() + 6, row.top() + 4, (row.height() - 8) * 16 / 9, row.height() - 8);
        QPainterPath clip;
        clip.addRoundedRect(frame, 3, 3);
        painter->fillPath(clip, color("@input"));
        const QPixmap picture = index.data(Qt::DecorationRole).value<QPixmap>();
        if (!picture.isNull()) {
            painter->save();
            painter->setClipPath(clip);
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            QRect drawn(QPoint(), picture.size().scaled(frame.size(), Qt::KeepAspectRatio));
            drawn.moveCenter(frame.center());
            painter->drawPixmap(drawn, picture);
            painter->restore();
        } else {
            QRect icon(0, 0, 18, 18);
            icon.moveCenter(frame.center());
            fxm_icon("graphic.svg").paint(painter, icon);
        }
        const int left = frame.right() + 13;
        const int width = std::max(0, row.right() - 10 - left);
        const int opened = std::min(130, width / 4);
        const int name = (width - opened - 24) * 220 / 600;
        const auto text = [&](int x, int w, const QString &value, const char *token, int pixels, Qt::Alignment side,
                              Qt::TextElideMode elide) {
            QFont font = option.font;
            font.setPixelSize(pixels);
            painter->setFont(font);
            painter->setPen(color(token));
            painter->drawText(QRect(x, row.top(), w, row.height()), side | Qt::AlignVCenter,
                              QFontMetrics(font).elidedText(value, elide, w));
        };
        text(left, name, index.data(Qt::DisplayRole).toString(), "@bright", 12, Qt::AlignLeft, Qt::ElideRight);
        text(left + name + 12, width - name - opened - 24, index.data(ProjectFolder).toString(), "@muted", 11,
             Qt::AlignLeft, Qt::ElideMiddle);
        text(left + width - opened, opened, index.data(ProjectOpened).toString(), "@muted", 11, Qt::AlignRight,
             Qt::ElideRight);
        painter->restore();
    }
};

} // namespace

StandaloneWelcomeScreen::StandaloneWelcomeScreen(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("FluxMotionWelcomePopup"));
    setAttribute(Qt::WA_StyledBackground, true);
    using flux::workspace::make_label;
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *sidebar = new QFrame(this);
    sidebar->setObjectName(QStringLiteral("welcomeSidebar"));
    sidebar->setFixedWidth(260);
    auto *actions = new QVBoxLayout(sidebar);
    actions->setContentsMargins(20, 20, 20, 20);
    actions->setSpacing(8);
    auto *brand_row = new QHBoxLayout;
    brand_row->setSpacing(12);
    auto *brand_logo = new QLabel(sidebar);
    brand_logo->setObjectName(QStringLiteral("welcomeBrandLogo"));
    brand_logo->setFixedSize(40, 40);
    brand_logo->setAccessibleName(fxm_tr("OBSTitles.FluxMotionLogo"));
    brand_logo->setPixmap(fxm_brand_icon().pixmap(QSize(40, 40), devicePixelRatioF()));
    auto *brand = new QLabel(fxm_tr("OBSTitles.DockName"), sidebar);
    brand->setObjectName(QStringLiteral("welcomeBrand"));
    brand_row->addWidget(brand_logo);
    brand_row->addWidget(brand, 1);

    auto *create_button = make_side_button("add.svg", fxm_tr("OBSTitles.NewProject"), "primary", sidebar);
    auto *open_button = make_side_button("folder-open.svg", fxm_tr("OBSTitles.OpenProjectEllipsis"), "", sidebar);
    auto *settings_button = make_side_button("settings.svg", fxm_tr("OBSTitles.Settings"), "", sidebar);
    settings_button->setObjectName(QStringLiteral("welcomeSettings"));
    actions->addLayout(brand_row);
    actions->addSpacing(20);
    actions->addWidget(create_button);
    actions->addWidget(open_button);
    actions->addStretch(1);
    actions->addWidget(settings_button);

    auto *project_area = new QWidget(this);
    project_area->setObjectName(QStringLiteral("welcomeContent"));
    auto *projects = new QVBoxLayout(project_area);
    projects->setContentsMargins(20, 20, 12, 20);
    projects->setSpacing(14);
    auto *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 8, 0);
    head->addWidget(make_label(fxm_tr("OBSTitles.RecentProjects"), "title", project_area), 1);
    search_edit_ = new QLineEdit(project_area);
    search_edit_->setPlaceholderText(fxm_tr("OBSTitles.SearchProjectsPlaceholder"));
    search_edit_->setClearButtonEnabled(true);
    search_edit_->setFixedWidth(260);
    head->addWidget(search_edit_);
    project_list_ = new QListWidget(project_area);
    project_list_->setObjectName(QStringLiteral("welcomeProjectList"));
    project_list_->setItemDelegate(new ProjectRowDelegate(project_list_));
    project_list_->setMouseTracking(true);
    project_list_->setCursor(Qt::PointingHandCursor);
    project_list_->setUniformItemSizes(true);
    project_list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    project_list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    project_list_->setContextMenuPolicy(Qt::CustomContextMenu);
    empty_label_ = make_label(QString(), "hint", project_area);
    empty_label_->setAlignment(Qt::AlignCenter);
    empty_label_->setWordWrap(true);

    projects->addLayout(head);
    projects->addWidget(project_list_, 1);
    projects->addWidget(empty_label_, 1);
    root->addWidget(sidebar);
    root->addWidget(project_area, 1);
    setFocusProxy(project_list_);

    setStyleSheet(flux::theme::apply_workspace_tokens(QStringLiteral(
        "#FluxMotionWelcomePopup { background: @gutter; }"
        "#welcomeSidebar { background: @window; border: none; border-right: 1px solid @border; }"
        "#welcomeContent, #welcomeBrandLogo { background: transparent; }"
        "#welcomeBrand { color: @bright; font-size: 19px; font-weight: 700; }"
        "#welcomeSettings { background: transparent; }"
        "#welcomeSettings:hover { background: @hover; }"
        "#welcomeProjectList { background: transparent; border: none; padding: 0; outline: 0; }"),
        flux::theme::kMotionAccent));

    connect(create_button, &QPushButton::clicked, this, [this]() {
        if (create_project_handler_)
            create_project_handler_();
    });
    connect(open_button, &QPushButton::clicked, this, [this]() {
        if (open_project_handler_)
            open_project_handler_(QString());
    });
    connect(settings_button, &QPushButton::clicked, this, [this]() {
        if (settings_handler_)
            settings_handler_();
    });
    connect(project_list_, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { openProject(item); });
    for (QWidget *from : {static_cast<QWidget *>(project_list_), static_cast<QWidget *>(search_edit_)})
        for (const int key : {Qt::Key_Return, Qt::Key_Enter})
            connect(new QShortcut(QKeySequence(key), from, nullptr, nullptr, Qt::WidgetShortcut),
                    &QShortcut::activated, this, [this]() { openProject(project_list_->currentItem()); });
    connect(project_list_, &QWidget::customContextMenuRequested, this, [this](const QPoint &at) {
        const QListWidgetItem *item = project_list_->itemAt(at);
        if (!item)
            return;
        const QString path = item->data(ProjectPath).toString();
        QMenu menu(this);
        QAction *open = menu.addAction(fxm_icon("folder-open.svg"), fxm_tr("OBSTitles.Open"));
        QAction *show = menu.addAction(fxm_icon("folder.svg"), fxm_tr("OBSTitles.ShowProjectInFolder"));
        menu.addSeparator();
        QAction *remove = menu.addAction(fxm_icon("x.svg"), fxm_tr("OBSTitles.RemoveFromList"));
        const QAction *chosen = menu.exec(project_list_->viewport()->mapToGlobal(at));
        if (chosen == open) {
            if (open_project_handler_)
                open_project_handler_(path);
        } else if (chosen == show) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
        } else if (chosen == remove) {
            RecentProjects::remove(path);
            projects_.erase(std::remove_if(projects_.begin(), projects_.end(),
                                           [&path](const WelcomeProject &project) { return project.full_path == path; }),
                            projects_.end());
            rebuildProjectList();
        }
    });
    connect(search_edit_, &QLineEdit::textChanged, this,
            [this]() { rebuildProjectList(); });

    rebuildProjectList();
}

StandaloneApplicationWindow::StandaloneApplicationWindow(QWidget *parent)
    : QMainWindow(parent, Qt::Window), pages_(new QStackedWidget(this))
{
    fxm_apply_brand_icon(this);
    setObjectName(QStringLiteral("FluxMotionStandaloneMainWindow"));
    setWindowTitle(fxm_tr("OBSTitles.DockName") + QStringLiteral(" — " FXM_TITLEBAR_DISPLAY));
    resize(1280, 760);
    setMinimumSize(900, 600);
    pages_->setContentsMargins(0, 0, 0, 0);
    home_backdrop_ = new QWidget(pages_);
    home_backdrop_->setObjectName(QStringLiteral("FluxMotionWelcomeBackdrop"));
    home_backdrop_->setStyleSheet(flux::theme::apply_workspace_tokens(QStringLiteral(
        "#FluxMotionWelcomeBackdrop { background: @gutter; }"), flux::theme::kMotionAccent));
    pages_->addWidget(home_backdrop_);
    setCentralWidget(pages_);
    restoreWindowPlacement();
}

void StandaloneApplicationWindow::showHome(QWidget *home)
{
    if (!home)
        return;
    if (home_ && home_ != home)
        home_->hide();
    home_ = home;
    if (home_->parentWidget() != pages_)
        home_->setParent(pages_);
    pages_->setCurrentWidget(home_backdrop_);
    layoutWelcomePopup();
    home_->show();
    home_->raise();
    home_->setFocus(Qt::OtherFocusReason);
    setWindowTitle(fxm_tr("OBSTitles.FluxMotionHome") + QStringLiteral(" — " FXM_TITLEBAR_DISPLAY));
}

void StandaloneApplicationWindow::showEditor(QWidget *editor,
                                             const QString &project_name)
{
    if (!editor)
        return;
    if (home_)
        home_->hide();
    editor_ = editor;
    if (pages_->indexOf(editor) < 0)
        pages_->addWidget(editor);
    pages_->setCurrentWidget(editor);
    editor->show();
    setWindowTitle(project_name.trimmed().isEmpty()
        ? fxm_tr("OBSTitles.DockName") + QStringLiteral(" — " FXM_TITLEBAR_DISPLAY)
        : QStringLiteral("%1 — Flux Motion").arg(project_name) + QStringLiteral(" — " FXM_TITLEBAR_DISPLAY));
}

void StandaloneApplicationWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    layoutWelcomePopup();
}

void StandaloneApplicationWindow::layoutWelcomePopup()
{
    if (!home_ || !pages_)
        return;
    home_->setGeometry(pages_->rect());
}

void StandaloneApplicationWindow::closeEvent(QCloseEvent *event)
{
    if (editor_ && editor_->isVisible() && !editor_->close()) {
        event->ignore();
        return;
    }
    saveWindowPlacement();
    QMainWindow::closeEvent(event);
}

void StandaloneApplicationWindow::restoreWindowPlacement()
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    settings.beginGroup(QString::fromUtf8(kMainWindowGroup));
    const QByteArray saved_geometry =
        settings.value(QString::fromUtf8(kMainWindowGeometryKey)).toByteArray();
    const QString screen_name =
        settings.value(QString::fromUtf8(kMainWindowScreenKey)).toString();
    const QPoint screen_offset =
        settings.value(QString::fromUtf8(kMainWindowScreenOffsetKey)).toPoint();
    const QSize normal_size =
        settings.value(QString::fromUtf8(kMainWindowNormalSizeKey)).toSize();
    const bool maximized =
        settings.value(QString::fromUtf8(kMainWindowMaximizedKey), false).toBool();
    const bool full_screen =
        settings.value(QString::fromUtf8(kMainWindowFullScreenKey), false).toBool();
    settings.endGroup();

    if (!saved_geometry.isEmpty())
        restoreGeometry(saved_geometry);

    QScreen *target_screen = nullptr;
    for (QScreen *candidate : QGuiApplication::screens()) {
        if (candidate && candidate->name() == screen_name) {
            target_screen = candidate;
            break;
        }
    }
    if (!target_screen)
        target_screen = QGuiApplication::primaryScreen();

    if (target_screen && normal_size.isValid() && !normal_size.isEmpty()) {
        const QRect available = target_screen->availableGeometry();
        const QSize restored_size(
            std::clamp(normal_size.width(),
                       std::min(minimumWidth(), available.width()),
                       available.width()),
            std::clamp(normal_size.height(),
                       std::min(minimumHeight(), available.height()),
                       available.height()));
        const int maximum_x = available.right() - restored_size.width() + 1;
        const int maximum_y = available.bottom() - restored_size.height() + 1;
        const QPoint requested = available.topLeft() + screen_offset;
        const QPoint restored_position(
            std::clamp(requested.x(), available.left(), maximum_x),
            std::clamp(requested.y(), available.top(), maximum_y));
        setGeometry(QRect(restored_position, restored_size));
    } else {
        bool on_screen = false;
        for (QScreen *screen : QGuiApplication::screens()) {
            if (screen && screen->availableGeometry().intersects(frameGeometry())) {
                on_screen = true;
                break;
            }
        }
        if (!on_screen && target_screen) {
            const QRect available = target_screen->availableGeometry();
            move(available.center() - rect().center());
        }
    }

    if (full_screen)
        setWindowState(windowState() | Qt::WindowFullScreen);
    else if (maximized)
        setWindowState(windowState() | Qt::WindowMaximized);
}

void StandaloneApplicationWindow::saveWindowPlacement() const
{
    QScreen *current_screen = nullptr;
    if (windowHandle())
        current_screen = windowHandle()->screen();
    if (!current_screen)
        current_screen = QGuiApplication::screenAt(frameGeometry().center());
    if (!current_screen)
        current_screen = QGuiApplication::primaryScreen();

    const QRect normal = (isMaximized() || isFullScreen())
        ? normalGeometry() : geometry();
    const QPoint offset = current_screen
        ? normal.topLeft() - current_screen->availableGeometry().topLeft()
        : normal.topLeft();

    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    settings.beginGroup(QString::fromUtf8(kMainWindowGroup));
    settings.setValue(QString::fromUtf8(kMainWindowGeometryKey), saveGeometry());
    settings.setValue(QString::fromUtf8(kMainWindowScreenKey),
                      current_screen ? current_screen->name() : QString());
    settings.setValue(QString::fromUtf8(kMainWindowScreenOffsetKey), offset);
    settings.setValue(QString::fromUtf8(kMainWindowNormalSizeKey), normal.size());
    settings.setValue(QString::fromUtf8(kMainWindowMaximizedKey), isMaximized());
    settings.setValue(QString::fromUtf8(kMainWindowFullScreenKey), isFullScreen());
    settings.endGroup();
    settings.sync();
}

void StandaloneWelcomeScreen::setProjects(
    std::vector<WelcomeProject> projects)
{
    projects_ = std::move(projects);
    rebuildProjectList();
}

void StandaloneWelcomeScreen::setCreateProjectHandler(
    std::function<void()> handler)
{
    create_project_handler_ = std::move(handler);
}

void StandaloneWelcomeScreen::setOpenProjectHandler(
    std::function<void(const QString &)> handler)
{
    open_project_handler_ = std::move(handler);
}

void StandaloneWelcomeScreen::recordProjectOpened(
    const QString &project_path, const QString &project_name,
    const QByteArray &thumbnail_png_base64)
{
    RecentProjects::recordOpened(project_path, project_name,
                                 thumbnail_png_base64);
}

void StandaloneWelcomeScreen::setSettingsHandler(std::function<void()> handler)
{
    settings_handler_ = std::move(handler);
}

void StandaloneWelcomeScreen::rebuildProjectList()
{
    const QString current = project_list_->currentItem()
        ? project_list_->currentItem()->data(ProjectPath).toString() : QString();
    const QString query = search_edit_->text().trimmed();
    project_list_->clear();

    /* Those that are still in the list of recent projects. With a search, those
     * that have it in their name come before those that have it in the folder. */
    std::vector<const WelcomeProject *> named, others;
    for (const RecentProject &recent : RecentProjects::entries()) {
        const auto found = std::find_if(
            projects_.begin(), projects_.end(), [&recent](const WelcomeProject &project) {
                return project.full_path.compare(recent.path, Qt::CaseInsensitive) == 0;
            });
        if (found == projects_.end())
            continue;
        if (found->name.contains(query, Qt::CaseInsensitive))
            named.push_back(&*found);
        else if (found->full_path.contains(query, Qt::CaseInsensitive))
            others.push_back(&*found);
    }
    named.insert(named.end(), others.begin(), others.end());

    for (const WelcomeProject *project : named) {
        auto *item = new QListWidgetItem(project->name, project_list_);
        item->setData(ProjectPath, project->full_path);
        item->setData(ProjectFolder, QDir::toNativeSeparators(QFileInfo(project->full_path).absolutePath()));
        item->setData(ProjectOpened, project->last_opened.isValid()
            ? QLocale().toString(project->last_opened, QLocale::ShortFormat) : QString());
        item->setToolTip(project->full_path);
        QPixmap thumbnail;
        if (!project->thumbnail_png_base64.isEmpty() &&
            thumbnail.loadFromData(QByteArray::fromBase64(project->thumbnail_png_base64), "PNG"))
            item->setData(Qt::DecorationRole, thumbnail);
        if (project->full_path == current)
            project_list_->setCurrentItem(item);
    }

    const bool empty = project_list_->count() == 0;
    project_list_->setVisible(!empty);
    search_edit_->setVisible(!projects_.empty());
    empty_label_->setVisible(empty);
    empty_label_->setText(fxm_tr(query.isEmpty() ? "OBSTitles.RecentProjectsEmpty"
                                                 : "OBSTitles.RecentProjectsNotFound"));
    if (!empty && !project_list_->currentItem())
        project_list_->setCurrentRow(0);
}

void StandaloneWelcomeScreen::openProject(const QListWidgetItem *item)
{
    /* A double click is two clicks: the second must not open it again. */
    if (!item || !open_project_handler_ || opening_)
        return;
    opening_ = true;
    const QString path = item->data(ProjectPath).toString();
    if (!path.isEmpty())
        open_project_handler_(path);
    opening_ = false;
}

} // namespace fxm::editor
