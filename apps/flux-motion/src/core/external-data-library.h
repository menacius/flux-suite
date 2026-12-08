#pragma once

#include "external-data-types.h"
#include "layer-model.h"
#include "title-data.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

/* External data sources are shared by every title of a scene collection. This
 * library is their authoritative copy; Title::external_data_sources mirrors it
 * for the titles held by the store, and carries only the sources a title needs
 * when it travels in an exported file. Persistence lives with the title store.
 * Header-only and free of Qt so every target can use it. */
namespace fxm::data_library {

using Sources = std::vector<ExternalDataSourceDefinition>;

/* Ids of the sources that anything in the title reads. */
inline std::set<std::string> referenced_source_ids(const Title &title)
{
    std::set<std::string> ids;
    auto add = [&ids](const std::string &id) {
        if (!id.empty())
            ids.insert(id);
    };
    for (const auto &layer : title.layers) {
        if (!layer)
            continue;
        for (const auto &binding : layer->external_bindings)
            add(binding.source_id);
        add(layer->chart_binding.source_id);
    }
    for (const auto &cell : title.live_text_external_bindings)
        add(cell.binding.source_id);
    for (const auto &mapping : title.live_text_table_bindings) {
        add(mapping.source_id);
        for (const auto &column : mapping.columns)
            add(column.binding.source_id);
    }
    return ids;
}

inline bool title_uses_data_sources(const Title &title)
{
    return !referenced_source_ids(title).empty();
}

/* The title's sources that it actually reads, in their stored order. */
inline Sources referenced_sources(const Title &title)
{
    const std::set<std::string> ids = referenced_source_ids(title);
    Sources result;
    for (const auto &source : title.external_data_sources) {
        if (ids.count(source.id))
            result.push_back(source);
    }
    return result;
}

inline void remap_source_ids(Title &title, const std::map<std::string, std::string> &replacements)
{
    if (replacements.empty())
        return;
    auto remap = [&replacements](std::string &id) {
        const auto found = replacements.find(id);
        if (found != replacements.end())
            id = found->second;
    };
    for (auto &layer : title.layers) {
        if (!layer)
            continue;
        for (auto &binding : layer->external_bindings)
            remap(binding.source_id);
        remap(layer->chart_binding.source_id);
    }
    for (auto &cell : title.live_text_external_bindings)
        remap(cell.binding.source_id);
    for (auto &mapping : title.live_text_table_bindings) {
        remap(mapping.source_id);
        for (auto &column : mapping.columns)
            remap(column.binding.source_id);
    }
}

/* Authentication data is never written into titles, projects or the library
 * file. It is kept per user and bound to the server it was entered for. */
inline bool has_secrets(const ExternalDataProviderConfig &provider)
{
    return !provider.authentication_token.empty() || !provider.headers.empty();
}

/* "scheme://host[:port]" of a network location, lower case; empty otherwise. */
inline std::string location_origin(const std::string &location)
{
    const std::size_t scheme_end = location.find("://");
    if (scheme_end == std::string::npos || scheme_end == 0)
        return {};
    const std::size_t host_begin = scheme_end + 3;
    std::size_t host_end = location.find_first_of("/?#", host_begin);
    if (host_end == std::string::npos)
        host_end = location.size();
    std::string authority = location.substr(host_begin, host_end - host_begin);
    const std::size_t user_end = authority.rfind('@');
    if (user_end != std::string::npos)
        authority.erase(0, user_end + 1);
    if (authority.empty())
        return {};
    std::string origin = location.substr(0, host_begin) + authority;
    std::transform(origin.begin(), origin.end(), origin.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return origin;
}

/* Same provider setup. Missing authentication data matches any, because
 * exported files do not carry it. */
inline bool equivalent_providers(const ExternalDataProviderConfig &a,
                                 const ExternalDataProviderConfig &b)
{
    if (!a.authentication_token.empty() && !b.authentication_token.empty() &&
        a.authentication_token != b.authentication_token)
        return false;
    if (!a.headers.empty() && !b.headers.empty() && a.headers != b.headers)
        return false;
    return a.type == b.type && a.enabled == b.enabled && a.location == b.location &&
           a.polling_interval_ms == b.polling_interval_ms &&
           a.refresh_mode == b.refresh_mode && a.rate_limit_ms == b.rate_limit_ms &&
           a.keep_last_value == b.keep_last_value && a.stale_after_ms == b.stale_after_ms &&
           a.root_path == b.root_path && a.timeout_ms == b.timeout_ms &&
           a.retry_count == b.retry_count && a.retry_backoff_ms == b.retry_backoff_ms &&
           a.reconnect_initial_ms == b.reconnect_initial_ms &&
           a.reconnect_max_ms == b.reconnect_max_ms &&
           a.csv_first_row_headers == b.csv_first_row_headers &&
           a.csv_row_index == b.csv_row_index &&
           a.csv_column_mapping == b.csv_column_mapping &&
           a.text_field_path == b.text_field_path && a.manual_values == b.manual_values;
}

inline bool compatible_fields(const ExternalDataSourceDefinition &a,
                              const ExternalDataSourceDefinition &b)
{
    for (const auto &field : a.fields) {
        for (const auto &other : b.fields) {
            if (field.path == other.path && field.type != other.type)
                return false;
        }
    }
    return true;
}

inline bool equivalent_sources(const ExternalDataSourceDefinition &a,
                               const ExternalDataSourceDefinition &b)
{
    return equivalent_providers(a.provider, b.provider) && compatible_fields(a, b);
}

/* Adds what "from" knows and "into" lacks. */
inline void merge_source(ExternalDataSourceDefinition &into,
                         const ExternalDataSourceDefinition &from)
{
    for (const auto &field : from.fields) {
        const bool known = std::any_of(
            into.fields.begin(), into.fields.end(),
            [&field](const ExternalDataFieldDefinition &candidate) {
                return candidate.path == field.path;
            });
        if (!known)
            into.fields.push_back(field);
    }
    if (into.provider.authentication_token.empty())
        into.provider.authentication_token = from.provider.authentication_token;
    if (into.provider.headers.empty())
        into.provider.headers = from.provider.headers;
}

class Library {
public:
    static Library &instance()
    {
        static Library library;
        return library;
    }

    Sources sources() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return sources_;
    }

    /* Increments with every change; persistence keys off it. */
    std::uint64_t revision() const { return revision_.load(std::memory_order_acquire); }

    void replace(Sources sources)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sources_ = std::move(sources);
        changed();
    }

    /* Stores a field of a shared source, so it stays selectable offline. */
    bool pin_field(const std::string &source_id, const ExternalDataFieldDefinition &field)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto source = find_locked(source_id);
        if (source == sources_.end())
            return false;
        for (const auto &existing : source->fields) {
            if (existing.path == field.path)
                return false;
        }
        source->fields.push_back(field);
        changed();
        return true;
    }

    /* Takes in the sources a title arrived with (migration, import, project).
     * Returns the id replacements the title must apply.
     *
     * An unknown source is added, unless an equivalent one already exists under
     * another id. A known id with a different setup keeps both under a new id,
     * except when incoming_wins and this batch has not taken that id yet.
     * "claimed" spans one batch of titles. */
    std::map<std::string, std::string> adopt(const Sources &incoming, bool incoming_wins,
                                             std::set<std::string> &claimed)
    {
        std::map<std::string, std::string> replacements;
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &source : incoming) {
            if (source.id.empty())
                continue;
            const auto same_id = find_locked(source.id);
            if (same_id != sources_.end()) {
                if (equivalent_sources(*same_id, source)) {
                    merge_locked(*same_id, source);
                    claimed.insert(source.id);
                    continue;
                }
                if (incoming_wins && claimed.insert(source.id).second) {
                    ExternalDataSourceDefinition next = source;
                    if (location_origin(next.provider.location) ==
                        location_origin(same_id->provider.location)) {
                        if (next.provider.authentication_token.empty())
                            next.provider.authentication_token =
                                same_id->provider.authentication_token;
                        if (next.provider.headers.empty())
                            next.provider.headers = same_id->provider.headers;
                    }
                    *same_id = std::move(next);
                    changed();
                    continue;
                }
            }
            const bool identifiable = !source.provider.location.empty() ||
                                      !source.provider.manual_values.empty();
            const auto twin = std::find_if(
                sources_.begin(), sources_.end(),
                [&source, identifiable](const ExternalDataSourceDefinition &candidate) {
                    return identifiable && equivalent_sources(candidate, source);
                });
            if (twin != sources_.end()) {
                merge_locked(*twin, source);
                claimed.insert(twin->id);
                replacements[source.id] = twin->id;
                continue;
            }
            ExternalDataSourceDefinition added = source;
            if (same_id != sources_.end()) {
                added.id = unused_id_locked(source.id);
                replacements[source.id] = added.id;
            }
            claimed.insert(added.id);
            sources_.push_back(std::move(added));
            changed();
        }
        return replacements;
    }

private:
    Sources::iterator find_locked(const std::string &id)
    {
        return std::find_if(sources_.begin(), sources_.end(),
                            [&id](const ExternalDataSourceDefinition &source) {
                                return source.id == id;
                            });
    }

    void merge_locked(ExternalDataSourceDefinition &into,
                      const ExternalDataSourceDefinition &from)
    {
        const std::size_t fields = into.fields.size();
        const bool had_token = !into.provider.authentication_token.empty();
        const bool had_headers = !into.provider.headers.empty();
        merge_source(into, from);
        if (fields != into.fields.size() ||
            had_token != !into.provider.authentication_token.empty() ||
            had_headers != !into.provider.headers.empty())
            changed();
    }

    /* Derived from the original id, so processes migrating the same store
     * independently arrive at the same result. */
    std::string unused_id_locked(const std::string &id)
    {
        for (int number = 2;; ++number) {
            const std::string candidate = id + "-" + std::to_string(number);
            if (find_locked(candidate) == sources_.end())
                return candidate;
        }
    }

    void changed() { revision_.fetch_add(1, std::memory_order_acq_rel); }

    mutable std::mutex mutex_;
    Sources sources_;
    std::atomic<std::uint64_t> revision_{0};
};

} // namespace fxm::data_library
