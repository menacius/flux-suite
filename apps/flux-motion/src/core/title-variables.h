#pragma once

#include <atomic>
#include <cctype>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

/* Title variables.
 *
 * A variable is a named text value shared by every title. It belongs either to
 * the current OBS scene collection or, as a global variable, to all of them; a
 * collection variable overrides a global one with the same name. Live text cues (and
 * any other cue string) reference it with the token {!NAME!}; several tokens
 * and ordinary text may be mixed in one cue, e.g. "{!NAME1!} & {!NAME2!}".
 * Tokens are expanded once, at cue-apply time, so the rendered text - and the
 * auto text style rules that run on it - always see the resolved value.
 *
 * Expansion is deliberately single-level: a variable value that itself
 * contains {!X!} is left literal, which makes reference cycles impossible.
 * Unknown variables stay as the literal token so a typo is visible on air
 * rather than silently blank. Header-only so every target (plugin, tests,
 * rich-text library) can use it without extra build wiring.
 *
 * A variable may be linked to an external data source. Its authored value then
 * serves as the fallback, and the value read from the source is runtime state
 * that is never persisted. */
namespace fxm::variables {

enum class Scope { Collection, Global };

/* What a variable holds. The value is always stored as text: a file path for
 * Image and Sound, "#RRGGBB" or "#AARRGGBB" for Color. Tokens therefore expand
 * to that text, which is exactly what an exposed image field, an exposed colour
 * or a chart colour cue accepts. */
enum class Type { Text = 0, Image = 1, Color = 2, Sound = 3 };

inline const char *type_name(Type type)
{
    switch (type) {
    case Type::Image: return "image";
    case Type::Color: return "color";
    case Type::Sound: return "sound";
    default: return "text";
    }
}

/* "#RRGGBB" / "#AARRGGBB" (the # is optional). */
inline bool parse_color_text(const std::string &text, uint32_t *argb = nullptr)
{
    std::string digits = text;
    const size_t first = digits.find_first_not_of(" \t");
    if (first == std::string::npos)
        return false;
    digits = digits.substr(first, digits.find_last_not_of(" \t") - first + 1);
    if (!digits.empty() && digits.front() == '#')
        digits.erase(digits.begin());
    if (digits.size() != 6 && digits.size() != 8)
        return false;
    uint32_t value = 0;
    for (const char c : digits) {
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
        value = value * 16 + static_cast<uint32_t>(
            c <= '9' ? c - '0' : (std::tolower(static_cast<unsigned char>(c)) - 'a' + 10));
    }
    if (digits.size() == 6)
        value |= 0xFF000000u;
    if (argb)
        *argb = value;
    return true;
}

/* What happens to a title on air when a variable it shows changes. */
enum class OnAir {
    Default = 0,   /* follow the global setting */
    Manual = 1,    /* picked up by the next cue */
    Recue = 2,     /* uncue, then cue the same row again */
    Immediate = 3, /* replace the text on air */
};

/* Where a linked variable reads its value. Without a row variable, field_path
 * is a field of the source. With one, field_path is a column of table_path and
 * the row is picked by that variable's value: matched against key_column, or a
 * 1-based row number when key_column is empty. */
struct Link {
    std::string source_id;
    std::string field_path;
    std::string row_variable;
    std::string table_path;
    std::string key_column;

    bool active() const { return !source_id.empty() && !field_path.empty(); }
    bool by_row() const { return active() && !row_variable.empty(); }
    bool operator==(const Link &other) const
    {
        return source_id == other.source_id && field_path == other.field_path &&
               row_variable == other.row_variable && table_path == other.table_path &&
               key_column == other.key_column;
    }
    bool operator!=(const Link &other) const { return !(*this == other); }
};

struct Variable {
    std::string name;
    std::string value;
    Scope scope = Scope::Collection;
    Type type = Type::Text;
    Link link;
    OnAir on_air = OnAir::Default;
    /* Runtime value of a linked variable. */
    std::string resolved;
    bool has_resolved = false;

    const std::string &current() const
    {
        return link.active() && has_resolved ? resolved : value;
    }
};

/* Byte range [start, end) that one expanded {!NAME!} token occupies in the
 * expanded text, in the order the tokens appear in the cue. */
struct Span {
    size_t start = 0;
    size_t end = 0;
    std::string name;
};

inline std::string trim(const std::string &text)
{
    const char *whitespace = " \t\r\n";
    const size_t first = text.find_first_not_of(whitespace);
    if (first == std::string::npos)
        return {};
    const size_t last = text.find_last_not_of(whitespace);
    return text.substr(first, last - first + 1);
}

/* Names compare ignoring ASCII case, so {!NAME1!} and {!Name1!} are the same
 * variable. Non-ASCII letters (Greek) must match exactly. */
inline bool names_equal(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char x = static_cast<unsigned char>(a[i]);
        unsigned char y = static_cast<unsigned char>(b[i]);
        if (x < 0x80) x = static_cast<unsigned char>(std::tolower(x));
        if (y < 0x80) y = static_cast<unsigned char>(std::tolower(y));
        if (x != y)
            return false;
    }
    return true;
}

/* Names may contain any text (Greek included) except the token delimiters. */
inline bool valid_name(const std::string &name)
{
    if (name.empty() || name.size() > 128)
        return false;
    return name.find_first_of("!{}\r\n") == std::string::npos;
}

class Store {
public:
    static Store &instance()
    {
        static Store store;
        return store;
    }

    /* Every stored variable, collection ones first, including global ones that
     * a collection variable currently overrides. */
    std::vector<Variable> all() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return variables_;
    }

    /* The variables tokens actually resolve to: one entry per name. */
    std::vector<Variable> effective() const
    {
        std::vector<Variable> result;
        for (Variable &variable : all()) {
            bool shadowed = false;
            for (const Variable &existing : result)
                shadowed = shadowed || names_equal(existing.name, variable.name);
            if (!shadowed)
                result.push_back(std::move(variable));
        }
        return result;
    }

    std::vector<Variable> table(Scope scope) const
    {
        std::vector<Variable> result;
        for (Variable &variable : all()) {
            if (variable.scope == scope)
                result.push_back(std::move(variable));
        }
        return result;
    }

    /* Replaces one scope and keeps the other. */
    bool set_table(Scope scope, std::vector<Variable> incoming)
    {
        for (Variable &variable : incoming)
            variable.scope = scope;
        for (Variable &variable : all()) {
            if (variable.scope != scope)
                incoming.push_back(std::move(variable));
        }
        return set_all(incoming);
    }

    /* Replaces both scopes. Names are trimmed; invalid, empty and duplicate
     * names within a scope (first wins) are dropped. Returns true when the
     * content changed. */
    bool set_all(const std::vector<Variable> &incoming)
    {
        std::vector<Variable> normalized;
        /* Collection variables are stored first, so the first match of a name
         * is always the one that overrides. */
        for (const Scope scope : {Scope::Collection, Scope::Global}) {
            for (const Variable &variable : incoming) {
                if (variable.scope != scope)
                    continue;
                Variable item = variable;
                item.name = trim(item.name);
                item.scope = scope;
                item.resolved.clear();
                item.has_resolved = false;
                if (!valid_name(item.name))
                    continue;
                bool duplicate = false;
                for (const Variable &existing : normalized)
                    duplicate = duplicate || (existing.scope == scope &&
                                              names_equal(existing.name, item.name));
                if (!duplicate)
                    normalized.push_back(std::move(item));
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const bool changed = !same(variables_, normalized);
        if (changed) {
            /* A variable that keeps its link keeps what it last read. */
            for (Variable &item : normalized) {
                for (const Variable &old : variables_) {
                    if (old.scope == item.scope && old.link == item.link &&
                        names_equal(old.name, item.name)) {
                        item.resolved = old.resolved;
                        item.has_resolved = old.has_resolved;
                        break;
                    }
                }
            }
            variables_ = std::move(normalized);
            revision_.fetch_add(1, std::memory_order_acq_rel);
        }
        return changed;
    }

    bool lookup(const std::string &name, std::string *value) const
    {
        const std::string key = trim(name);
        std::lock_guard<std::mutex> lock(mutex_);
        for (const Variable &variable : variables_) {
            if (names_equal(variable.name, key)) {
                if (value)
                    *value = variable.current();
                return true;
            }
        }
        return false;
    }

    /* Publishes what a linked variable read from its source. Ignored when the
     * variable has been edited since; returns true when its value changed. */
    bool set_resolved(Scope scope, const std::string &name, const Link &link,
                      const std::string &resolved)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Variable &variable : variables_) {
            if (variable.scope != scope || variable.link != link ||
                !names_equal(variable.name, name))
                continue;
            const std::string before = variable.current();
            variable.resolved = resolved;
            variable.has_resolved = true;
            if (variable.current() == before)
                return false;
            revision_.fetch_add(1, std::memory_order_acq_rel);
            return true;
        }
        return false;
    }

    OnAir default_on_air() const
    {
        return static_cast<OnAir>(default_on_air_.load(std::memory_order_acquire));
    }

    bool set_default_on_air(OnAir mode)
    {
        if (mode == OnAir::Default)
            mode = OnAir::Manual;
        return default_on_air_.exchange(static_cast<int>(mode)) != static_cast<int>(mode);
    }

    /* The behaviour of the variable tokens resolve to. */
    OnAir on_air_mode(const std::string &name) const
    {
        const std::string key = trim(name);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const Variable &variable : variables_) {
                if (names_equal(variable.name, key) && variable.on_air != OnAir::Default)
                    return variable.on_air;
                if (names_equal(variable.name, key))
                    break;
            }
        }
        return default_on_air();
    }

    /* Increments whenever the table changes; caches key off it. */
    uint64_t revision() const { return revision_.load(std::memory_order_acquire); }

    std::string expand(const std::string &text, std::vector<Span> *spans = nullptr) const
    {
        if (spans)
            spans->clear();
        if (text.find("{!") == std::string::npos)
            return text;
        std::lock_guard<std::mutex> lock(mutex_);
        std::string out;
        out.reserve(text.size());
        size_t pos = 0;
        while (pos < text.size()) {
            const size_t open = text.find("{!", pos);
            if (open == std::string::npos)
                break;
            const size_t close = text.find("!}", open + 2);
            if (close == std::string::npos)
                break;
            out.append(text, pos, open - pos);
            const std::string name = trim(text.substr(open + 2, close - open - 2));
            const Variable *match = nullptr;
            if (valid_name(name)) {
                for (const Variable &variable : variables_) {
                    if (names_equal(variable.name, name)) {
                        match = &variable;
                        break;
                    }
                }
            }
            if (match) {
                if (spans)
                    spans->push_back({out.size(), out.size() + match->current().size(),
                                      match->name});
                out += match->current();
            } else
                out.append(text, open, close + 2 - open);
            pos = close + 2;
        }
        out.append(text, pos, std::string::npos);
        return out;
    }

private:
    static bool same(const std::vector<Variable> &a, const std::vector<Variable> &b)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].name != b[i].name || a[i].value != b[i].value ||
                a[i].scope != b[i].scope || a[i].type != b[i].type ||
                a[i].link != b[i].link ||
                a[i].on_air != b[i].on_air)
                return false;
        }
        return true;
    }

    mutable std::mutex mutex_;
    std::vector<Variable> variables_;
    std::atomic<uint64_t> revision_{0};
    std::atomic<int> default_on_air_{static_cast<int>(OnAir::Manual)};
};

inline std::string expand(const std::string &text, std::vector<Span> *spans = nullptr)
{
    return Store::instance().expand(text, spans);
}

/* True when text holds a token of any of names. */
inline bool references_any(const std::string &text, const std::vector<std::string> &names)
{
    size_t pos = 0;
    while ((pos = text.find("{!", pos)) != std::string::npos) {
        const size_t close = text.find("!}", pos + 2);
        if (close == std::string::npos)
            break;
        const std::string name = trim(text.substr(pos + 2, close - pos - 2));
        for (const std::string &candidate : names) {
            if (names_equal(candidate, name))
                return true;
        }
        pos = close + 2;
    }
    return false;
}

/* Requests to replace variable text on air. The dock posts them; every source
 * showing the title applies them to the document it has on program, keeping
 * its own sequence number. */
class OnAirRequests {
public:
    static OnAirRequests &instance()
    {
        static OnAirRequests requests;
        return requests;
    }

    uint64_t sequence() const { return sequence_.load(std::memory_order_acquire); }

    void post(const std::string &title_id, std::vector<std::string> names)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t next = sequence_.load(std::memory_order_relaxed) + 1;
        entries_.push_back({next, title_id, std::move(names)});
        while (entries_.size() > 256)
            entries_.pop_front();
        sequence_.store(next, std::memory_order_release);
    }

    /* The names requested for title_id after *seen, which is advanced. */
    std::vector<std::string> take(const std::string &title_id, uint64_t *seen) const
    {
        std::vector<std::string> names;
        std::lock_guard<std::mutex> lock(mutex_);
        for (const Entry &entry : entries_) {
            if (entry.sequence > *seen && entry.title_id == title_id)
                names.insert(names.end(), entry.names.begin(), entry.names.end());
        }
        *seen = sequence_.load(std::memory_order_relaxed);
        return names;
    }

private:
    struct Entry {
        uint64_t sequence;
        std::string title_id;
        std::vector<std::string> names;
    };
    mutable std::mutex mutex_;
    std::deque<Entry> entries_;
    std::atomic<uint64_t> sequence_{0};
};

} // namespace fxm::variables
