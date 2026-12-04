#pragma once

#include "title-variables.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QSettings>

#include <optional>

/* Persistence and exchange format of title variables.
 *
 * Global variables live in the per-user settings, shared by every scene
 * collection. Collection variables live in one JSON file per scene collection,
 * next to its title store. TitleDataStore::load() switches both; the OBS dock
 * owns editing and saving. Import/export files use the same JSON document. */
namespace fxm::variables {

inline constexpr const char *kDocumentFormat = "Flux Motion variables";

/* The JSON document for a collection file or an export. Only exports record
 * each variable's scope. */
inline QByteArray to_document(const std::vector<Variable> &variables, bool include_scope = true)
{
    QJsonArray array;
    for (const Variable &variable : variables) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), QString::fromStdString(variable.name));
        object.insert(QStringLiteral("value"), QString::fromStdString(variable.value));
        if (include_scope)
            object.insert(QStringLiteral("scope"), variable.scope == Scope::Global
                ? QStringLiteral("global") : QStringLiteral("collection"));
        array.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), QString::fromLatin1(kDocumentFormat));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("variables"), array);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

/* Accepts a variables document or a bare array of {name, value} objects.
 * Entries without a scope get fallback_scope. Entries with an unusable name are
 * left out and counted in *skipped. */
inline bool parse_document(const QByteArray &json, Scope fallback_scope,
                           std::vector<Variable> *variables, QString *error = nullptr,
                           int *skipped = nullptr)
{
    QJsonParseError parse_error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        if (error)
            *error = parse_error.errorString();
        return false;
    }
    QJsonArray array;
    if (document.isArray()) {
        array = document.array();
    } else if (document.object().value(QStringLiteral("format")).toString() ==
                   QString::fromLatin1(kDocumentFormat) &&
               document.object().value(QStringLiteral("variables")).isArray()) {
        array = document.object().value(QStringLiteral("variables")).toArray();
    } else {
        if (error)
            *error = QStringLiteral("This is not a Flux Motion variables file.");
        return false;
    }
    variables->clear();
    if (skipped)
        *skipped = 0;
    for (const QJsonValue &entry : array) {
        const QJsonObject object = entry.toObject();
        const QString scope = object.value(QStringLiteral("scope")).toString();
        Variable variable{
            trim(object.value(QStringLiteral("name")).toString().toStdString()),
            object.value(QStringLiteral("value")).toString().toStdString(),
            scope == QStringLiteral("global") ? Scope::Global
                : scope == QStringLiteral("collection") ? Scope::Collection : fallback_scope};
        if (valid_name(variable.name))
            variables->push_back(std::move(variable));
        else if (skipped)
            ++*skipped;
    }
    return true;
}

struct MergeResult {
    int added = 0;
    int replaced = 0;
    int kept = 0;
};

/* Imports into a table. A variable conflicts with one of the same name in the
 * same scope. */
inline MergeResult merge(std::vector<Variable> &target, const std::vector<Variable> &incoming,
                         bool replace_existing, std::optional<Scope> force_scope = std::nullopt)
{
    MergeResult result;
    for (Variable variable : incoming) {
        if (force_scope)
            variable.scope = *force_scope;
        bool found = false;
        for (Variable &existing : target) {
            if (existing.scope != variable.scope || !names_equal(existing.name, variable.name))
                continue;
            found = true;
            if (replace_existing) {
                existing.value = variable.value;
                ++result.replaced;
            } else {
                ++result.kept;
            }
            break;
        }
        if (!found) {
            target.push_back(std::move(variable));
            ++result.added;
        }
    }
    return result;
}

struct CollectionFile {
    QString path;
    /* The file exists but could not be understood; keep a copy before the next
     * save replaces it. */
    bool damaged = false;
};

inline CollectionFile &collection_state()
{
    static CollectionFile state;
    return state;
}

inline QString collection_file() { return collection_state().path; }

/* Reads the global table, which older versions saved as a bare array. Missing
 * or corrupt settings leave the current globals untouched. */
inline void load_global()
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    const QByteArray json = settings.value(QStringLiteral("TitleDock/titleVariables"))
                                .toString().toUtf8();
    std::vector<Variable> variables;
    if (!json.isEmpty() && parse_document(json, Scope::Global, &variables))
        Store::instance().set_table(Scope::Global, std::move(variables));
}

/* Makes path the active collection file. A reload of the same file that fails
 * keeps what is in memory; another collection never inherits it. */
inline void load_collection(const QString &path)
{
    CollectionFile &state = collection_state();
    const bool same_file = state.path == path;
    state.path = path;
    state.damaged = false;
    QFile file(path);
    if (!file.exists()) {
        Store::instance().set_table(Scope::Collection, {});
        return;
    }
    std::vector<Variable> variables;
    if (file.open(QIODevice::ReadOnly) &&
        parse_document(file.readAll(), Scope::Collection, &variables)) {
        Store::instance().set_table(Scope::Collection, std::move(variables));
        return;
    }
    state.damaged = true;
    if (!same_file)
        Store::instance().set_table(Scope::Collection, {});
}

inline void load(const QString &collection_path)
{
    load_global();
    load_collection(collection_path);
}

/* Picks up changes another Flux process saved. */
inline void load_from_settings()
{
    load_global();
    if (!collection_state().path.isEmpty())
        load_collection(collection_state().path);
}

inline bool save_collection(QString *error = nullptr)
{
    CollectionFile &state = collection_state();
    const std::vector<Variable> variables = Store::instance().table(Scope::Collection);
    if (state.path.isEmpty()) {
        if (variables.empty())
            return true;
        if (error)
            *error = QStringLiteral("No scene collection is loaded.");
        return false;
    }
    if (variables.empty() && !QFile::exists(state.path))
        return true;
    if (state.damaged && QFile::exists(state.path)) {
        const QString backup = state.path + QStringLiteral(".damaged-") +
            QString::number(QDateTime::currentMSecsSinceEpoch());
        if (!QFile::copy(state.path, backup)) {
            if (error)
                *error = QStringLiteral("Could not back up the unreadable file %1").arg(state.path);
            return false;
        }
    }
    QDir().mkpath(QFileInfo(state.path).absolutePath());
    QSaveFile file(state.path);
    const QByteArray json = to_document(variables, false);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    state.damaged = false;
    return true;
}

inline void save_global()
{
    QJsonArray array;
    for (const Variable &variable : Store::instance().table(Scope::Global)) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), QString::fromStdString(variable.name));
        object.insert(QStringLiteral("value"), QString::fromStdString(variable.value));
        array.append(object);
    }
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    /* Stays a bare array so older versions can still read it. */
    settings.setValue(QStringLiteral("TitleDock/titleVariables"),
                      QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
}

inline bool save(QString *error = nullptr)
{
    save_global();
    return save_collection(error);
}

} // namespace fxm::variables
