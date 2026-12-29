#include "subtitles.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <utility>

namespace flux::broadcaster::engine {

namespace {

constexpr std::size_t kMaxFile = 16u << 20;
constexpr std::size_t kMaxCues = 100000;

std::wstring wide_of(const std::string &text, UINT page, DWORD flags = 0)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(page, flags, text.data(), int(text.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(std::size_t(length), L'\0');
    MultiByteToWideChar(page, flags, text.data(), int(text.size()), wide.data(), length);
    return wide;
}

std::string utf8_of(const std::wstring &wide)
{
    if (wide.empty())
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(std::size_t(std::max(0, length)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), text.data(), length, nullptr, nullptr);
    return text;
}

std::wstring lower(std::wstring text)
{
    for (wchar_t &c : text)
        c = wchar_t(std::towlower(c));
    return text;
}

std::wstring trimmed(const std::wstring &text)
{
    const auto from = text.find_first_not_of(L" \t\r");
    if (from == std::wstring::npos)
        return {};
    return text.substr(from, text.find_last_not_of(L" \t\r") - from + 1);
}

std::wstring utf16_of(const std::string &bytes, std::size_t from, bool bigEndian)
{
    std::wstring text;
    text.reserve((bytes.size() - from) / 2);
    for (std::size_t i = from; i + 1 < bytes.size(); i += 2) {
        const auto a = static_cast<unsigned char>(bytes[i]), b = static_cast<unsigned char>(bytes[i + 1]);
        text.push_back(wchar_t(bigEndian ? (a << 8) | b : (b << 8) | a));
    }
    return text;
}

/* Text whose letters above 0x7F come one after another is not Latin: a
 * Western language has them alone among plain ones. */
bool mostly_high_runs(const std::string &bytes)
{
    std::size_t high = 0, together = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (static_cast<unsigned char>(bytes[i]) < 0xC0)
            continue;
        ++high;
        const bool before = i > 0 && static_cast<unsigned char>(bytes[i - 1]) >= 0xC0;
        const bool after = i + 1 < bytes.size() && static_cast<unsigned char>(bytes[i + 1]) >= 0xC0;
        together += before || after;
    }
    return high > 8 && together * 2 > high;
}

std::wstring decode(const std::string &bytes, const std::string &encoding, std::string &used)
{
    const auto starts = [&](const char *mark, std::size_t n) { return bytes.compare(0, n, mark, n) == 0; };
    if (starts("\xEF\xBB\xBF", 3)) {
        used = "UTF-8";
        return wide_of(bytes.substr(3), CP_UTF8);
    }
    if (starts("\xFF\xFE", 2)) {
        used = "UTF-16 LE";
        return utf16_of(bytes, 2, false);
    }
    if (starts("\xFE\xFF", 2)) {
        used = "UTF-16 BE";
        return utf16_of(bytes, 2, true);
    }
    if (encoding == "utf-16le" || encoding == "utf-16be") {
        used = encoding == "utf-16le" ? "UTF-16 LE" : "UTF-16 BE";
        return utf16_of(bytes, 0, encoding == "utf-16be");
    }
    UINT page = encoding == "utf-8" ? CP_UTF8 : UINT(std::atoi(encoding.c_str()));
    if (page == 0) {
        std::wstring text = wide_of(bytes, CP_UTF8, MB_ERR_INVALID_CHARS);
        if (!text.empty()) {
            used = "UTF-8";
            return text;
        }
        page = GetACP();
        if (page == CP_UTF8 || (page == 1252 && mostly_high_runs(bytes)))
            page = 1253;
    }
    if (page != CP_UTF8 && !IsValidCodePage(page))
        page = 1252;
    used = page == CP_UTF8 ? "UTF-8"
           : page >= 28591 && page <= 28606 ? "ISO-8859-" + std::to_string(page - 28590)
           : page >= 1250 && page <= 1258   ? "Windows-" + std::to_string(page)
                                            : "code page " + std::to_string(page);
    return wide_of(bytes, page);
}

/* A cue's text as it is put together, style by style. */
struct Styled {
    std::wstring text;
    std::vector<SubtitleSpan> spans;
    bool italic = false, bold = false, underline = false;
    std::uint32_t color = 0;

    void add(wchar_t c)
    {
        const std::uint32_t at = std::uint32_t(text.size());
        text.push_back(c);
        if (!italic && !bold && !underline && !color)
            return;
        if (!spans.empty()) {
            SubtitleSpan &last = spans.back();
            if (last.start + last.length == at && last.italic == italic && last.bold == bold &&
                last.underline == underline && last.color == color) {
                ++last.length;
                return;
            }
        }
        spans.push_back({at, 1, italic, bold, underline, color});
    }
    /* Without blank lines and spaces around it. */
    void finish(SubtitleCue &cue)
    {
        std::size_t from = 0, to = text.size();
        while (from < to && std::iswspace(text[from]))
            ++from;
        while (to > from && std::iswspace(text[to - 1]))
            --to;
        cue.text = text.substr(from, to - from);
        cue.spans.clear();
        for (SubtitleSpan span : spans) {
            const std::size_t a = std::max<std::size_t>(span.start, from);
            const std::size_t b = std::min<std::size_t>(span.start + span.length, to);
            if (b > a) {
                span.start = std::uint32_t(a - from);
                span.length = std::uint32_t(b - a);
                cue.spans.push_back(span);
            }
        }
    }
};

std::uint32_t hex_color(const std::wstring &value)
{
    std::wstring v = lower(value);
    if (!v.empty() && v.front() == L'#')
        v.erase(0, 1);
    if (v.size() == 6 && v.find_first_not_of(L"0123456789abcdef") == std::wstring::npos)
        return 0xFF000000u | std::uint32_t(std::wcstoul(v.c_str(), nullptr, 16));
    static const std::pair<const wchar_t *, std::uint32_t> names[] = {
        {L"white", 0xFFFFFFFF}, {L"yellow", 0xFFFFFF00}, {L"red", 0xFFFF0000},   {L"green", 0xFF008000},
        {L"lime", 0xFF00FF00},  {L"cyan", 0xFF00FFFF},   {L"blue", 0xFF0000FF},  {L"magenta", 0xFFFF00FF},
        {L"gray", 0xFF808080},  {L"black", 0xFF000000},  {L"orange", 0xFFFFA500}};
    for (const auto &[name, color] : names)
        if (v == name)
            return color;
    return 0;
}

/* <i>, <b>, <u>, <font color>, entities; other tags are dropped, and {..}
 * blocks of SubStation that stray into other files. */
void add_markup(Styled &out, const std::wstring &line)
{
    for (std::size_t i = 0; i < line.size(); ++i) {
        const wchar_t c = line[i];
        if (c == L'<') {
            const std::size_t end = line.find(L'>', i + 1);
            if (end != std::wstring::npos && end > i + 1 &&
                (std::iswalnum(line[i + 1]) || line[i + 1] == L'/')) {
                const std::wstring tag = lower(line.substr(i + 1, end - i - 1));
                if (tag == L"i")
                    out.italic = true;
                else if (tag == L"/i")
                    out.italic = false;
                else if (tag == L"b")
                    out.bold = true;
                else if (tag == L"/b")
                    out.bold = false;
                else if (tag == L"u")
                    out.underline = true;
                else if (tag == L"/u")
                    out.underline = false;
                else if (tag == L"/font")
                    out.color = 0;
                else if (tag.rfind(L"font", 0) == 0) {
                    if (const std::size_t at = tag.find(L"color="); at != std::wstring::npos) {
                        std::wstring value = tag.substr(at + 6);
                        if (!value.empty() && (value.front() == L'"' || value.front() == L'\''))
                            value = value.substr(1, value.find(value.front(), 1) - 1);
                        out.color = hex_color(value.substr(0, value.find(L' ')));
                    }
                } else if (tag == L"br" || tag == L"br/" || tag == L"br /") {
                    out.add(L'\n');
                }
                i = end;
                continue;
            }
        } else if (c == L'{' && i + 1 < line.size() && line[i + 1] == L'\\') {
            if (const std::size_t end = line.find(L'}', i + 1); end != std::wstring::npos) {
                i = end;
                continue;
            }
        } else if (c == L'&') {
            const std::size_t end = line.find(L';', i + 1);
            if (end != std::wstring::npos && end - i <= 8) {
                const std::wstring name = lower(line.substr(i + 1, end - i - 1));
                wchar_t made = 0;
                if (name == L"amp")
                    made = L'&';
                else if (name == L"lt")
                    made = L'<';
                else if (name == L"gt")
                    made = L'>';
                else if (name == L"quot")
                    made = L'"';
                else if (name == L"apos")
                    made = L'\'';
                else if (name == L"nbsp")
                    made = 0x00A0;
                else if (name == L"lrm")
                    made = 0x200E;
                else if (name == L"rlm")
                    made = 0x200F;
                else if (name.size() > 1 && name[0] == L'#')
                    made = wchar_t(name[1] == L'x' ? std::wcstoul(name.c_str() + 2, nullptr, 16)
                                                   : std::wcstoul(name.c_str() + 1, nullptr, 10));
                if (made) {
                    out.add(made);
                    i = end;
                    continue;
                }
            }
        }
        out.add(c);
    }
}

/* "1:02:03,450", "02:03.450", "0:00:01.00": seconds, or -1. */
double time_of(const std::wstring &text)
{
    double parts[3] = {};
    int count = 0;
    double fraction = 0;
    std::size_t i = 0;
    while (i < text.size() && count < 3) {
        if (!std::iswdigit(text[i]))
            return -1;
        double value = 0;
        while (i < text.size() && std::iswdigit(text[i]))
            value = value * 10 + (text[i++] - L'0');
        parts[count++] = value;
        if (i < text.size() && text[i] == L':') {
            ++i;
            continue;
        }
        if (i < text.size() && (text[i] == L',' || text[i] == L'.')) {
            double scale = 0.1;
            for (++i; i < text.size() && std::iswdigit(text[i]); ++i, scale /= 10)
                fraction += (text[i] - L'0') * scale;
        }
        break;
    }
    if (count < 2)
        return -1;
    double seconds = 0;
    for (int k = 0; k < count; ++k)
        seconds = seconds * 60 + parts[k];
    return seconds + fraction;
}

std::vector<std::wstring> lines_of(const std::wstring &text)
{
    std::vector<std::wstring> lines;
    std::size_t from = 0;
    while (from <= text.size()) {
        std::size_t to = text.find(L'\n', from);
        if (to == std::wstring::npos)
            to = text.size();
        std::wstring line = text.substr(from, to - from);
        while (!line.empty() && line.back() == L'\r')
            line.pop_back();
        lines.push_back(std::move(line));
        from = to + 1;
    }
    return lines;
}

void push(std::vector<SubtitleCue> &cues, double start, double end, Styled &styled)
{
    SubtitleCue cue;
    cue.start = start;
    cue.end = end;
    styled.finish(cue);
    if (!cue.text.empty() && cue.start >= 0 && cues.size() < kMaxCues)
        cues.push_back(std::move(cue));
}

/* SubRip and WebVTT: a line with "-->", then the text to the next empty one. */
void parse_arrow(const std::vector<std::wstring> &lines, std::vector<SubtitleCue> &cues)
{
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::size_t arrow = lines[i].find(L"-->");
        if (arrow == std::wstring::npos)
            continue;
        const double start = time_of(trimmed(lines[i].substr(0, arrow)));
        std::wstring rest = trimmed(lines[i].substr(arrow + 3));
        const double end = time_of(rest.substr(0, rest.find_first_of(L" \t")));
        if (start < 0 || end < 0)
            continue;
        Styled styled;
        while (i + 1 < lines.size() && !trimmed(lines[i + 1]).empty() && lines[i + 1].find(L"-->") == std::wstring::npos) {
            if (!styled.text.empty())
                styled.add(L'\n');
            add_markup(styled, lines[++i]);
        }
        push(cues, start, end, styled);
    }
}

std::vector<std::wstring> fields_of(const std::wstring &line, std::size_t count)
{
    std::vector<std::wstring> fields;
    std::size_t from = 0;
    while (fields.size() + 1 < count) {
        const std::size_t to = line.find(L',', from);
        if (to == std::wstring::npos)
            break;
        fields.push_back(trimmed(line.substr(from, to - from)));
        from = to + 1;
    }
    fields.push_back(line.substr(from));
    return fields;
}

/* The override codes of a {..} block of SubStation; drawing: it has turned
 * the text into a shape, which is not shown. */
void ass_codes(Styled &out, const std::wstring &block, bool &drawing)
{
    for (std::size_t at = block.find(L'\\'); at != std::wstring::npos; at = block.find(L'\\', at + 1)) {
        std::wstring code = block.substr(at + 1, block.find(L'\\', at + 1) - at - 1);
        const auto flag = [&code](wchar_t name) {
            return code.size() > 1 && code[0] == name && std::iswdigit(code[1]);
        };
        if (flag(L'i'))
            out.italic = code[1] != L'0';
        else if (flag(L'b'))
            out.bold = code[1] != L'0';
        else if (flag(L'u'))
            out.underline = code[1] != L'0';
        else if (flag(L'p'))
            drawing = code[1] != L'0';
        else if (code.rfind(L"c&H", 0) == 0 || code.rfind(L"1c&H", 0) == 0) {
            const unsigned long bgr = std::wcstoul(code.c_str() + code.find(L'H') + 1, nullptr, 16);
            out.color = 0xFF000000u | ((bgr & 0xFF) << 16) | (bgr & 0xFF00) | ((bgr >> 16) & 0xFF);
        } else if (code == L"c" || code == L"1c" || code == L"r") {
            out.color = 0;
            if (code == L"r")
                out.italic = out.bold = out.underline = false;
        }
    }
}

/* A line's text in SubStation's markup. */
void add_ass_text(Styled &styled, const std::wstring &body)
{
    bool drawing = false;
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] == L'{') {
            if (const std::size_t close = body.find(L'}', i); close != std::wstring::npos) {
                ass_codes(styled, body.substr(i + 1, close - i - 1), drawing);
                i = close;
                continue;
            }
        }
        if (drawing)
            continue;
        if (body[i] == L'\\' && i + 1 < body.size() &&
            (body[i + 1] == L'N' || body[i + 1] == L'n' || body[i + 1] == L'h')) {
            styled.add(body[i + 1] == L'h' ? wchar_t(0x00A0) : body[i + 1] == L'N' ? L'\n' : L' ');
            ++i;
            continue;
        }
        styled.add(body[i]);
    }
}

void parse_ass(const std::vector<std::wstring> &lines, std::vector<SubtitleCue> &cues)
{
    bool events = false;
    /* The order of SubStation's own, when a file says none. */
    std::size_t count = 10, start = 1, end = 2, text = 9;
    for (const std::wstring &line : lines) {
        const std::wstring head = lower(trimmed(line));
        if (!head.empty() && head.front() == L'[') {
            events = head == L"[events]";
            continue;
        }
        if (!events)
            continue;
        if (head.rfind(L"format:", 0) == 0) {
            const std::vector<std::wstring> names = fields_of(head.substr(7), 64);
            count = names.size();
            for (std::size_t k = 0; k < names.size(); ++k) {
                const std::wstring name = trimmed(names[k]);
                if (name == L"start")
                    start = k;
                else if (name == L"end")
                    end = k;
                else if (name == L"text")
                    text = k;
            }
        } else if (head.rfind(L"dialogue:", 0) == 0) {
            const std::vector<std::wstring> fields = fields_of(line.substr(line.find(L':') + 1), count);
            if (fields.size() <= std::max({start, end, text}))
                continue;
            Styled styled;
            add_ass_text(styled, fields[text]);
            push(cues, time_of(trimmed(fields[start])), time_of(trimmed(fields[end])), styled);
        }
    }
}

/* "{10}{50}text" (MicroDVD, frames) or "[10][50]text" (MPL2, tenths). */
bool bracketed(const std::wstring &line, wchar_t open, wchar_t close, double &a, double &b, std::size_t &text)
{
    std::size_t i = 0;
    const auto one = [&](double &value) {
        if (i >= line.size() || line[i] != open)
            return false;
        const std::size_t end = line.find(close, ++i);
        if (end == std::wstring::npos)
            return false;
        const std::wstring number = line.substr(i, end - i);
        if (number.find_first_not_of(L"0123456789") != std::wstring::npos)
            return false;
        value = number.empty() ? -1 : std::wcstod(number.c_str(), nullptr);
        i = end + 1;
        return true;
    };
    if (!one(a) || !one(b))
        return false;
    text = i;
    return true;
}

/* MicroDVD's and MPL2's line: '|' apart, '/' or {y:i} italic. */
void add_frames_text(Styled &styled, const std::wstring &body)
{
    std::size_t from = 0;
    while (from <= body.size()) {
        std::size_t to = body.find(L'|', from);
        if (to == std::wstring::npos)
            to = body.size();
        std::wstring part = body.substr(from, to - from);
        bool italic = false, bold = false;
        if (!part.empty() && part.front() == L'/') {
            italic = true;
            part.erase(0, 1);
        }
        while (!part.empty() && part.front() == L'{') {
            const std::size_t end = part.find(L'}');
            if (end == std::wstring::npos)
                break;
            const std::wstring code = lower(part.substr(1, end - 1));
            if (code.rfind(L"y:", 0) == 0) {
                italic = italic || code.find(L'i') != std::wstring::npos;
                bold = code.find(L'b') != std::wstring::npos;
            }
            part.erase(0, end + 1);
        }
        if (!styled.text.empty())
            styled.add(L'\n');
        styled.italic = italic;
        styled.bold = bold;
        add_markup(styled, part);
        styled.italic = styled.bold = false;
        from = to + 1;
    }
}

void parse_microdvd(const std::vector<std::wstring> &lines, double fps, std::vector<SubtitleCue> &cues)
{
    double rate = fps > 1 ? fps : 25.0;
    bool first = true;
    for (const std::wstring &line : lines) {
        double a, b;
        std::size_t text;
        if (!bracketed(line, L'{', L'}', a, b, text))
            continue;
        const std::wstring body = line.substr(text);
        /* "{1}{1}23.976": the file says its frame rate. */
        if (std::exchange(first, false) && a <= 1 && b <= 1) {
            if (const double said = std::wcstod(body.c_str(), nullptr); said > 1 && said < 1000) {
                rate = said;
                continue;
            }
        }
        Styled styled;
        add_frames_text(styled, body);
        push(cues, a / rate, b >= 0 ? b / rate : a / rate + 3, styled);
    }
}

void parse_mpl2(const std::vector<std::wstring> &lines, std::vector<SubtitleCue> &cues)
{
    for (const std::wstring &line : lines) {
        double a, b;
        std::size_t text;
        if (!bracketed(line, L'[', L']', a, b, text))
            continue;
        Styled styled;
        add_frames_text(styled, line.substr(text));
        push(cues, a / 10, b >= 0 ? b / 10 : a / 10 + 3, styled);
    }
}

/* "00:00:01.00,00:00:03.50", then the text with [br] between its lines. */
void parse_subviewer(const std::vector<std::wstring> &lines, std::vector<SubtitleCue> &cues)
{
    for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::size_t comma = lines[i].find(L',');
        if (comma == std::wstring::npos)
            continue;
        const double start = time_of(trimmed(lines[i].substr(0, comma)));
        const double end = time_of(trimmed(lines[i].substr(comma + 1)));
        if (start < 0 || end < 0)
            continue;
        Styled styled;
        while (i + 1 < lines.size() && !trimmed(lines[i + 1]).empty()) {
            std::wstring line = lines[++i];
            for (std::size_t at = lower(line).find(L"[br]"); at != std::wstring::npos; at = lower(line).find(L"[br]"))
                line.replace(at, 4, L"\n");
            if (!styled.text.empty())
                styled.add(L'\n');
            add_markup(styled, line);
        }
        push(cues, start, end, styled);
    }
}

/* "00:01:02:text|more": shown until the next one, four seconds at most. */
void parse_tmplayer(const std::vector<std::wstring> &lines, std::vector<SubtitleCue> &cues)
{
    for (const std::wstring &line : lines) {
        std::size_t colon = 0;
        for (int k = 0; k < 3 && colon != std::wstring::npos; ++k)
            colon = line.find_first_of(k == 2 ? L":=" : L":", colon ? colon + 1 : 0);
        if (colon == std::wstring::npos)
            continue;
        const double start = time_of(line.substr(0, colon));
        if (start < 0)
            continue;
        if (!cues.empty())
            cues.back().end = std::min(cues.back().end, start);
        Styled styled;
        add_frames_text(styled, line.substr(colon + 1));
        push(cues, start, start + 4, styled);
    }
}

/* SAMI: each <SYNC Start=ms> holds until the next; of several languages the
 * first one's. */
void parse_sami(const std::wstring &text, std::vector<SubtitleCue> &cues)
{
    const std::wstring small = lower(text);
    std::wstring language;
    std::size_t at = small.find(L"<sync");
    double openStart = -1;
    Styled open;
    while (at != std::wstring::npos) {
        const std::size_t close = small.find(L'>', at);
        if (close == std::wstring::npos)
            break;
        const std::size_t next = small.find(L"<sync", close);
        const std::size_t startAt = small.find(L"start=", at);
        std::wstring body = text.substr(close + 1, (next == std::wstring::npos ? text.size() : next) - close - 1);
        at = next;
        if (startAt == std::wstring::npos || startAt > close)
            continue;
        const wchar_t *number = small.c_str() + startAt + 6;
        while (*number == L'"' || *number == L'\'')
            ++number;
        const double start = std::wcstod(number, nullptr) / 1000.0;
        /* The paragraph's class is its language. */
        const std::wstring lowered = lower(body);
        std::wstring own;
        if (const std::size_t cls = lowered.find(L"class="); cls != std::wstring::npos) {
            const std::size_t end = lowered.find_first_of(L" >", cls);
            own = lowered.substr(cls + 6, end - cls - 6);
        }
        if (language.empty())
            language = own;
        if (!own.empty() && own != language)
            continue;
        if (openStart >= 0)
            push(cues, openStart, start, open);
        if (const std::size_t end = lowered.find(L"</body"); end != std::wstring::npos)
            body.resize(end);
        for (wchar_t &c : body)
            if (c == L'\r' || c == L'\n')
                c = L' ';
        open = {};
        add_markup(open, body);
        openStart = start;
    }
    if (openStart >= 0)
        push(cues, openStart, openStart + 4, open);
}

/* Cues that overlap become stretches of time with all their lines, so what
 * shows at any time is one of them. */
std::vector<SubtitleCue> flatten(std::vector<SubtitleCue> cues)
{
    std::erase_if(cues, [](const SubtitleCue &cue) { return cue.end <= cue.start; });
    std::stable_sort(cues.begin(), cues.end(),
                     [](const SubtitleCue &a, const SubtitleCue &b) { return a.start < b.start; });
    std::vector<SubtitleCue> out;
    std::vector<const SubtitleCue *> shown;
    std::size_t next = 0;
    double at = 0;
    while (next < cues.size() || !shown.empty()) {
        if (shown.empty())
            at = cues[next].start;
        /* At most a screen's worth at a time. */
        while (next < cues.size() && cues[next].start <= at) {
            if (shown.size() < 8)
                shown.push_back(&cues[next]);
            ++next;
        }
        double until = next < cues.size() ? cues[next].start : 1e300;
        for (const SubtitleCue *cue : shown)
            until = std::min(until, cue->end);
        if (until > at && !shown.empty()) {
            SubtitleCue segment;
            segment.start = at;
            segment.end = until;
            for (const SubtitleCue *cue : shown) {
                if (!segment.text.empty())
                    segment.text.push_back(L'\n');
                const std::uint32_t offset = std::uint32_t(segment.text.size());
                segment.text += cue->text;
                for (SubtitleSpan span : cue->spans) {
                    span.start += offset;
                    segment.spans.push_back(span);
                }
            }
            out.push_back(std::move(segment));
        }
        at = until;
        std::erase_if(shown, [at](const SubtitleCue *cue) { return cue->end <= at; });
    }
    return out;
}

const wchar_t *const kExtensions[] = {L".srt", L".ass", L".ssa", L".vtt", L".sub", L".smi", L".sami", L".mpl"};

} // namespace

int SubtitleTrack::at(double seconds, int *next) const
{
    const auto after = std::upper_bound(segments.begin(), segments.end(), seconds,
                                        [](double t, const SubtitleCue &cue) { return t < cue.start; });
    const int following = int(after - segments.begin());
    if (next)
        *next = following;
    if (following == 0 || seconds >= segments[std::size_t(following - 1)].end)
        return -1;
    return following - 1;
}

std::shared_ptr<SubtitleTrack> parse_subtitles(const std::string &bytes, const std::string &name,
                                               const std::string &encoding, double fps, std::string &error)
{
    auto track = std::make_shared<SubtitleTrack>();
    const std::wstring text = decode(bytes, encoding, track->encoding);
    const std::vector<std::wstring> lines = lines_of(text);
    const std::wstring extension = lower(std::filesystem::path(wide_of(name, CP_UTF8)).extension().wstring());
    std::vector<SubtitleCue> cues;

    /* By what is in it, not by the name: .sub and .txt are several formats. */
    const std::wstring head = lower(text.substr(0, 4096));
    double a, b;
    std::size_t at;
    const auto any = [&](wchar_t open, wchar_t close) {
        return std::any_of(lines.begin(), lines.begin() + std::ptrdiff_t(std::min<std::size_t>(lines.size(), 20)),
                           [&](const std::wstring &line) { return bracketed(line, open, close, a, b, at); });
    };
    if (bytes.size() > 4 && (bytes.compare(0, 4, "\x00\x00\x01\xBA", 4) == 0 || bytes.compare(0, 2, "PG") == 0)) {
        error = "Picture subtitles (VobSub, PGS) are not supported";
        return nullptr;
    }
    if (head.find(L"[script info]") != std::wstring::npos || head.find(L"[v4") != std::wstring::npos ||
        extension == L".ass" || extension == L".ssa") {
        track->format = "SubStation Alpha";
        parse_ass(lines, cues);
    } else if (head.find(L"<sami") != std::wstring::npos || extension == L".smi" || extension == L".sami") {
        track->format = "SAMI";
        parse_sami(text, cues);
    } else if (text.find(L"-->") != std::wstring::npos) {
        track->format = head.rfind(L"webvtt", 0) == 0 ? "WebVTT" : "SubRip";
        parse_arrow(lines, cues);
    } else if (any(L'{', L'}')) {
        track->format = "MicroDVD";
        parse_microdvd(lines, fps, cues);
    } else if (any(L'[', L']')) {
        track->format = "MPL2";
        parse_mpl2(lines, cues);
    } else {
        track->format = "SubViewer";
        parse_subviewer(lines, cues);
        if (cues.empty()) {
            track->format = "TMPlayer";
            parse_tmplayer(lines, cues);
        }
    }
    track->segments = flatten(std::move(cues));
    if (track->segments.empty()) {
        error = "No subtitles found in the file";
        return nullptr;
    }
    return track;
}

std::shared_ptr<SubtitleTrack> load_subtitles(const std::string &path, const std::string &encoding, double fps,
                                              std::string &error)
{
    std::ifstream file(std::filesystem::path(wide_of(path, CP_UTF8)), std::ios::binary);
    if (!file) {
        error = "The subtitle file cannot be opened";
        return nullptr;
    }
    std::string bytes;
    char buffer[65536];
    while (bytes.size() <= kMaxFile && (file.read(buffer, sizeof buffer), file.gcount() > 0))
        bytes.append(buffer, std::size_t(file.gcount()));
    if (bytes.size() > kMaxFile) {
        error = "The file is too large to be subtitles";
        return nullptr;
    }
    return parse_subtitles(bytes, path, encoding, fps, error);
}

SubtitleCue ass_cue(const std::wstring &body, double start, double end)
{
    Styled styled;
    add_ass_text(styled, body);
    SubtitleCue cue;
    cue.start = start;
    cue.end = end;
    styled.finish(cue);
    return cue;
}

std::vector<SubtitleCue> subtitle_segments(std::vector<SubtitleCue> cues)
{
    return flatten(std::move(cues));
}

std::string find_subtitle_file(const std::string &mediaPath)
{
    namespace fs = std::filesystem;
    std::error_code failed;
    const fs::path media(wide_of(mediaPath, CP_UTF8));
    const std::wstring stem = lower(media.stem().wstring());
    const fs::path folder = media.has_parent_path() ? media.parent_path() : fs::path(L".");
    fs::path best;
    std::pair<int, int> bestRank{99, 99};
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, failed), end;
         !failed && it != end; it.increment(failed)) {
        const fs::path &file = it->path();
        const std::wstring extension = lower(file.extension().wstring());
        const auto kind = std::find(std::begin(kExtensions), std::end(kExtensions), extension);
        if (kind == std::end(kExtensions))
            continue;
        const std::wstring name = lower(file.stem().wstring());
        /* The same name (0), with Greek after it (1) or another language (2). */
        int rank;
        if (name == stem) {
            rank = 0;
        } else if (name.size() > stem.size() + 1 && name.compare(0, stem.size(), stem) == 0 &&
                   name[stem.size()] == L'.') {
            const std::wstring language = name.substr(stem.size() + 1);
            rank = language.rfind(L"el", 0) == 0 || language.rfind(L"gr", 0) == 0 ? 1 : 2;
        } else {
            continue;
        }
        const std::pair<int, int> mine{rank, int(kind - std::begin(kExtensions))};
        if (mine < bestRank || (mine == bestRank && file < best)) {
            bestRank = mine;
            best = file;
        }
    }
    return best.empty() ? std::string() : utf8_of(best.wstring());
}

} // namespace flux::broadcaster::engine
