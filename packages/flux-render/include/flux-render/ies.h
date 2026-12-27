#pragma once

/* Photometric profiles: how strongly a lamp shines in each direction, as its
 * maker measured it (IES LM-63 files, .ies). Plain C++17, no Qt, libobs or D3D,
 * for Flux Render, Flux Motion and its editor.
 *
 * A direction is given in the lamp's own frame: +Z is where the lamp points
 * (0 degrees vertical, straight down for a ceiling lamp), +X is horizontal
 * angle 0 and +Y horizontal angle 90. */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace flux::render {

struct IesProfile {
    /* Samples of table(): around the axis, and from `low` to `high` along it. */
    static constexpr int kAround = 72, kAlong = 180;
    static constexpr std::size_t kMaxText = 2 * 1024 * 1024;

    std::string name; /* of the file, for people */
    std::string text; /* the file itself, so a title carries it */
    std::uint64_t id = 0; /* of the text */

    int type = 1; /* LM-63 photometry: 1 C, 2 B, 3 A */
    std::vector<float> vertical, horizontal; /* degrees, rising */
    std::vector<float> candela;              /* [horizontal][vertical] */
    float peak = 0;                          /* the strongest, candela */

    float low = 0, high = 3.14159265f; /* no light outside these angles from the axis, radians */
    float reach = 0;                   /* the angle where a tenth of the peak is left, radians */
    std::vector<float> table;          /* [around][along], 0..1 */

    /* 0..1 of the peak, straight from the file's own angles. */
    float at(float x, float y, float z) const
    {
        constexpr float kDegrees = 57.2957795f;
        const float length = std::sqrt(x * x + y * y + z * z);
        if (!(length > 0) || peak <= 0)
            return 0;
        x /= length;
        y /= length;
        z /= length;
        float v, h;
        if (type == 1) {
            v = std::acos(std::clamp(z, -1.0f, 1.0f)) * kDegrees;
            h = std::atan2(y, x) * kDegrees;
            if (h < 0)
                h += 360.0f;
            h = fold(h);
        } else if (type == 2) { /* about an axis that lies across the lamp */
            h = std::asin(std::clamp(x, -1.0f, 1.0f)) * kDegrees;
            v = std::atan2(y, z) * kDegrees;
        } else { /* about an upright axis */
            v = std::asin(std::clamp(y, -1.0f, 1.0f)) * kDegrees;
            h = std::atan2(x, z) * kDegrees;
        }
        if (type != 1) { /* a file of one half is the same on the other */
            if (vertical.front() >= 0)
                v = std::abs(v);
            if (horizontal.front() >= 0)
                h = std::abs(h);
            if (horizontal.size() > 1 && (h < horizontal.front() - 0.01f || h > horizontal.back() + 0.01f))
                return 0;
        }
        if (v < vertical.front() - 0.01f || v > vertical.back() + 0.01f)
            return 0;
        std::size_t v0, v1, h0, h1;
        float vt, ht;
        place(vertical, v, v0, v1, vt);
        place(horizontal, h, h0, h1, ht);
        const std::size_t row = vertical.size();
        const float a = candela[h0 * row + v0] * (1 - vt) + candela[h0 * row + v1] * vt;
        const float b = candela[h1 * row + v0] * (1 - vt) + candela[h1 * row + v1] * vt;
        return std::max(0.0f, a * (1 - ht) + b * ht) / peak;
    }

    /* As at(), on a grid of `around` by `along` over low..high: what the
     * shaders look up, straight between the samples. */
    std::vector<float> grid(int around, int along) const
    {
        std::vector<float> result(std::size_t(around) * std::size_t(along));
        for (int i = 0; i < around; ++i) {
            const float turn = 6.28318531f * float(i) / float(around);
            for (int j = 0; j < along; ++j) {
                const float angle = low + (high - low) * float(j) / float(along - 1);
                result[std::size_t(i) * std::size_t(along) + std::size_t(j)] =
                    at(std::sin(angle) * std::cos(turn), std::sin(angle) * std::sin(turn), std::cos(angle));
            }
        }
        return result;
    }

    /* Reads a file's text; without a profile, `error` says why. */
    static std::shared_ptr<const IesProfile> parse(std::string text, std::string name, std::string *error = nullptr)
    {
        const auto fail = [&](const char *why) {
            if (error)
                *error = why;
            return std::shared_ptr<const IesProfile>();
        };
        if (text.size() > kMaxText)
            return fail("The file is too large for an IES profile.");
        const std::size_t tilt = tilt_line(text);
        if (tilt == std::string::npos)
            return fail("This is not an IES file: it has no TILT line.");
        std::size_t line_end = text.find_first_of("\r\n", tilt);
        if (line_end == std::string::npos)
            line_end = text.size();
        const bool include = text.compare(tilt + 5, 7, "INCLUDE") == 0;
        Numbers numbers{text.c_str() + line_end};
        double value = 0, count = 0;
        if (include) { /* how the lamp fades when it is tilted: not used */
            if (!numbers.next(value) || !numbers.next(count) || count < 0 || count > 10000)
                return fail("The TILT part of the file is damaged.");
            for (int i = 0; i < int(count) * 2; ++i)
                if (!numbers.next(value))
                    return fail("The TILT part of the file is damaged.");
        }
        double head[13]; /* lamps, lumens, multiplier, verticals, horizontals, type, units,
                          * width, length, height, ballast, future, watts */
        for (double &h : head)
            if (!numbers.next(h))
                return fail("The file ends too early.");
        if (!(head[3] >= 1 && head[3] <= 4096 && head[4] >= 1 && head[4] <= 4096))
            return fail("The file has no usable number of angles.");
        auto made = std::make_shared<IesProfile>();
        IesProfile &p = *made;
        p.type = head[5] == 2 ? 2 : head[5] == 3 ? 3 : 1;
        const std::size_t verticals = std::size_t(head[3]), horizontals = std::size_t(head[4]);
        const auto angles = [&](std::vector<float> &into, std::size_t many) {
            for (std::size_t i = 0; i < many; ++i) {
                if (!numbers.next(value) || std::abs(value) > 360.0)
                    return false;
                if (i && float(value) <= into.back())
                    return false;
                into.push_back(float(value));
            }
            return true;
        };
        if (!angles(p.vertical, verticals) || !angles(p.horizontal, horizontals))
            return fail("The angles of the file are damaged.");
        p.candela.reserve(verticals * horizontals);
        for (std::size_t i = 0; i < verticals * horizontals; ++i) {
            if (!numbers.next(value))
                return fail("The file ends too early.");
            p.candela.push_back(float(std::max(0.0, value)));
            p.peak = std::max(p.peak, p.candela.back());
        }
        if (!(p.peak > 0) || !std::isfinite(p.peak))
            return fail("The lamp of this file gives no light.");

        /* The angles with light, one step wider so that it fades out there. */
        constexpr int kSteps = 360;
        std::vector<float> ring(kSteps + 1, 0.0f);
        for (int j = 0; j <= kSteps; ++j) {
            const float angle = 3.14159265f * float(j) / kSteps;
            for (int i = 0; i < kAround; ++i) {
                const float turn = 6.28318531f * float(i) / kAround;
                ring[std::size_t(j)] = std::max(
                    ring[std::size_t(j)],
                    p.at(std::sin(angle) * std::cos(turn), std::sin(angle) * std::sin(turn), std::cos(angle)));
            }
        }
        int first = 0, last = kSteps, tenth = kSteps;
        while (first < kSteps && ring[std::size_t(first)] <= 0)
            ++first;
        while (last > first && ring[std::size_t(last)] <= 0)
            --last;
        while (tenth > 0 && ring[std::size_t(tenth)] < 0.1f)
            --tenth;
        p.low = 3.14159265f * float(std::max(0, first - 1)) / kSteps;
        p.high = 3.14159265f * float(std::min(kSteps, last + 1)) / kSteps;
        p.reach = 3.14159265f * float(tenth) / kSteps;
        p.table = p.grid(kAround, kAlong);

        p.id = 14695981039346656037ull;
        for (const char c : text)
            p.id = (p.id ^ std::uint8_t(c)) * 1099511628211ull;
        p.name = std::move(name);
        p.text = std::move(text);
        return made;
    }

    /* parse(), once for all titles and copies of a title that hold the same file. */
    static std::shared_ptr<const IesProfile> shared(std::string text, std::string name, std::string *error = nullptr)
    {
        static std::mutex mutex;
        static std::map<std::string, std::weak_ptr<const IesProfile>> known; /* by name and text */
        std::string key = name + '\n' + text;
        std::lock_guard<std::mutex> lock(mutex);
        for (auto it = known.begin(); it != known.end();)
            it = it->second.expired() ? known.erase(it) : std::next(it);
        if (const auto found = known.find(key); found != known.end())
            if (auto held = found->second.lock())
                return held;
        auto made = parse(std::move(text), std::move(name), error);
        if (made)
            known[std::move(key)] = made;
        return made;
    }

private:
    /* The numbers of a file, apart by blanks or commas. */
    struct Numbers {
        const char *at;
        bool next(double &value)
        {
            while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n' || *at == ',')
                ++at;
            /* By hand: strtod() reads "0,5" or "0.5" as the user's language has it. */
            const char *c = at;
            double sign = 1, whole = 0, scale = 1;
            bool digits = false;
            if (*c == '+' || *c == '-')
                sign = *c++ == '-' ? -1 : 1;
            for (; *c >= '0' && *c <= '9'; ++c, digits = true)
                whole = whole * 10 + (*c - '0');
            if (*c == '.')
                for (++c; *c >= '0' && *c <= '9'; ++c, digits = true)
                    whole += (*c - '0') * (scale /= 10);
            if (!digits)
                return false;
            if (*c == 'e' || *c == 'E') {
                char *end = nullptr;
                const long power = std::strtol(c + 1, &end, 10);
                if (end == c + 1 || power < -60 || power > 60)
                    return false;
                whole *= std::pow(10.0, double(power));
                c = end;
            }
            at = c;
            value = sign * whole;
            return std::isfinite(value);
        }
    };

    static std::size_t tilt_line(const std::string &text)
    {
        for (std::size_t at = text.find("TILT="); at != std::string::npos; at = text.find("TILT=", at + 5))
            if (at == 0 || text[at - 1] == '\n' || text[at - 1] == '\r')
                return at;
        return std::string::npos;
    }

    /* A type C file may leave out what repeats: one plane is all around,
     * 0..90 a quarter, 0..180 or 90..270 a half. */
    float fold(float h) const
    {
        if (horizontal.size() < 2)
            return horizontal.front();
        const float first = horizontal.front(), last = horizontal.back();
        if (first >= 89.0f && last <= 271.0f) {
            if (h < 90.0f)
                h = 180.0f - h;
            else if (h > 270.0f)
                h = 540.0f - h;
            return h;
        }
        if (last <= 181.0f && h > 180.0f)
            h = 360.0f - h;
        if (last <= 91.0f && h > 90.0f)
            h = 180.0f - h;
        return h;
    }

    void place(const std::vector<float> &angles, float value, std::size_t &below, std::size_t &above, float &share) const
    {
        const auto next = std::upper_bound(angles.begin(), angles.end(), value);
        if (next == angles.begin() || next == angles.end()) {
            /* A full turn that stops before 360 goes on to its start. */
            const bool closes = &angles == &horizontal && type == 1 && next == angles.end() &&
                                angles.back() > 271.0f && angles.back() < 359.99f && angles.front() < 0.01f;
            below = next == angles.begin() ? 0 : angles.size() - 1;
            above = closes ? 0 : below;
            share = closes ? (value - angles.back()) / (360.0f - angles.back()) : 0.0f;
            return;
        }
        above = std::size_t(next - angles.begin());
        below = above - 1;
        share = (value - angles[below]) / (angles[above] - angles[below]);
    }
};

} // namespace flux::render
