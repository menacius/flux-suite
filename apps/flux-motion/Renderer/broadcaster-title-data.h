#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct Title;

/* The parts of the Flux Motion title dock that the Flux Broadcaster Graphics
 * dock edits through the title server: data sources and their bindings,
 * table mappings, variables, the template library, cue persistence and cue
 * previews. Requests come as "req <n> <command> <args>"; objects travel as
 * base64 JSON and come back as "json:" + base64 JSON. It also does what the
 * dock does while it runs: keeps mapped tables and variables on air current.
 * Main thread. */
class BroadcasterTitleData {
public:
    struct Hooks {
        /* Saves an edit made here and tells the broadcaster. */
        std::function<void()> saved;
        /* Something on air changed without a save: these titles' rows. */
        std::function<void(const std::vector<std::string> &titleIds)> changed;
        std::function<void(const std::string &titleId, int row)> cue;
        std::function<void(const std::string &titleId)> uncue;
    };

    explicit BroadcasterTitleData(Hooks hooks);
    ~BroadcasterTitleData();

    /* Starts following data sources and variables. */
    void start();

    /* {ok, result} when the command is one of these, nothing otherwise. */
    std::optional<std::pair<bool, std::string>> handle(const std::string &command,
                                                       const std::vector<std::string> &args);

    /* Base64 JSON for a "meta" line of the title list. */
    static std::string title_meta(const Title &title);

    /* Background and text persistence, as the Flux Motion dock keeps them. */
    static void persistence(bool *background, bool *text);

private:
    void external_update(const std::string &sourceId, bool tableChanged);
    void tick();
    void apply_variables_on_air(const std::vector<std::string> &names);
    void advance_recues();

    Hooks hooks_;
    std::uint64_t callback_ = 0;
    std::unique_ptr<class QTimer> timer_;
    bool linkedDirty_ = true;
    std::uint64_t linkedRevision_ = ~std::uint64_t(0);
    bool valuesKnown_ = false;
    std::uint64_t valuesRevision_ = 0;
    std::string scopeFile_;
    std::map<std::string, std::string> values_;
    struct Recue {
        std::string rowId;
        std::int64_t deadline = 0;
        bool forced = false;
    };
    std::map<std::string, Recue> recues_;
};
