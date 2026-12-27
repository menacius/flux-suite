#pragma once

/* The language of the interface. The sources are English; a translation is a
 * .qm built from i18n/flux-broadcaster_<code>.ts and kept in the program's
 * resources. The choice is settings.json "language": a code, or empty for the
 * language Windows shows. It is taken at start-up, before anything has text,
 * so a change applies from the next start.
 *
 * To add a language: its .ts in i18n/, a line in CMakeLists.txt
 * (qt_add_translations) and one in Languages::available(). */

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

class Languages : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Languages)
    QML_SINGLETON
    /* [{ value, label }]: System, then each language by its own name. */
    Q_PROPERTY(QVariantList available READ available CONSTANT)
    /* The code in use ("en", "el"). */
    Q_PROPERTY(QString current READ current CONSTANT)

public:
    static Languages *instance();
    static Languages *create(QQmlEngine *, QJSEngine *);
    /* Installs the chosen language's translation. Once, at start-up. */
    static void install();

    QVariantList available() const;
    QString current() const;
    /* The code a choice stands for: itself, or Windows' language for "". */
    Q_INVOKABLE QString resolve(const QString &choice) const;

private:
    Languages() = default;
};

namespace flux::broadcaster::ui {

/* A status or error the engine wrote in English, in the interface's language.
 * The engine knows nothing of languages (its texts are also what the remote
 * API and the log carry); this is applied where one is shown. Text it does
 * not know comes back as it is. */
QString engineText(const QString &text);

} // namespace flux::broadcaster::ui
