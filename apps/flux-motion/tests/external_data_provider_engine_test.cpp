#include "external-csv.h"
#include "external-data.h"
#include "external-data-provider.h"
#include "layer-model.h"
#include "title-data.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>

#include <functional>
#include <iostream>
#include <string>

/* Core-only stand-in for the title-data.cpp definition; see
 * external_data_runtime_test.cpp. */
void ensure_live_text_row_ids(Title &title)
{
    title.live_text_row_ids.resize(title.live_text_rows.size());
}

namespace {

bool expect(bool condition, const char *message)
{
    if (condition)
        return true;
    std::cerr << "External data engine failure: " << message << '\n';
    return false;
}

bool wait_for(const std::function<bool()> &condition, int timeout_ms = 5000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeout_ms) {
        QCoreApplication::processEvents();
        if (condition())
            return true;
        QThread::msleep(20);
    }
    return condition();
}

bool write_file(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(bytes) == bytes.size();
}

std::string value_of(const std::string &source_id, const std::string &path)
{
    const auto state = ExternalDataManager::instance().source_state(source_id);
    const auto field = state.fields.find(path);
    return field == state.fields.end() || !field->second.has_current_value
        ? std::string() : external_data_value_to_string(field->second.current_value);
}

ExternalDataConnectionState state_of(const std::string &source_id)
{
    return ExternalDataManager::instance().source_state(source_id).connection_state;
}

bool test_csv_reader()
{
    using namespace fxm::external_data;
    bool ok = true;
    std::string error;
    auto document = read_csv("name,note\nA,\"x;y\"\n", error);
    ok &= expect(document.delimiter == ',' && document.rows.size() == 2 &&
                     document.rows[1][1] == "x;y",
                 "comma files keep quoted semicolons");
    document = read_csv("team;score\nPAOK;1,5\nARIS;2,0\n", error);
    ok &= expect(document.delimiter == ';' && document.rows[1][1] == "1,5",
                 "semicolon files with decimal commas are detected");
    document = read_csv("a\tb\n1\t2\n", error);
    ok &= expect(document.delimiter == '\t', "tab separated files are detected");
    document = read_csv("sep=|\r\na|b\r\n1|2\r\n", error);
    ok &= expect(document.delimiter == '|' && document.rows.size() == 2 &&
                     document.rows[0][0] == "a",
                 "an Excel sep= line is honored and not read as data");
    document = read_csv("headline\nOne\nTwo\n", error);
    ok &= expect(document.delimiter == ',' && document.rows.size() == 3,
                 "a single column file stays single column");
    error.clear();
    ok &= expect(read_csv("a,b\n\"open,2\n", error).rows.empty() && !error.empty(),
                 "an unterminated quote is reported");
    ok &= expect(normalize_decimal_comma("1.234,5") == "1234.5" &&
                     normalize_decimal_comma("-3,25") == "-3.25" &&
                     normalize_decimal_comma("a,b") == "a,b" &&
                     normalize_decimal_comma("12") == "12",
                 "decimal commas are normalized only in numbers");
    return ok;
}

bool test_file_sources(const QTemporaryDir &directory)
{
    bool ok = true;
    auto &service = ExternalDataProviderService::instance();
    auto &manager = ExternalDataManager::instance();

    const QString csv_path = directory.filePath(QStringLiteral("scores.csv"));
    const QByteArray greek = QStringLiteral("ΠΑΟΚ").toUtf8();
    ok &= expect(write_file(csv_path, "\xEF\xBB\xBFteam;score\r\n" + greek + ";1,5\r\n"),
                 "write csv");

    ExternalDataSourceDefinition csv;
    csv.id = "engine-csv";
    csv.provider.type = ExternalDataProviderType::CsvFile;
    csv.provider.location = csv_path.toStdString();
    ExternalDataFieldDefinition score;
    score.path = "score";
    score.name = "score";
    score.type = ExternalDataType::Float;
    csv.fields.push_back(score);
    service.synchronize({csv});

    ok &= expect(wait_for([] { return value_of("engine-csv", "team") ==
                                      "\xCE\xA0\xCE\x91\xCE\x9F\xCE\x9A"; }),
                 "a BOM is stripped from the first header of a semicolon file");
    ok &= expect(value_of("engine-csv", "score").rfind("1.5", 0) == 0,
                 "a decimal comma converts to a pinned float field");

    /* Default settings: continuous, no polling interval configured. */
    ok &= expect(write_file(csv_path, "team;score\r\nARIS;12,25\r\n"), "rewrite csv");
    ok &= expect(wait_for([] { return value_of("engine-csv", "team") == "ARIS"; }),
                 "a changed file is picked up without a polling interval");

    const uint64_t revision = manager.revision();
    (void)manager.take_render_updates();
    ok &= expect(write_file(csv_path, "team;score\r\nARIS;12,25\r\n"), "touch csv");
    service.synchronize({csv});
    wait_for([] { return false; }, 1500);
    ok &= expect(manager.revision() == revision && manager.take_render_updates().empty(),
                 "identical content and an unchanged definition publish nothing");
    ok &= expect(state_of("engine-csv") == ExternalDataConnectionState::Connected,
                 "an unchanged source stays connected");

    ok &= expect(QFile::remove(csv_path), "remove csv");
    ok &= expect(wait_for([] { return state_of("engine-csv") ==
                                      ExternalDataConnectionState::Error; }),
                 "a removed file is reported");
    ok &= expect(value_of("engine-csv", "team") == "ARIS",
                 "the last value is retained while the file is missing");
    ok &= expect(write_file(csv_path, "team;score\r\nARIS;12,25\r\n"), "restore csv");
    ok &= expect(wait_for([] { return state_of("engine-csv") ==
                                      ExternalDataConnectionState::Connected; }),
                 "a restored file recovers on its own");

    ok &= expect(write_file(csv_path, "team;score\r\n\"broken;1\r\n"), "break csv");
    ok &= expect(wait_for([] { return state_of("engine-csv") ==
                                      ExternalDataConnectionState::Error; }),
                 "a malformed file is reported");
    wait_for([] { return false; }, 1200);
    ok &= expect(state_of("engine-csv") == ExternalDataConnectionState::Error,
                 "an unchanged malformed file stays in error");

    const QString text_path = directory.filePath(QStringLiteral("headline.txt"));
    ok &= expect(write_file(text_path, "\xEF\xBB\xBFHello"), "write text");
    ExternalDataSourceDefinition text;
    text.id = "engine-text";
    text.provider.type = ExternalDataProviderType::LocalTextFile;
    text.provider.location = text_path.toStdString();
    service.synchronize({csv, text});
    ok &= expect(wait_for([] { return value_of("engine-text", "text") == "Hello"; }),
                 "a text file is published without its BOM");
    return ok;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    bool ok = expect(directory.isValid(), "temporary directory");
    ok &= test_csv_reader();
    ok &= test_file_sources(directory);
    ExternalDataProviderService::instance().shutdown();
    return ok ? 0 : 1;
}
