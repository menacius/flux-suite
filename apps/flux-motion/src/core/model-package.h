#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QString>

#include <functional>

/* The files a 3D model needs beside it, for a packed title: an OBJ's MTL
 * library and its textures, and the textures a Blender scene has not packed.
 * Header only: every program that stores titles can use it. */
namespace fxm::model_package {

/* One of the files, by its path from the model's folder. */
struct File {
    QString name;
    QString source_path; /* empty: `data` holds the contents */
    QByteArray data;
};

struct Files {
    /* The model itself, when it has to change to find the others; empty: as
     * it is. */
    QByteArray model;
    QList<File> beside;
};

/* The textures a Blender scene reads from other files, by the name it looks
 * for in "textures" beside it. Set by the scene reader where there is one. */
inline QList<File> (*blend_textures)(const QString &path) = nullptr;

/* Puts a texture in the package and gives its path from the model's folder. */
using Place = std::function<QString(const QString &path)>;

inline QByteArray keyword_of(const QByteArray &line)
{
    const QByteArray text = line.trimmed();
    int end = 0;
    while (end < text.size() && text[end] != ' ' && text[end] != '\t')
        ++end;
    return text.left(end);
}

/* Where the file name of a map line starts, past options such as -bm 0.5. */
inline int map_file_start(const QByteArray &line)
{
    int at = 0;
    const auto blanks = [&] {
        while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
            ++at;
    };
    const auto word = [&] {
        blanks();
        const int begin = at;
        while (at < line.size() && line[at] != ' ' && line[at] != '\t')
            ++at;
        return line.mid(begin, at - begin);
    };
    word();
    blanks();
    while (at < line.size() && line[at] == '-') {
        const QByteArray option = word();
        const int values = option == "-s" || option == "-o" || option == "-t" ? 3
                         : option == "-mm" ? 2 : 1;
        for (int i = 0; i < values; ++i)
            word();
        blanks();
    }
    return at;
}

/* An MTL library whose textures are in the package. */
inline QByteArray packed_mtl(const QByteArray &source, const QDir &dir, const Place &place)
{
    QByteArray out;
    out.reserve(source.size());
    for (QByteArray line : source.split('\n')) {
        const bool carriage = line.endsWith('\r');
        if (carriage)
            line.chop(1);
        const QByteArray keyword = keyword_of(line);
        if (keyword.startsWith("map_") || keyword == "norm" || keyword == "bump" ||
            keyword == "disp" || keyword == "refl") {
            const QByteArray text = line.trimmed();
            const int start = map_file_start(text);
            const QString name = QString::fromUtf8(text.mid(start)).replace('\\', '/');
            const QString path = name.isEmpty() ? QString()
                : QFileInfo(name).isAbsolute() ? name : dir.absoluteFilePath(name);
            if (!path.isEmpty() && QFileInfo(path).isFile()) {
                const QString placed = place(path);
                if (!placed.isEmpty())
                    line = text.left(start) + placed.toUtf8();
            }
        }
        out += line;
        if (carriage)
            out += '\r';
        out += '\n';
    }
    out.chop(1);
    return out;
}

inline Files obj_files(const QString &path, const Place &place)
{
    Files out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return out;
    /* The reader takes the first library a file names. */
    qint64 line_start = 0, line_size = 0;
    QByteArray reference;
    while (!file.atEnd()) {
        line_start = file.pos();
        const QByteArray line = file.readLine();
        if (!line.startsWith("mtllib"))
            continue;
        line_size = line.size();
        while (line_size > 0 && (line[line_size - 1] == '\n' || line[line_size - 1] == '\r'))
            --line_size;
        reference = line.mid(6).trimmed();
        break;
    }
    if (reference.isEmpty())
        return out;
    const QDir dir = QFileInfo(path).absoluteDir();
    const QString name = QString::fromUtf8(reference).replace('\\', '/');
    QFile library(QFileInfo(name).isAbsolute() ? name : dir.absoluteFilePath(name));
    if (!library.open(QIODevice::ReadOnly))
        return out;
    const QString packed_name = QStringLiteral("materials.mtl");
    if (name != packed_name) {
        if (!file.seek(0))
            return out;
        QByteArray model = file.readAll();
        model.replace(static_cast<int>(line_start), static_cast<int>(line_size),
                      "mtllib " + packed_name.toUtf8());
        out.model = std::move(model);
    }
    out.beside.append({packed_name, QString(),
                       packed_mtl(library.readAll(), QFileInfo(library).absoluteDir(), place)});
    return out;
}

/* `place` is asked for every texture an OBJ's materials use. */
inline Files files_of(const QString &path, bool textures, const Place &place)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QStringLiteral("obj"))
        return obj_files(path, place);
    Files out;
    if (suffix == QStringLiteral("blend") && textures && blend_textures)
        out.beside = blend_textures(path);
    return out;
}

} // namespace fxm::model_package
