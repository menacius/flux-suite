#pragma once

/* The look of the interface: its colours, fonts, roundness and icons, from a
 * theme, and the size of the whole interface (the UI scale).
 *
 * A theme is a JSON file (resources/themes/dark.json has every key):
 *   name      what Settings shows
 *   extends   the theme it starts from: "dark", "light" or another of the
 *             user's ("user:<file name>"); "dark" when left out
 *   dark      whether it is a dark theme (the title bars, what Qt draws)
 *   colors    { "window": "#1e1e21", ... } the colours of qml/Theme.qml
 *             (and titleBar, titleText, titleBorder: the windows' title bars
 *             on Windows 11, by default window, text and border)
 *   fonts     { family, mono, size, small, tiny, title } (sizes in pixels)
 *   shape     { roundness, radius, menuRadius, relief (0 to 1: buttons, bars
 *             and knobs stand out, lit from above) }: roundness multiplies
 *             every corner (0 square, 1 as the built-in themes, 2 rounder)
 *   icons     { folder, stroke }: a folder (next to the theme file) of SVG
 *             icons that replace the built-in ones of the same name, and
 *             the width of the icons' lines (the built-in ones: 2)
 * Only what differs from the theme it extends needs to be there.
 *
 * The built-in themes are Dark and Light (and System: one or the other, as
 * Windows is set). The user's are in <data>/themes: <name>.json, or
 * <name>/theme.json with the icons beside it. They are read again when they
 * change, so a theme can be edited while the app runs.
 *
 * The choice is kept in settings.json ("theme"), as is the UI scale
 * ("uiScale"), which applies from the next start (QT_SCALE_FACTOR, unless
 * that is set already). */

#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QFileSystemWatcher;
class QWindow;
class QQmlEngine;
class QJSEngine;

class ThemeManager : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Themes)
    QML_SINGLETON
    /* [{ id, name, builtin }]: System, Dark, Light, then the user's. */
    Q_PROPERTY(QVariantList themes READ themes NOTIFY themesChanged)
    /* The one chosen ("system", "dark", "light", "user:<name>"), and the one
     * in use (System's resolved). */
    Q_PROPERTY(QString selected READ selected NOTIFY changed)
    Q_PROPERTY(QString current READ current NOTIFY changed)
    /* Everything qml/Theme.qml reads, flat: the colours by name, fontFamily,
     * monoFamily, fontSize, smallFontSize, tinyFontSize, titleFontSize,
     * roundness, radius, menuRadius, iconStroke. */
    Q_PROPERTY(QVariantMap tokens READ tokens NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    /* Goes up with each change: part of the icons' address, so they load again. */
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    /* What was wrong with the chosen theme's file, or empty. */
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString folder READ folder CONSTANT)
    /* The UI scale kept for the next start, the one in use, and whether
     * QT_SCALE_FACTOR set it from outside (then the setting does nothing). */
    Q_PROPERTY(double uiScale READ uiScale NOTIFY uiScaleChanged)
    Q_PROPERTY(double startupScale READ startupScale CONSTANT)
    /* The dots on dock tabs: "always" or "hidden" (only while the dock is
     * not in front), and the corner of the tab's icon they sit in. */
    Q_PROPERTY(QString badgeMode READ badgeMode WRITE setBadgeMode NOTIFY badgesChanged)
    Q_PROPERTY(QString badgeCorner READ badgeCorner WRITE setBadgeCorner NOTIFY badgesChanged)
    Q_PROPERTY(bool scaleFromEnvironment READ scaleFromEnvironment CONSTANT)

public:
    static ThemeManager *instance();
    static ThemeManager *create(QQmlEngine *, QJSEngine *);
    /* Before the application object: QT_SCALE_FACTOR from settings.json. */
    static void applyStartupScale();

    QVariantList themes() const { return m_themes; }
    QString selected() const { return m_selected; }
    QString current() const { return m_current; }
    QVariantMap tokens() const { return m_tokens; }
    bool dark() const { return m_dark; }
    int revision() const { return m_revision; }
    QString error() const { return m_error; }
    QString folder() const;
    double uiScale() const;
    double startupScale() const;
    QString badgeMode() const;
    QString badgeCorner() const;
    void setBadgeMode(const QString &mode);
    void setBadgeCorner(const QString &corner);
    bool scaleFromEnvironment() const;

    /* For the icon provider (any thread). */
    struct IconSpec {
        QStringList folders; /* the theme's first, then those it extends */
        double stroke = 2.0;
    };
    IconSpec iconSpec() const;

    Q_INVOKABLE void select(const QString &id);
    Q_INVOKABLE void setUiScale(double scale);
    Q_INVOKABLE void reload();
    Q_INVOKABLE void openFolder() const;
    /* A copy of a theme in the themes folder, every value written out, to
     * edit: returns its id. */
    Q_INVOKABLE QString duplicate(const QString &id);

protected:
    /* Each window's title bar takes the theme's colours as it is shown. */
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void changed();
    void themesChanged();
    void uiScaleChanged();
    void badgesChanged();

private:
    ThemeManager();
    void scan();
    void resolve();
    void apply();
    void watch();
    void colorTitleBar(QWindow *window) const;
    QString filePathOf(const QString &id) const;
    QJsonObject sourceOf(const QString &id, QString *error) const;
    QJsonObject merged(const QString &id, int depth, QStringList *iconFolders, QString *error) const;

    QVariantList m_themes;
    QString m_selected = QStringLiteral("dark");
    QString m_current = QStringLiteral("dark");
    QVariantMap m_tokens;
    bool m_dark = true;
    int m_revision = 0;
    QString m_error;
    bool m_applying = false;

    mutable QMutex m_iconMutex;
    IconSpec m_icons;

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_reloadTimer;
};

/* "image://fluxicon/<name>?<revision>": an icon of the theme (its folder,
 * else the built-in one), with the theme's line width. "plugin:<n>": one given
 * by setPluginIcon. */
class ThemeIconProvider : public QQuickImageProvider {
public:
    ThemeIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
    /* The icon name that draws this SVG text. */
    static QString pluginIcon(const QByteArray &svg);
};
