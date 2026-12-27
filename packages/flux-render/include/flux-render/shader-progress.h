/* How far the shaders being compiled for the first time are, for all of a
 * process: what its status bar shows. Header only, plain C++17. */
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>

namespace flux::render {

class ShaderProgress {
public:
    struct State {
        std::uint32_t done = 0, total = 0; /* of this round; total 0: nothing compiles */
        double seconds = 0.0;              /* since the round began */
        int percent() const { return total ? static_cast<int>(std::min(done, total) * 100 / total) : 100; }
        /* Loading a set's shaders from the cache takes up to a second: that
         * is not worth a word in a status bar. */
        bool worth_showing() const { return total > 0 && seconds > 1.0; }
        /* Which one is being compiled now, as people count. */
        std::uint32_t current() const { return std::min(done + 1, total); }
    };

    /* One shader on its way, from when it is asked for until this goes. */
    class Ticket {
    public:
        explicit Ticket(std::string id) : id_(std::move(id)) {}
        ~Ticket() { ShaderProgress::instance().end(id_, finished_); }
        Ticket(const Ticket &) = delete;
        Ticket &operator=(const Ticket &) = delete;
        void finish() { finished_ = true; } /* compiled: it is not counted again */

    private:
        std::string id_;
        bool finished_ = false;
    };

    static ShaderProgress &instance()
    {
        /* Never destroyed: a renderer may go after the process's statics. */
        static auto *const progress = new ShaderProgress;
        return *progress;
    }

    /* Null when the process has compiled this one, or is at it: another user
     * of the same shader finds it in the cache. */
    std::shared_ptr<Ticket> begin(const std::string &id)
    {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (!known_.insert(id).second)
                return nullptr;
            const auto now = std::chrono::steady_clock::now();
            /* A frame asks for its next shader only after it has the one
             * before: a short pause is still the same round. */
            if (done_ >= total_ && now - ended_ > kPause) {
                done_ = total_ = 0;
                began_ = now;
            }
            ++total_;
        }
        return std::make_shared<Ticket>(id);
    }

    State state() const
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto now = std::chrono::steady_clock::now();
        if (!total_ || (done_ >= total_ && now - ended_ > kPause))
            return {};
        return {done_, total_, std::chrono::duration<double>(now - began_).count()};
    }

private:
    static constexpr std::chrono::milliseconds kPause{400};

    void end(const std::string &id, bool finished)
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!finished)
            known_.erase(id);
        ++done_;
        ended_ = std::chrono::steady_clock::now();
    }

    mutable std::mutex mutex_;
    std::unordered_set<std::string> known_;
    std::uint32_t done_ = 0, total_ = 0;
    std::chrono::steady_clock::time_point began_{}, ended_{};
};

} // namespace flux::render
