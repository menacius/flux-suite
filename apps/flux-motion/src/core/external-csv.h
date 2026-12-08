#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

/* CSV reading for external data sources. Spreadsheet applications choose the
 * delimiter from the system locale (Greek Excel writes ';'), so it is detected
 * from the content. Header-only and Qt-free; the caller supplies UTF-8. */
namespace fxm::external_data {

using CsvRows = std::vector<std::vector<std::string>>;

/* Parses records from offset begin. max_rows == 0 reads everything; otherwise
 * parsing stops after that many records without checking the rest. */
inline CsvRows parse_csv_rows(const std::string &input, std::size_t begin, char delimiter,
                              std::string &error, std::size_t max_rows = 0)
{
    CsvRows rows;
    std::vector<std::string> row;
    std::string field;
    bool quoted = false;
    for (std::size_t i = begin; i < input.size(); ++i) {
        const char ch = input[i];
        if (quoted) {
            if (ch != '"') {
                field.push_back(ch);
            } else if (i + 1 < input.size() && input[i + 1] == '"') {
                field.push_back('"');
                ++i;
            } else {
                quoted = false;
            }
            continue;
        }
        if (ch == '"' && field.empty()) {
            quoted = true;
        } else if (ch == delimiter) {
            row.push_back(std::move(field));
            field.clear();
        } else if (ch == '\r' || ch == '\n') {
            if (ch == '\r' && i + 1 < input.size() && input[i + 1] == '\n')
                ++i;
            row.push_back(std::move(field));
            field.clear();
            rows.push_back(std::move(row));
            row.clear();
            if (max_rows > 0 && rows.size() >= max_rows)
                return rows;
        } else {
            field.push_back(ch);
        }
    }
    if (quoted) {
        error = "CSV contains an unterminated quoted field.";
        return {};
    }
    if (!field.empty() || !row.empty()) {
        row.push_back(std::move(field));
        rows.push_back(std::move(row));
    }
    while (!rows.empty() && rows.back().size() == 1 && rows.back().front().empty())
        rows.pop_back();
    return rows;
}

/* The delimiter that splits the first record into columns and keeps the most of
 * the following records at that width. Ties go to the earlier candidate, so a
 * single-column file stays comma separated. */
inline char detect_csv_delimiter(const std::string &input, std::size_t begin = 0)
{
    constexpr std::array<char, 4> candidates = {',', ';', '\t', '|'};
    constexpr std::size_t sample_rows = 20;
    char best = ',';
    double best_consistency = 0.0;
    std::size_t best_columns = 1;
    for (const char candidate : candidates) {
        std::string ignored;
        const CsvRows rows = parse_csv_rows(input, begin, candidate, ignored, sample_rows);
        if (rows.empty() || rows.front().size() < 2)
            continue;
        const std::size_t columns = rows.front().size();
        const auto matching = std::count_if(
            rows.begin(), rows.end(),
            [columns](const std::vector<std::string> &row) { return row.size() == columns; });
        const double consistency = static_cast<double>(matching) / static_cast<double>(rows.size());
        if (consistency > best_consistency ||
            (consistency == best_consistency && columns > best_columns)) {
            best = candidate;
            best_consistency = consistency;
            best_columns = columns;
        }
    }
    return best;
}

struct CsvDocument {
    CsvRows rows;
    char delimiter = ',';
};

/* Honors Excel's "sep=;" first line, otherwise detects the delimiter. */
inline CsvDocument read_csv(const std::string &input, std::string &error)
{
    CsvDocument document;
    std::size_t begin = 0;
    const bool declared = input.size() >= 5 && input.compare(0, 4, "sep=") == 0 &&
                          (input.size() == 5 || input[5] == '\r' || input[5] == '\n');
    if (declared) {
        document.delimiter = input[4];
        begin = 5;
        if (begin < input.size() && input[begin] == '\r')
            ++begin;
        if (begin < input.size() && input[begin] == '\n')
            ++begin;
    } else {
        document.delimiter = detect_csv_delimiter(input);
    }
    document.rows = parse_csv_rows(input, begin, document.delimiter, error);
    return document;
}

/* "1.234,5" or "3,5" as a decimal-point number. Text that is not a number with
 * a decimal comma is returned unchanged. */
inline std::string normalize_decimal_comma(const std::string &text)
{
    const std::size_t comma = text.find(',');
    if (comma == std::string::npos || text.find(',', comma + 1) != std::string::npos)
        return text;
    std::string result;
    result.reserve(text.size());
    bool digits = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            digits = true;
            result.push_back(ch);
        } else if (ch == ',') {
            result.push_back('.');
        } else if (ch == '.' && i < comma) {
            continue;
        } else if (ch == '-' || ch == '+' || ch == ' ') {
            result.push_back(ch);
        } else {
            return text;
        }
    }
    return digits ? result : text;
}

} // namespace fxm::external_data
