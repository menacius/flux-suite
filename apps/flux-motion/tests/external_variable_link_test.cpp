#include "external-data.h"
#include "external-source-detect.h"
#include "layer-model.h"
#include "title-data.h"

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
    std::cerr << "Linked variable failure: " << message << '\n';
    return false;
}

using namespace fxm::variables;

bool test_links()
{
    bool ok = true;
    auto &manager = ExternalDataManager::instance();
    auto &store = Store::instance();

    ExternalDataSourceDefinition source;
    source.id = "scores";
    source.provider.type = ExternalDataProviderType::CsvFile;
    manager.register_source(source);

    Variable score{"SCORE", "-"};
    score.link = {"scores", "score", {}, {}, {}};
    Variable pick{"PICK", "ARIS"};
    Variable points{"POINTS", "n/a"};
    points.link = {"scores", "points", "PICK", "$rows", "team"};
    Variable by_number{"SECOND", "n/a"};
    by_number.link = {"scores", "team", "NUMBER", "$rows", ""};
    store.set_all({score, pick, points, by_number, {"NUMBER", "2"}});

    refresh_linked_variables();
    ok &= expect(store.expand("{!SCORE!}/{!POINTS!}") == "-/n/a",
                 "the authored value is the fallback before any data");

    manager.set_connection_state("scores", ExternalDataConnectionState::Connected);
    manager.update_value("scores", "score", ExternalDataValue::string("3-1"));
    ExternalDataTableSnapshot table;
    table.path = "$rows";
    table.columns = {"team", "points"};
    for (const auto &entry : {std::pair<const char *, const char *>{"PAOK", "70"},
                              std::pair<const char *, const char *>{"Aris", "55"}}) {
        ExternalDataTableRow row;
        row.values["team"] = ExternalDataValue::string(entry.first);
        row.values["points"] = ExternalDataValue::string(entry.second);
        table.rows.push_back(row);
    }
    manager.update_table("scores", table);

    manager.update_value("scores", "$rows[0].team", ExternalDataValue::string("PAOK"));
    const auto offered = primary_external_data_fields(source);
    ok &= expect(offered.size() == 1 && offered.front().path == "score",
                 "pickers leave out a CSV source's per-cell paths");

    ok &= expect(refresh_linked_variables(), "new data is reported as a change");
    ok &= expect(store.expand("{!SCORE!}") == "3-1", "a field link reads the source");
    ok &= expect(store.expand("{!POINTS!}") == "55",
                 "a row is matched by another variable, ignoring ASCII case");
    ok &= expect(store.expand("{!SECOND!}") == "Aris", "a row can be chosen by number");
    ok &= expect(!refresh_linked_variables(), "unchanged data is not a change");

    auto variables = store.all();
    for (auto &variable : variables) {
        if (variable.name == "PICK")
            variable.value = "PAOK";
        if (variable.name == "NUMBER")
            variable.value = "9";
    }
    store.set_all(variables);
    ok &= expect(store.expand("{!SCORE!}") == "3-1",
                 "editing another variable keeps what a link last read");
    refresh_linked_variables();
    ok &= expect(store.expand("{!POINTS!}") == "70", "changing the selector changes the row");
    ok &= expect(store.expand("{!SECOND!}") == "n/a", "a missing row falls back");

    manager.set_connection_state("scores", ExternalDataConnectionState::Error, "offline");
    refresh_linked_variables();
    ok &= expect(store.expand("{!SCORE!}") == "3-1", "the last value survives an outage");

    source.provider.keep_last_value = false;
    manager.synchronize_source_definition(source);
    refresh_linked_variables();
    ok &= expect(store.expand("{!SCORE!}") == "-",
                 "without keeping last values an outage falls back");
    return ok;
}

bool test_behaviour()
{
    bool ok = true;
    auto &store = Store::instance();
    Variable manual{"A", "1"};
    manual.on_air = OnAir::Manual;
    store.set_all({manual, {"B", "2"}});
    store.set_default_on_air(OnAir::Immediate);
    ok &= expect(store.on_air_mode("a") == OnAir::Manual &&
                     store.on_air_mode("B") == OnAir::Immediate,
                 "a variable can override the global on-air setting");
    store.set_default_on_air(OnAir::Manual);

    ok &= expect(references_any("x {! b !} y", {"B"}) && !references_any("B {!A!}", {"B"}),
                 "only tokens reference a variable");

    Title title;
    auto layer = std::make_shared<Layer>();
    layer->id = "text";
    layer->type = LayerType::Text;
    layer->expose_text = true;
    title.layers.push_back(layer);
    title.live_text_rows = {{"{!A!}"}, {"plain"}};
    ok &= expect(live_text_row_references_variables(title, 0, {"A"}) &&
                     !live_text_row_references_variables(title, 1, {"A"}),
                 "a cue row knows which variables it shows");

    auto &requests = OnAirRequests::instance();
    uint64_t seen = requests.sequence();
    requests.post("one", {"A"});
    requests.post("two", {"B"});
    const auto names = requests.take("one", &seen);
    ok &= expect(names.size() == 1 && names.front() == "A" &&
                     requests.take("one", &seen).empty(),
                 "an on-air request reaches its title once");
    return ok;
}

bool test_detection()
{
    using namespace fxm::external_data;
    bool ok = true;
    auto type = [](const std::string &input, const std::string &content = {}) {
        return detect_source(input, content).type;
    };
    ok &= expect(type("https://api.example.com/v1/x?y=1") == ExternalDataProviderType::HttpJson &&
                     detect_source("https://u:p@api.example.com/x").name == "api.example.com",
                 "web addresses");
    ok &= expect(type("WSS://live.example.com") == ExternalDataProviderType::WebSocket,
                 "live connections");
    ok &= expect(type("\"C:\\data\\Scores.CSV\"") == ExternalDataProviderType::CsvFile &&
                     detect_source("\"C:\\data\\Scores.CSV\"").name == "Scores",
                 "quoted file paths");
    ok &= expect(type("a.json") == ExternalDataProviderType::JsonFile &&
                     type("feed", " [1]") == ExternalDataProviderType::JsonFile &&
                     type("export.dat", "a;b\n1;2\n") == ExternalDataProviderType::CsvFile &&
                     type("note.txt", "Hello, world\nBye, all\n") ==
                         ExternalDataProviderType::LocalTextFile,
                 "files are recognised by name and content");
    ok &= expect(!detect_source("book.xlsx").error.empty() && !detect_source("  ").error.empty(),
                 "unsupported input is explained");
    return ok;
}

} // namespace

int main()
{
    bool ok = test_links();
    ok &= test_behaviour();
    ok &= test_detection();
    return ok ? 0 : 1;
}
