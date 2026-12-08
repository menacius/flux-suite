#pragma once

#include "external-csv.h"
#include "external-data-types.h"

#include <cctype>
#include <string>

/* Decides what kind of source a pasted address or a dropped file is, so adding
 * one needs no knowledge of provider types. Header-only and free of Qt. */
namespace fxm::external_data {

struct DetectedSource {
    ExternalDataProviderType type = ExternalDataProviderType::None;
    std::string location;
    std::string name;
    /* Why nothing could be added; empty on success. */
    std::string error;
};

inline std::string ascii_lower(std::string text)
{
    for (char &ch : text) {
        if (static_cast<unsigned char>(ch) < 0x80)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}

inline std::string trimmed_location(const std::string &input)
{
    const char *whitespace = " \t\r\n";
    const std::size_t first = input.find_first_not_of(whitespace);
    if (first == std::string::npos)
        return {};
    std::string text = input.substr(first, input.find_last_not_of(whitespace) - first + 1);
    /* "Copy as path" in Windows Explorer adds quotes. */
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"')
        text = text.substr(1, text.size() - 2);
    return text;
}

inline bool is_network_location(const std::string &location)
{
    const std::string lower = ascii_lower(location);
    for (const char *scheme : {"http://", "https://", "ws://", "wss://"}) {
        if (lower.rfind(scheme, 0) == 0)
            return true;
    }
    return false;
}

/* content is the beginning of the file, used when its extension says nothing. */
inline DetectedSource detect_source(const std::string &input, const std::string &content = {})
{
    DetectedSource result;
    result.location = trimmed_location(input);
    if (result.location.empty()) {
        result.error = "Paste a URL or choose a file.";
        return result;
    }
    const std::string lower = ascii_lower(result.location);
    if (is_network_location(result.location)) {
        result.type = lower.rfind("ws", 0) == 0 ? ExternalDataProviderType::WebSocket
                                                : ExternalDataProviderType::HttpJson;
        const std::size_t host = result.location.find("://") + 3;
        const std::size_t end = result.location.find_first_of("/?#", host);
        result.name = result.location.substr(
            host, end == std::string::npos ? std::string::npos : end - host);
        const std::size_t user = result.name.rfind('@');
        if (user != std::string::npos)
            result.name.erase(0, user + 1);
        if (result.name.empty()) {
            result.type = ExternalDataProviderType::None;
            result.error = "The address has no server name.";
        }
        return result;
    }

    const std::size_t slash = result.location.find_last_of("/\\");
    const std::string file =
        slash == std::string::npos ? result.location : result.location.substr(slash + 1);
    const std::size_t dot = file.find_last_of('.');
    const std::string extension =
        dot == std::string::npos ? std::string() : ascii_lower(file.substr(dot + 1));
    result.name = dot == std::string::npos || dot == 0 ? file : file.substr(0, dot);

    if (extension == "csv" || extension == "tsv") {
        result.type = ExternalDataProviderType::CsvFile;
    } else if (extension == "json") {
        result.type = ExternalDataProviderType::JsonFile;
    } else if (extension == "xlsx" || extension == "xls" || extension == "xlsm" ||
               extension == "ods") {
        result.error = "Spreadsheet workbooks are not supported yet. "
                       "Save the sheet as CSV (UTF-8).";
    } else {
        const std::size_t first = content.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
        if (content.find('\0') != std::string::npos) {
            result.error = "This is not a text, CSV or JSON file.";
        } else if (first != std::string::npos &&
                   (content[first] == '{' || content[first] == '[')) {
            result.type = ExternalDataProviderType::JsonFile;
        } else {
            std::string error;
            const CsvDocument document = read_csv(content, error);
            const bool tabular = extension != "txt" && document.rows.size() >= 2 &&
                                 document.rows[0].size() >= 2 &&
                                 document.rows[1].size() == document.rows[0].size();
            result.type = tabular ? ExternalDataProviderType::CsvFile
                                  : ExternalDataProviderType::LocalTextFile;
        }
    }
    return result;
}

} // namespace fxm::external_data
