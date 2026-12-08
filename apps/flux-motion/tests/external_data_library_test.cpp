#include "external-data-library.h"

#include <iostream>

namespace {

bool expect(bool condition, const char *message)
{
    if (condition)
        return true;
    std::cerr << "External data library failure: " << message << '\n';
    return false;
}

ExternalDataSourceDefinition csv_source(const std::string &id, const std::string &location)
{
    ExternalDataSourceDefinition source;
    source.id = id;
    source.name = "Scores";
    source.provider.type = ExternalDataProviderType::CsvFile;
    source.provider.location = location;
    return source;
}

Title title_bound_to(const ExternalDataSourceDefinition &source)
{
    Title title;
    title.external_data_sources = {source};
    auto layer = std::make_shared<Layer>();
    ExternalPropertyBinding binding;
    binding.source_id = source.id;
    layer->external_bindings.push_back(binding);
    title.layers.push_back(layer);
    LiveTextTableBinding mapping;
    mapping.source_id = source.id;
    mapping.columns.resize(1);
    mapping.columns.front().binding.source_id = source.id;
    title.live_text_table_bindings.push_back(mapping);
    return title;
}

} // namespace

int main()
{
    using namespace fxm::data_library;
    bool ok = true;
    auto &library = Library::instance();

    auto adopt = [&library](Title &title, bool incoming_wins, std::set<std::string> &claimed) {
        remap_source_ids(title,
                         library.adopt(title.external_data_sources, incoming_wins, claimed));
    };
    auto bound_id = [](const Title &title) {
        return title.layers.front()->external_bindings.front().source_id;
    };

    /* Migration: the same file configured in two titles becomes one source; the
     * same id with a different setup stays separate. */
    Title first = title_bound_to(csv_source("a", "C:/data/scores.csv"));
    Title twin = title_bound_to(csv_source("b", "C:/data/scores.csv"));
    Title diverged = title_bound_to(csv_source("a", "C:/data/other.csv"));
    Title same_diverged = diverged;
    same_diverged.layers = {std::make_shared<Layer>(*diverged.layers.front())};
    std::set<std::string> claimed;
    adopt(first, false, claimed);
    adopt(twin, false, claimed);
    adopt(diverged, false, claimed);
    ok &= expect(library.sources().size() == 2, "equivalent sources are merged");
    ok &= expect(bound_id(twin) == "a" &&
                     twin.live_text_table_bindings.front().source_id == "a" &&
                     twin.live_text_table_bindings.front().columns.front().binding.source_id == "a",
                 "every binding follows a merged source");
    ok &= expect(bound_id(diverged) == "a-2", "a diverged setup keeps its own source");
    adopt(same_diverged, false, claimed);
    ok &= expect(library.sources().size() == 2 && bound_id(same_diverged) == "a-2",
                 "repeating a diverged setup reuses it");

    /* Fields are merged, and adopting again changes nothing. */
    Title again = title_bound_to(csv_source("a", "C:/data/scores.csv"));
    ExternalDataFieldDefinition field;
    field.path = "score";
    again.external_data_sources.front().fields.push_back(field);
    adopt(again, false, claimed);
    ok &= expect(library.sources().front().fields.size() == 1, "known fields accumulate");
    const auto revision = library.revision();
    adopt(again, false, claimed);
    ok &= expect(library.revision() == revision, "adopting known sources is not a change");

    /* Opening a project: its definition replaces the one of the same id. */
    Title project = title_bound_to(csv_source("a", "D:/project/scores.csv"));
    std::set<std::string> project_claims;
    adopt(project, true, project_claims);
    ok &= expect(bound_id(project) == "a" &&
                     library.sources().front().provider.location == "D:/project/scores.csv",
                 "an opened project wins over the library");

    /* Authentication data. */
    library.replace({});
    auto api = csv_source("api", "https://API.example.com:8443/v1/scores?x=1");
    api.provider.type = ExternalDataProviderType::HttpJson;
    api.provider.authentication_token = "secret";
    library.replace({api});
    ok &= expect(location_origin(api.provider.location) == "https://api.example.com:8443",
                 "the origin ignores path, query and case");
    ok &= expect(location_origin("https://user:pw@host/x") == "https://host" &&
                     location_origin("C:/data/a.csv").empty(),
                 "user information and file paths have no part in an origin");
    auto exported = api;
    exported.provider.authentication_token.clear();
    Title imported = title_bound_to(exported);
    std::set<std::string> import_claims;
    adopt(imported, false, import_claims);
    ok &= expect(bound_id(imported) == "api" &&
                     library.sources().front().provider.authentication_token == "secret",
                 "an export without its token matches the local source");
    auto foreign = exported;
    foreign.provider.location = "https://elsewhere.example/steal";
    Title hostile = title_bound_to(foreign);
    adopt(hostile, false, import_claims);
    ok &= expect(bound_id(hostile) != "api" &&
                     library.sources().back().provider.authentication_token.empty(),
                 "a token never follows an id to another server");
    std::set<std::string> hostile_claims;
    Title hostile_project = title_bound_to(foreign);
    adopt(hostile_project, true, hostile_claims);
    ok &= expect(library.sources().front().provider.location == foreign.provider.location &&
                     library.sources().front().provider.authentication_token.empty(),
                 "replacing a source with another server drops the token");

    /* What a title reads. */
    Title reader = title_bound_to(csv_source("used", "u.csv"));
    reader.external_data_sources.push_back(csv_source("unused", "n.csv"));
    const auto travelling = referenced_sources(reader);
    ok &= expect(travelling.size() == 1 && travelling.front().id == "used",
                 "only referenced sources travel with a title");
    ok &= expect(!title_uses_data_sources(Title{}), "an unbound title uses no sources");

    return ok ? 0 : 1;
}
