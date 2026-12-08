/* A source with tens of thousands of values must not turn into tens of thousands
 * of notifications, listed fields or cue rows. Run with a JSON file as argument
 * to measure that file instead of the generated one. */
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
#include <vector>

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
    std::cerr << "Large external data failure: " << message << '\n';
    return false;
}

bool wait_for(const std::function<bool()> &condition, int timeout_ms = 60000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeout_ms) {
        QCoreApplication::processEvents();
        if (condition())
            return true;
        QThread::msleep(5);
    }
    return condition();
}

bool write_file(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(bytes) == bytes.size();
}

QByteArray records(int count, const char *first_bio)
{
    QByteArray json = "[";
    for (int i = 0; i < count; ++i) {
        if (i)
            json += ',';
        const QByteArray number = QByteArray::number(i);
        json += "{\"name\":\"Person " + number + "\",\"language\":\"Greek\",\"id\":\"ID" +
                number + "\",\"bio\":\"" +
                (i ? QByteArray("Biography of person ") + number : QByteArray(first_bio)) +
                "\",\"version\":1.5}";
    }
    return json + "]";
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    if (!directory.isValid())
        return 1;
    const bool generated = argc < 2;
    const QString path = generated ? directory.filePath(QStringLiteral("large.json"))
                                   : QString::fromLocal8Bit(argv[1]);
    bool ok = true;
    if (generated)
        ok &= expect(write_file(path, records(15840, "First biography")), "write json");

    auto &manager = ExternalDataManager::instance();
    auto &service = ExternalDataProviderService::instance();
    std::vector<ExternalDataUpdate> updates;
    const uint64_t observer = manager.on_change(
        [&updates](const ExternalDataUpdate &update) { updates.push_back(update); });

    ExternalDataSourceDefinition source;
    source.id = "large";
    source.provider.type = ExternalDataProviderType::JsonFile;
    source.provider.location = path.toStdString();
    ExternalDataFieldDefinition bio;
    bio.path = "[0].bio";
    bio.name = bio.path;
    source.fields.push_back(bio);

    QElapsedTimer timer;
    timer.start();
    service.synchronize({source});
    ok &= expect(wait_for([&manager] {
                     ExternalDataViewRequest request;
                     request.max_fields = 0;
                     const auto view = manager.source_view("large", request);
                     return view.state.connection_state ==
                                ExternalDataConnectionState::Connected &&
                            !view.table_rows.empty();
                 }),
                 "the large source loads");
    std::cout << "load " << timer.elapsed() << " ms, " << updates.size()
              << " notifications\n";
    ok &= expect(updates.size() <= 5, "one load is a handful of notifications");

    timer.restart();
    ExternalDataViewRequest request;
    request.max_table_rows = kExternalDataListedRows;
    ExternalDataSourceView view;
    for (int i = 0; i < 20; ++i)
        view = manager.source_view("large", request);
    std::cout << "view " << timer.elapsed() / 20.0 << " ms for " << view.total_fields
              << " values\n";
    ok &= expect(view.total_fields > 10000, "every value is kept");
    ok &= expect(view.state.fields.size() <= kExternalDataListedFields,
                 "listed fields are bounded");
    ok &= expect(!view.state.tables.empty() &&
                     view.state.tables.begin()->second.rows.size() <= kExternalDataListedRows,
                 "listed rows are bounded");

    timer.restart();
    const auto listed = primary_external_data_fields(source);
    std::cout << "field list " << timer.elapsed() << " ms, " << listed.size() << " fields\n";
    ok &= expect(listed.size() <= kExternalDataListedFields + 1, "the field list is bounded");

    if (generated) {
        ok &= expect(view.state.fields.count("[0].bio") && view.state.fields.count("[19].name") &&
                         view.state.fields.count("[99].name") &&
                         !view.state.fields.count("[10000].name"),
                     "the first records are the listed ones");
        const auto found = available_external_data_fields(source, "[9000].NAME");
        ok &= expect(found.size() == 1 && found.front().path == "[9000].name",
                     "a search reaches any field");
        ok &= expect(external_data_field_type(source, "[9000].version") ==
                         ExternalDataType::Float,
                     "unlisted fields keep their type");

        Title title;
        auto layer = std::make_shared<Layer>();
        layer->id = "text";
        layer->type = LayerType::Text;
        ExternalPropertyBinding binding;
        binding.enabled = true;
        binding.source_id = "large";
        binding.field_path = "[0].bio";
        binding.property_path = ExternalPropertyPaths::TextContent;
        layer->external_bindings.push_back(binding);
        title.layers.push_back(layer);
        title.live_text_column_order = {"text"};
        LiveTextTableBinding mapping;
        mapping.enabled = true;
        mapping.id = "mapping";
        mapping.source_id = "large";
        mapping.table_path = "$";
        LiveTextTableColumnBinding column;
        column.layer_id = "text";
        column.binding = binding;
        column.binding.field_path = "name";
        mapping.columns.push_back(column);
        title.live_text_table_bindings.push_back(mapping);

        timer.restart();
        synchronize_live_text_table_bindings(title);
        synchronize_live_text_table_bindings(title);
        std::cout << "table mapping twice " << timer.elapsed() << " ms, "
                  << title.live_text_rows.size() << " rows\n";
        ok &= expect(title.live_text_rows.size() == kExternalDataMappedRows,
                     "a table creates a bounded number of cue rows");

        const std::string detached_row = title.live_text_row_ids[3];
        for (auto &cell : title.live_text_external_bindings) {
            if (cell.row_id == detached_row)
                cell.binding.enabled = false;
        }
        title.live_text_rows[3][0] = "Typed by hand";
        synchronize_live_text_table_bindings(title);
        int cells = 0;
        bool reattached = false;
        for (const auto &cell : title.live_text_external_bindings) {
            if (cell.row_id != detached_row)
                continue;
            ++cells;
            reattached |= cell.binding.enabled;
        }
        ok &= expect(title.live_text_rows[3][0] == "Typed by hand" && cells == 1 && !reattached,
                     "a detached cell survives a table refresh");

        updates.clear();
        ok &= expect(write_file(path, records(15840, "Changed biography")), "rewrite json");
        ok &= expect(wait_for([&manager] {
                         ExternalDataFieldState field;
                         return manager.find_field("large", "[0].bio", &field) &&
                                field.current_value.string_value == "Changed biography";
                     }),
                     "a change is picked up");
        wait_for([] { return false; }, 100);
        ok &= expect(updates.size() <= 4, "a change is a handful of notifications");
        bool reaches = false;
        for (const auto &update : updates)
            reaches |= title_uses_external_update(title, update);
        ok &= expect(reaches, "bound layers hear about the change");

        updates.clear();
        manager.update_values("large", {{"[1].bio", ExternalDataValue::string("x")},
                                        {"[2].bio", ExternalDataValue::string("y")}});
        ok &= expect(updates.size() == 1 && updates.front().touches("[1].bio") &&
                         updates.front().touches("[2].bio") &&
                         !updates.front().touches("[0].bio"),
                     "a batch names exactly what changed");
    }

    manager.remove_change_callback(observer);
    service.synchronize({});
    return ok ? 0 : 1;
}
