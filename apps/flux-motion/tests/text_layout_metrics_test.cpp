/* Character and paragraph metrics measured on the real Qt layout: signed values
 * must move text, and none of them may silently clamp to zero. */
#include "title-text-layout.h"

#include <QGuiApplication>

#include <cmath>
#include <iostream>

static int failures = 0;

static void expect_near(const char *what, float actual, float expected, float tolerance = 0.75f)
{
    if (std::abs(actual - expected) <= tolerance)
        return;
    ++failures;
    std::cerr << "FAIL " << what << ": expected " << expected << ", got " << actual << '\n';
}

static TextLayoutRequest request_for(const std::string &text)
{
    TextLayoutRequest request;
    request.document.plain_text = text;
    request.document.default_format.font_family = "Arial";
    request.document.default_format.font_size = 48;
    request.document.default_paragraph_format.align_h = 0;
    request.document.default_paragraph_format.align_v = 0;
    request.document.normalize();
    request.max_width = 900.0f;
    request.max_height = 600.0f;
    return request;
}

template <typename Change>
static ImmutableTextLayout build(const std::string &text, Change change)
{
    TextLayoutRequest request = request_for(text);
    change(request.document.default_format, request.document.default_paragraph_format);
    request.document.blocks.clear();
    request.document.normalize();
    return build_text_layout(request);
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const std::string text = "Hello world\nSecond line";
    const auto base = build(text, [](auto &, auto &) {});
    if (!base || base->lines.size() != 2 || base->glyphs.empty()) {
        std::cerr << "FAIL base layout\n";
        return 1;
    }
    const TextLayoutLine &first = base->lines[0];
    const TextLayoutLine &second = base->lines[1];

    for (const float value : {-30.0f, 30.0f}) {
        const auto left = build(text, [&](auto &, auto &p) { p.indent_left = value; });
        expect_near("indent left", left->lines[0].x, first.x + value);
        const auto right = build(text, [&](auto &, auto &p) {
            p.align_h = 2;
            p.indent_right = value;
        });
        expect_near("indent right", right->lines[0].x + right->lines[0].width, 900.0f - value);
        const auto hanging = build(text, [&](auto &, auto &p) { p.indent_first_line = value; });
        expect_near("first line indent", hanging->lines[0].x, first.x + value);
        const auto before = build(text, [&](auto &, auto &p) { p.space_before = value; });
        expect_near("space before", before->lines[1].y, second.y + 2.0f * value);
        const auto after = build(text, [&](auto &, auto &p) { p.space_after = value; });
        expect_near("space after", after->lines[1].y, second.y + value);
        const auto leading = build(text, [&](auto &, auto &p) { p.line_spacing = value; });
        expect_near("leading across a hard break", leading->lines[1].y, second.y + value);

        const auto baseline = build(text, [&](auto &f, auto &) { f.baseline_shift = value; });
        expect_near("baseline shift moves glyphs up", baseline->glyphs[0].y, base->glyphs[0].y - value);
        expect_near("baseline shift keeps line positions", baseline->lines[1].y, second.y);
    }

    for (const float value : {-3.0f, 3.0f}) {
        const auto tracking = build(text, [&](auto &f, auto &) { f.tracking = value; });
        expect_near("tracking", tracking->lines[0].width, first.width + 11.0f * value, 3.5f);
        const auto words = build(text, [&](auto &f, auto &) { f.word_spacing = value; });
        expect_near("word spacing", words->lines[0].width, first.width + value);
    }

    if (failures == 0)
        std::cout << "text layout metrics: ok\n";
    return failures == 0 ? 0 : 1;
}
