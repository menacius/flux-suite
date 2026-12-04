#pragma once

#include <atomic>
#include <cctype>
#include <cstdint>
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
 * rich-text library) can use it without extra build wiring. */
namespace fxm::variables {

enum class Scope { Collection, Global };

struct Variable {
    std::string name;
    std::string value;
    Scope scope = Scope::Collection;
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
                Variable item{trim(variable.name), variable.value, scope};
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
                    *value = variable.value;
                return true;
            }
        }
        return false;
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
                    spans->push_back({out.size(), out.size() + match->value.size(), match->name});
                out += match->value;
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
                a[i].scope != b[i].scope)
                return false;
        }
        return true;
    }

    mutable std::mutex mutex_;
    std::vector<Variable> variables_;
    std::atomic<uint64_t> revision_{0};
};

inline std::string expand(const std::string &text, std::vector<Span> *spans = nullptr)
{
    return Store::instance().expand(text, spans);
}

} // namespace fxm::variables
