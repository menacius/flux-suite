#include "collection-store-transfer.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>

static void require(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

static void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "write");
}

static QByteArray read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int main(int argc, char **argv)
{
    using namespace fxm::collection_store;
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString titles_a = dir.filePath(QStringLiteral("titles/a.json"));
    const QString titles_b = dir.filePath(QStringLiteral("titles/b.json"));
    const QString vars_a = dir.filePath(QStringLiteral("vars/a.json"));
    const QString vars_b = dir.filePath(QStringLiteral("vars/b.json"));
    const QString marker = dir.filePath(QStringLiteral("titles/b.adopted"));
    const std::vector<FilePair> pairs{{titles_a, titles_b}, {vars_a, vars_b}};
    const auto backups = [&dir](const char *folder, const char *pattern) {
        return QDir(dir.filePath(QString::fromLatin1(folder)))
            .entryList({QString::fromLatin1(pattern)}).size();
    };

    require(!adopt(pairs, marker, QStringLiteral("1")), "Nothing to carry over");
    write(titles_b, "stale");
    require(!adopt(pairs, marker, QStringLiteral("1")) && read(titles_b) == "stale",
            "An unknown source leaves the target alone");

    write(titles_a, "titles");
    write(vars_a, "vars");
    require(adopt(pairs, marker, QStringLiteral("1")), "A copy takes over the files");
    require(read(titles_b) == "titles" && read(vars_b) == "vars", "Both files are copied");
    require(read(titles_a) == "titles", "The source stays for the original collection");
    require(backups("titles", "b.json.replaced-*") == 1, "Stale files are set aside");

    write(titles_b, "edited");
    require(!adopt(pairs, marker, QStringLiteral("1")) && read(titles_b) == "edited",
            "The same copy is not repeated over later edits");

    QFile::remove(vars_a);
    require(adopt(pairs, marker, QStringLiteral("2")), "A newer copy is adopted");
    require(read(titles_b) == "titles" && !QFile::exists(vars_b),
            "A source without variables yields none");

    retire({titles_a, vars_a});
    require(!QFile::exists(titles_a) && backups("titles", "a.json.renamed-*") == 1,
            "A renamed collection's old files are kept as a backup");
    return 0;
}
