#include "theme-manager.h"

#include "app-settings.h"
#include "workspace.h"

#include <QColor>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStyleHints>
#include <QSvgRenderer>
#include <QUrl>
#include <QWindow>
#include <QtQml/qqmlengine.h>

#include <algorithm>
#include <tuple>
#include <utility>

#include <windows.h>
#include <dwmapi.h>

namespace {

ThemeManager *g_themes = nullptr;
double g_startupScale = 1.0;
bool g_scaleFromEnvironment = false;

const QString kUserPrefix = QStringLiteral("user:");
const QStringList kBuiltin = {QStringLiteral("dark"), QStringLiteral("light")};

double clamped(const QJsonValue &value, double low, double high, double fallback)
{
    return value.isDouble() ? std::clamp(value.toDouble(), low, high) : fallback;
}

/* The scales Settings offers; anything in between is kept as it is. */
constexpr double kMinScale = 0.5;
constexpr double kMaxScale = 3.0;

} // namespace

ThemeManager *ThemeManager::instance()
{
    if (!g_themes)
        g_themes = new ThemeManager;
    return g_themes;
}

ThemeManager *ThemeManager::create(QQmlEngine *, QJSEngine *)
{
    ThemeManager *themes = instance();
    QJSEngine::setObjectOwnership(themes, QJSEngine::CppOwnership);
    return themes;
}

void ThemeManager::applyStartupScale()
{
    if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        g_scaleFromEnvironment = true;
        bool ok = false;
        const double factor = qEnvironmentVariable("QT_SCALE_FACTOR").toDouble(&ok);
        g_startupScale = ok && factor > 0 ? factor : 1.0;
        return;
    }
    QFile file(Workspace::dataRootPath() + QStringLiteral("/settings.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const double scale = clamped(QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("uiScale")),
                                 kMinScale, kMaxScale, 1.0);
    if (qFuzzyCompare(scale, 1.0))
        return;
    g_startupScale = scale;
    qputenv("QT_SCALE_FACTOR", QByteArray::number(scale, 'g', 4));
}

ThemeManager::ThemeManager()
{
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(250);
    connect(&m_reloadTimer, &QTimer::timeout, this, &ThemeManager::reload);

    QDir().mkpath(folder());
    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_reloadTimer.start(); });
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_reloadTimer.start(); });

    /* System follows Windows' light or dark setting. */
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (!m_applying && m_selected == QLatin1String("system"))
            resolve();
    });

    QGuiApplication::instance()->installEventFilter(this);

    const QString chosen = AppSettings::instance()->value(QStringLiteral("theme")).toString();
    m_selected = chosen.isEmpty() ? QStringLiteral("dark") : chosen;
    scan();
    resolve();
}

QString ThemeManager::folder() const
{
    return Workspace::instance()->dataRoot() + QStringLiteral("/themes");
}

double ThemeManager::uiScale() const
{
    return std::clamp(AppSettings::instance()->value(QStringLiteral("uiScale")).toDouble(), kMinScale, kMaxScale);
}

double ThemeManager::startupScale() const
{
    return g_startupScale;
}

bool ThemeManager::scaleFromEnvironment() const
{
    return g_scaleFromEnvironment;
}

ThemeManager::IconSpec ThemeManager::iconSpec() const
{
    QMutexLocker lock(&m_iconMutex);
    return m_icons;
}

void ThemeManager::select(const QString &id)
{
    if (id.isEmpty())
        return;
    AppSettings::instance()->setValue(QStringLiteral("theme"), id);
    if (id == m_selected)
        return;
    m_selected = id;
    resolve();
}

QString ThemeManager::badgeMode() const
{
    return AppSettings::instance()->value(QStringLiteral("dockBadgeMode")).toString() == QLatin1String("hidden")
               ? QStringLiteral("hidden")
               : QStringLiteral("always");
}

QString ThemeManager::badgeCorner() const
{
    const QString corner = AppSettings::instance()->value(QStringLiteral("dockBadgeCorner")).toString();
    static const QStringList corners{QStringLiteral("topLeft"), QStringLiteral("bottomLeft"),
                                     QStringLiteral("bottomRight")};
    return corners.contains(corner) ? corner : QStringLiteral("topRight");
}

void ThemeManager::setBadgeMode(const QString &mode)
{
    if (mode == badgeMode())
        return;
    AppSettings::instance()->setValue(QStringLiteral("dockBadgeMode"), mode);
    emit badgesChanged();
}

void ThemeManager::setBadgeCorner(const QString &corner)
{
    if (corner == badgeCorner())
        return;
    AppSettings::instance()->setValue(QStringLiteral("dockBadgeCorner"), corner);
    emit badgesChanged();
}

void ThemeManager::setUiScale(double scale)
{
    scale = std::clamp(scale, kMinScale, kMaxScale);
    if (qFuzzyCompare(scale, uiScale()))
        return;
    AppSettings::instance()->setValue(QStringLiteral("uiScale"), scale);
    emit uiScaleChanged();
}

void ThemeManager::reload()
{
    scan();
    resolve();
}

void ThemeManager::openFolder() const
{
    QDir().mkpath(folder());
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder()));
}

QString ThemeManager::filePathOf(const QString &id) const
{
    if (kBuiltin.contains(id))
        return QStringLiteral(":/themes/%1.json").arg(id);
    if (!id.startsWith(kUserPrefix))
        return {};
    const QString name = id.mid(kUserPrefix.size());
    if (name.isEmpty() || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) || name.contains(QStringLiteral("..")))
        return {};
    const QString single = folder() + QLatin1Char('/') + name + QStringLiteral(".json");
    if (QFileInfo::exists(single))
        return single;
    const QString inFolder = folder() + QLatin1Char('/') + name + QStringLiteral("/theme.json");
    return QFileInfo::exists(inFolder) ? inFolder : QString();
}

void ThemeManager::scan()
{
    QVariantList list;
    list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("system")},
                            {QStringLiteral("name"), tr("System")},
                            {QStringLiteral("builtin"), true}});
    list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("dark")},
                            {QStringLiteral("name"), tr("Dark")},
                            {QStringLiteral("builtin"), true}});
    list.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("light")},
                            {QStringLiteral("name"), tr("Light")},
                            {QStringLiteral("builtin"), true}});

    const QDir dir(folder());
    QStringList ids;
    for (const QFileInfo &info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name))
        ids.append(kUserPrefix + info.completeBaseName());
    for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (QFileInfo::exists(info.absoluteFilePath() + QStringLiteral("/theme.json")) &&
            !ids.contains(kUserPrefix + info.fileName()))
            ids.append(kUserPrefix + info.fileName());
    }
    QStringList watched{dir.absolutePath()};
    for (const QString &id : ids) {
        const QString path = filePathOf(id);
        watched.append(path);
        QFile file(path);
        QString name = id.mid(kUserPrefix.size());
        if (file.open(QIODevice::ReadOnly)) {
            const QString own = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("name")).toString();
            if (!own.trimmed().isEmpty())
                name = own.trimmed();
        }
        list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("builtin"), false}});
    }

    /* Editors that save by replacing the file drop it from the watcher: watch
     * everything again. */
    if (!m_watcher->files().isEmpty())
        m_watcher->removePaths(m_watcher->files());
    if (!m_watcher->directories().isEmpty())
        m_watcher->removePaths(m_watcher->directories());
    m_watcher->addPaths(watched);

    if (list != m_themes) {
        m_themes = list;
        emit themesChanged();
    }
}

QJsonObject ThemeManager::sourceOf(const QString &id, QString *error) const
{
    const QString path = filePathOf(id);
    if (path.isEmpty()) {
        *error = tr("There is no theme “%1”.").arg(id.startsWith(kUserPrefix) ? id.mid(kUserPrefix.size()) : id);
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = tr("%1 cannot be read.").arg(QDir::toNativeSeparators(path));
        return {};
    }
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        *error = tr("%1: %2 (at character %3).")
                     .arg(QFileInfo(path).fileName(), parse.errorString())
                     .arg(parse.offset);
        return {};
    }
    QJsonObject object = document.object();
    object.insert(QStringLiteral("__dir"), QFileInfo(path).absolutePath());
    return object;
}

QJsonObject ThemeManager::merged(const QString &id, int depth, QStringList *iconFolders, QString *error) const
{
    if (depth > 8) {
        *error = tr("The themes extend one another in a circle.");
        return {};
    }
    const QJsonObject own = sourceOf(id, error);
    if (own.isEmpty())
        return {};
    QString base = own.value(QStringLiteral("extends")).toString();
    if (base.isEmpty() && id != QLatin1String("dark"))
        base = QStringLiteral("dark");
    if (base == QLatin1String("system"))
        base = QStringLiteral("dark");

    QJsonObject result;
    if (!base.isEmpty()) {
        result = merged(base, depth + 1, iconFolders, error);
        if (result.isEmpty())
            return {};
    }
    QStringList problems;

    /* Colours: only valid ones replace those of the base. */
    QJsonObject colors = result.value(QStringLiteral("colors")).toObject();
    const QJsonObject ownColors = own.value(QStringLiteral("colors")).toObject();
    for (auto it = ownColors.begin(); it != ownColors.end(); ++it) {
        const QColor color = QColor::fromString(it.value().toString());
        if (color.isValid())
            colors.insert(it.key(), it.value().toString());
        else
            problems.append(tr("“%1” is not a colour (%2)").arg(it.value().toString(), it.key()));
    }
    result.insert(QStringLiteral("colors"), colors);

    /* Fonts, shape and icons: values of the right kind, within reason. */
    const auto mergeGroup = [&](const QString &group, const QStringList &strings,
                                const QList<std::tuple<QString, double, double>> &numbers) {
        QJsonObject values = result.value(group).toObject();
        const QJsonObject ownValues = own.value(group).toObject();
        for (const QString &key : strings) {
            if (ownValues.value(key).isString())
                values.insert(key, ownValues.value(key).toString().trimmed());
        }
        for (const auto &[key, low, high] : numbers) {
            const QJsonValue value = ownValues.value(key);
            if (value.isUndefined())
                continue;
            if (!value.isDouble())
                problems.append(tr("%1.%2 is not a number").arg(group, key));
            else
                values.insert(key, std::clamp(value.toDouble(), low, high));
        }
        result.insert(group, values);
    };
    mergeGroup(QStringLiteral("fonts"), {QStringLiteral("family"), QStringLiteral("mono")},
               {{QStringLiteral("size"), 8, 32}, {QStringLiteral("small"), 7, 30},
                {QStringLiteral("tiny"), 6, 28}, {QStringLiteral("title"), 8, 40}});
    mergeGroup(QStringLiteral("shape"), {},
               {{QStringLiteral("roundness"), 0, 4}, {QStringLiteral("radius"), 0, 24},
                {QStringLiteral("menuRadius"), 0, 24}, {QStringLiteral("relief"), 0, 1}});
    mergeGroup(QStringLiteral("icons"), {}, {{QStringLiteral("stroke"), 0.5, 3}});

    const QString iconFolder = own.value(QStringLiteral("icons")).toObject().value(QStringLiteral("folder")).toString();
    if (!iconFolder.isEmpty() && !own.value(QStringLiteral("__dir")).toString().startsWith(QLatin1Char(':'))) {
        const QString path = QDir(own.value(QStringLiteral("__dir")).toString()).absoluteFilePath(iconFolder);
        if (QFileInfo(path).isDir())
            iconFolders->prepend(QDir::cleanPath(path));
        else
            problems.append(tr("the icon folder “%1” is not there").arg(iconFolder));
    }

    if (own.contains(QStringLiteral("dark")))
        result.insert(QStringLiteral("dark"), own.value(QStringLiteral("dark")).toBool());
    result.insert(QStringLiteral("name"), own.value(QStringLiteral("name")).toString());
    if (!problems.isEmpty() && error->isEmpty())
        *error = tr("%1: %2.").arg(own.value(QStringLiteral("name")).toString(id), problems.join(QStringLiteral("; ")));
    return result;
}

void ThemeManager::resolve()
{
    QString id = m_selected;
    if (id == QLatin1String("system")) {
        /* What Windows uses, not what was last set here. */
        m_applying = true;
        QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Unknown);
        m_applying = false;
        id = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light ? QStringLiteral("light")
                                                                                     : QStringLiteral("dark");
    }
    QString error;
    QStringList iconFolders;
    QJsonObject theme = merged(id, 0, &iconFolders, &error);
    if (theme.isEmpty()) {
        id = QStringLiteral("dark");
        iconFolders.clear();
        QString ignored;
        theme = merged(id, 0, &iconFolders, &ignored);
    }

    QVariantMap tokens;
    const QJsonObject colors = theme.value(QStringLiteral("colors")).toObject();
    for (auto it = colors.begin(); it != colors.end(); ++it)
        tokens.insert(it.key(), QColor::fromString(it.value().toString()));
    const QJsonObject fonts = theme.value(QStringLiteral("fonts")).toObject();
    const QJsonObject shape = theme.value(QStringLiteral("shape")).toObject();
    const QJsonObject icons = theme.value(QStringLiteral("icons")).toObject();
    /* The title bars: as the window, unless the theme says otherwise. */
    static constexpr std::pair<const char *, const char *> kTitleDefaults[] = {
        {"titleBar", "window"}, {"titleText", "text"}, {"titleBorder", "border"}};
    for (const auto &[key, from] : kTitleDefaults) {
        if (!tokens.contains(QLatin1String(key)))
            tokens.insert(QLatin1String(key), tokens.value(QLatin1String(from)));
    }
    tokens.insert(QStringLiteral("fontFamily"), fonts.value(QStringLiteral("family")).toString());
    tokens.insert(QStringLiteral("monoFamily"), fonts.value(QStringLiteral("mono")).toString());
    tokens.insert(QStringLiteral("fontSize"), qRound(fonts.value(QStringLiteral("size")).toDouble(12)));
    tokens.insert(QStringLiteral("smallFontSize"), qRound(fonts.value(QStringLiteral("small")).toDouble(11)));
    tokens.insert(QStringLiteral("tinyFontSize"), qRound(fonts.value(QStringLiteral("tiny")).toDouble(9)));
    tokens.insert(QStringLiteral("titleFontSize"), qRound(fonts.value(QStringLiteral("title")).toDouble(15)));
    tokens.insert(QStringLiteral("roundness"), shape.value(QStringLiteral("roundness")).toDouble(1));
    tokens.insert(QStringLiteral("radius"), shape.value(QStringLiteral("radius")).toDouble(6));
    tokens.insert(QStringLiteral("menuRadius"), shape.value(QStringLiteral("menuRadius")).toDouble(10));
    tokens.insert(QStringLiteral("relief"), shape.value(QStringLiteral("relief")).toDouble(0));
    tokens.insert(QStringLiteral("iconStroke"), icons.value(QStringLiteral("stroke")).toDouble(2));

    {
        QMutexLocker lock(&m_iconMutex);
        m_icons.folders = iconFolders;
        m_icons.stroke = icons.value(QStringLiteral("stroke")).toDouble(2);
    }
    m_current = id;
    m_tokens = tokens;
    m_dark = theme.value(QStringLiteral("dark")).toBool(true);
    m_error = error;
    ++m_revision;
    apply();
    emit changed();
}

/* What Qt draws by itself (tooltips, scroll bars, text without a font of its
 * own, the title bars) in the theme's colours and font. */
void ThemeManager::apply()
{
    const auto color = [this](const char *name) { return m_tokens.value(QLatin1String(name)).value<QColor>(); };
    QPalette palette;
    palette.setColor(QPalette::Window, color("window"));
    palette.setColor(QPalette::WindowText, color("text"));
    palette.setColor(QPalette::Base, color("input"));
    palette.setColor(QPalette::AlternateBase, color("raised"));
    palette.setColor(QPalette::Text, color("text"));
    palette.setColor(QPalette::PlaceholderText, color("muted"));
    palette.setColor(QPalette::Button, color("button"));
    palette.setColor(QPalette::ButtonText, color("text"));
    palette.setColor(QPalette::BrightText, color("bright"));
    palette.setColor(QPalette::ToolTipBase, color("raised"));
    palette.setColor(QPalette::ToolTipText, color("text"));
    palette.setColor(QPalette::Highlight, color("accent"));
    palette.setColor(QPalette::HighlightedText, color("onAccent"));
    palette.setColor(QPalette::Link, color("accentBright"));
    palette.setColor(QPalette::Light, color("raised"));
    palette.setColor(QPalette::Midlight, color("button"));
    palette.setColor(QPalette::Mid, color("borderStrong"));
    palette.setColor(QPalette::Dark, color("borderStrong")); /* the tooltip's frame */
    palette.setColor(QPalette::Shadow, Qt::black);
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, color("disabled"));
    QGuiApplication::setPalette(palette);

    QFont font(m_tokens.value(QStringLiteral("fontFamily")).toString());
    font.setPixelSize(m_tokens.value(QStringLiteral("fontSize")).toInt());
    QGuiApplication::setFont(font);

    for (QWindow *window : QGuiApplication::topLevelWindows())
        colorTitleBar(window);

    m_applying = true;
    QGuiApplication::styleHints()->setColorScheme(m_selected == QLatin1String("system") ? Qt::ColorScheme::Unknown
                                                  : m_dark                              ? Qt::ColorScheme::Dark
                                                                                        : Qt::ColorScheme::Light);
    m_applying = false;
}

bool ThemeManager::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::Show || event->type() == QEvent::PlatformSurface) && watched->isWindowType())
        colorTitleBar(static_cast<QWindow *>(watched));
    return QObject::eventFilter(watched, event);
}

/* Windows 11 (22000 and later) draws a title bar and border in a colour of
 * the program's choosing; earlier versions ignore the attributes. */
void ThemeManager::colorTitleBar(QWindow *window) const
{
    if (!window || !window->handle() || window->parent())
        return;
    const Qt::WindowType type = window->type();
    if (type == Qt::Popup || type == Qt::ToolTip || type == Qt::SplashScreen ||
        window->flags().testFlag(Qt::FramelessWindowHint))
        return;
    const auto colorRef = [this](const char *name) -> COLORREF {
        const QColor c = m_tokens.value(QLatin1String(name)).value<QColor>();
        return RGB(c.red(), c.green(), c.blue());
    };
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    constexpr DWORD kBorderColor = 34, kCaptionColor = 35, kTextColor = 36; /* DWMWA_* */
    const COLORREF caption = colorRef("titleBar"), text = colorRef("titleText"), border = colorRef("titleBorder");
    DwmSetWindowAttribute(hwnd, kCaptionColor, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, kTextColor, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, kBorderColor, &border, sizeof(border));
}

QString ThemeManager::duplicate(const QString &id)
{
    const QString source = id == QLatin1String("system") ? m_current : id;
    QString error;
    QStringList iconFolders;
    QJsonObject theme = merged(source, 0, &iconFolders, &error);
    if (theme.isEmpty())
        return {};

    QString name = theme.value(QStringLiteral("name")).toString();
    if (name.isEmpty())
        name = source;
    name = tr("%1 copy").arg(name);
    QString base = name;
    base.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _-]+")), QStringLiteral("-"));
    base = base.trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('-'));
    if (base.isEmpty())
        base = QStringLiteral("theme");
    QDir().mkpath(folder());
    QString fileName = base;
    for (int n = 2; QFileInfo::exists(folder() + QLatin1Char('/') + fileName + QStringLiteral(".json")) ||
                    QFileInfo::exists(folder() + QLatin1Char('/') + fileName);
         ++n)
        fileName = base + QLatin1Char('-') + QString::number(n);

    /* Every value, so the file shows all there is to change. */
    QJsonObject icons = theme.value(QStringLiteral("icons")).toObject();
    icons.insert(QStringLiteral("folder"), QString());
    QJsonObject out{
        {QStringLiteral("name"), name},
        {QStringLiteral("extends"), theme.value(QStringLiteral("dark")).toBool(true) ? QStringLiteral("dark") : QStringLiteral("light")},
        {QStringLiteral("dark"), theme.value(QStringLiteral("dark")).toBool(true)},
        {QStringLiteral("colors"), theme.value(QStringLiteral("colors"))},
        {QStringLiteral("fonts"), theme.value(QStringLiteral("fonts"))},
        {QStringLiteral("shape"), theme.value(QStringLiteral("shape"))},
        {QStringLiteral("icons"), icons},
    };
    QSaveFile file(folder() + QLatin1Char('/') + fileName + QStringLiteral(".json"));
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(QJsonDocument(out).toJson(QJsonDocument::Indented));
    if (!file.commit())
        return {};
    scan();
    return kUserPrefix + fileName;
}

namespace {
QMutex g_pluginIconMutex;
QList<QByteArray> g_pluginIcons;
} // namespace

QString ThemeIconProvider::pluginIcon(const QByteArray &svg)
{
    QMutexLocker lock(&g_pluginIconMutex);
    qsizetype at = g_pluginIcons.indexOf(svg);
    if (at < 0) {
        at = g_pluginIcons.size();
        g_pluginIcons.append(svg);
    }
    return QStringLiteral("plugin:%1").arg(at);
}

QImage ThemeIconProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    /* A plain name: the theme's folder or the built-in icons. "qrc:/...": an
     * icon a plugin carries in its resources. Nowhere else. */
    const QString name = id.section(QLatin1Char('?'), 0, 0);
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9_-]+$"));
    const bool resource = name.startsWith(QLatin1String("qrc:/"));
    const bool given = name.startsWith(QLatin1String("plugin:"));
    if (!resource && !given && !plain.match(name).hasMatch())
        return {};

    const ThemeManager::IconSpec spec = ThemeManager::instance()->iconSpec();
    QByteArray svg;
    if (given) {
        QMutexLocker lock(&g_pluginIconMutex);
        svg = g_pluginIcons.value(name.mid(7).toInt());
    }
    QString path;
    if (resource)
        path = name.mid(3); /* ":/..." */
    for (const QString &folder : resource || given ? decltype(spec.folders){} : spec.folders) {
        const QString candidate = folder + QLatin1Char('/') + name + QStringLiteral(".svg");
        if (QFileInfo::exists(candidate)) {
            path = candidate;
            break;
        }
    }
    if (!given) {
        if (path.isEmpty())
            path = QStringLiteral(":/icons/") + name + QStringLiteral(".svg");
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            return {};
        svg = file.readAll();
    }
    /* The Tabler icons' lines are 2 wide (of 24). */
    if (!qFuzzyCompare(spec.stroke, 2.0))
        svg.replace("stroke-width=\"2\"", "stroke-width=\"" + QByteArray::number(spec.stroke, 'g', 3) + '"');

    QSvgRenderer renderer(svg);
    if (!renderer.isValid())
        return {};
    QSize out = requestedSize;
    const QSize natural = renderer.defaultSize().isValid() ? renderer.defaultSize() : QSize(24, 24);
    if (out.width() <= 0 && out.height() <= 0)
        out = natural;
    else if (out.width() <= 0)
        out.setWidth(out.height() * natural.width() / std::max(1, natural.height()));
    else if (out.height() <= 0)
        out.setHeight(out.width() * natural.height() / std::max(1, natural.width()));
    QImage image(out, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    painter.end();
    if (size)
        *size = out;
    return image;
}
