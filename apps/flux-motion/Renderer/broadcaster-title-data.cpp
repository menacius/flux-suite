#include "broadcaster-title-data.h"

#include "builtin-templates.h"
#include "cache-manager.h"
#include "external-data.h"
#include "external-data-json.h"
#include "external-data-library.h"
#include "external-data-provider.h"
#include "external-source-detect.h"
#include "host-context-provider.h"
#include "live-text-cue-utils.h"
#include "object3d-mesh.h"
#include "title-data.h"
#include "title-format.h"
#include "title-preview-renderer.h"
#include "title-snapshot.h"
#include "title-source.h"
#include "title-variables-settings.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QTimer>

#include <filesystem>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <set>

using nlohmann::json;

namespace {

constexpr std::size_t kListedFields = 500;
constexpr int kMappingPreviewRows = 20;

std::string json_result(const json &value)
{
    const std::string text = value.dump(-1, ' ', false, json::error_handler_t::replace);
    return "json:" + QByteArray::fromStdString(text).toBase64().toStdString();
}

json json_arg(const std::string &base64)
{
    const QByteArray bytes = QByteArray::fromBase64(QByteArray::fromStdString(base64));
    return json::parse(bytes.constData(), bytes.constData() + bytes.size(), nullptr, false);
}

json qt_to_json(const QJsonValue &value)
{
    const QByteArray bytes = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    const json parsed = json::parse(bytes.constData(), bytes.constData() + bytes.size(), nullptr, false);
    return parsed.is_array() && !parsed.empty() ? parsed[0] : json();
}

QJsonValue json_to_qt(const json &value)
{
    const std::string text = json::array({value}).dump(-1, ' ', false, json::error_handler_t::replace);
    return QJsonDocument::fromJson(QByteArray::fromStdString(text)).array().at(0);
}

std::string str(const json &object, const char *key, const std::string &fallback = {})
{
    if (!object.is_object())
        return fallback;
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : fallback;
}

/* A typed value written as text by the broadcaster: {"type": n, "text": "..."}
 * becomes the value Flux Motion stores, by the rules of its advanced data
 * source window. */
bool parse_typed_text(const std::string &text, ExternalDataType type, ExternalDataValue *value)
{
    const QString trimmed = QString::fromStdString(text).trimmed();
    switch (type) {
    case ExternalDataType::Integer: {
        bool ok = false;
        const qlonglong number = trimmed.toLongLong(&ok);
        if (!ok)
            return false;
        *value = ExternalDataValue::integer(number);
        return true;
    }
    case ExternalDataType::Float: {
        bool ok = false;
        const double number = trimmed.toDouble(&ok);
        if (!ok || !std::isfinite(number))
            return false;
        *value = ExternalDataValue::floating(number);
        return true;
    }
    case ExternalDataType::Boolean: {
        const QString lower = trimmed.toLower();
        if (lower == "true" || lower == "yes" || lower == "on" || lower == "1") {
            *value = ExternalDataValue::boolean(true);
            return true;
        }
        if (lower == "false" || lower == "no" || lower == "off" || lower == "0") {
            *value = ExternalDataValue::boolean(false);
            return true;
        }
        return false;
    }
    case ExternalDataType::Color: {
        uint32_t argb = 0;
        if (!fxm::variables::parse_color_text(text, &argb))
            return false;
        *value = ExternalDataValue::color(argb);
        return true;
    }
    default:
        *value = ExternalDataValue::string(text, type);
        return true;
    }
}

/* Replaces every {"type", "text"} object below `node` with a stored value.
 * Text that does not read as its type is kept as text. */
void normalize_typed_values(json &node)
{
    if (node.is_array()) {
        for (json &item : node)
            normalize_typed_values(item);
        return;
    }
    if (!node.is_object())
        return;
    if (node.contains("text") && node["text"].is_string() && node.contains("type") &&
        node["type"].is_number_integer() && !node.contains("value") && !node.contains("path")) {
        const auto type = static_cast<ExternalDataType>(
            std::clamp(node["type"].get<int>(), 0, int(ExternalDataType::Url)));
        ExternalDataValue value;
        if (!parse_typed_text(node["text"].get<std::string>(), type, &value))
            value = ExternalDataValue::string(node["text"].get<std::string>());
        node = fxm::data_json::value_to_json(value);
        return;
    }
    for (auto &entry : node.items())
        normalize_typed_values(entry.value());
}

/* A stored value as text the broadcaster edits; colours as #AARRGGBB. */
std::string value_text(const ExternalDataValue &value)
{
    if (!value.is_set)
        return {};
    if (value.type == ExternalDataType::Color)
        return QStringLiteral("#%1").arg(value.color_value, 8, 16, QLatin1Char('0')).toUpper().toStdString();
    return external_data_value_to_string(value);
}

/* Adds "text" next to each stored value, so the broadcaster can show and
 * edit it without knowing the stored form. */
void annotate_values(json &node)
{
    if (node.is_array()) {
        for (json &item : node)
            annotate_values(item);
        return;
    }
    if (!node.is_object())
        return;
    if (node.contains("is_set") && node.contains("type") && !node.contains("path")) {
        node["text"] = value_text(fxm::data_json::value_from_json(node));
        return;
    }
    for (auto &entry : node.items())
        annotate_values(entry.value());
}

bool bindable(const Layer &layer)
{
    return layer.type == LayerType::Text || layer.type == LayerType::Clock ||
           layer.type == LayerType::Ticker || layer.type == LayerType::Image;
}

const char *layer_kind(const Layer &layer)
{
    switch (layer.type) {
    case LayerType::Image: return "image";
    case LayerType::Clock: return "clock";
    case LayerType::Ticker: return "ticker";
    default: return "text";
    }
}

std::string main_property(const Layer &layer)
{
    return layer.type == LayerType::Image ? ExternalPropertyPaths::ImagePath : ExternalPropertyPaths::TextContent;
}

std::string layer_label(const Layer &layer)
{
    if (!layer.name.empty())
        return layer.name;
    if (layer.type == LayerType::Image)
        return QFileInfo(QString::fromStdString(layer.image_path)).fileName().toStdString();
    const std::string text = layer.text_content.substr(0, layer.text_content.find('\n'));
    return text.empty() ? std::string("Text") : text;
}

/* The formats offered next to each binding, as in the Flux Motion data
 * sources window. */
json format_presets()
{
    json presets = json::array();
    const auto add = [&presets](const char *label, const std::function<void(ExternalDataFormatterConfig &)> &set) {
        ExternalPropertyBinding binding;
        set(binding.formatter_config);
        presets.push_back({{"label", label}, {"formatter_config", fxm::data_json::binding_to_json(binding)["formatter_config"]}});
    };
    const auto number = [](ExternalDataFormatterConfig &c, int decimals, bool grouping) {
        c.number_format_enabled = true;
        c.decimal_places = decimals;
        c.thousands_separator = grouping;
    };
    add("As received", [](ExternalDataFormatterConfig &) {});
    add("UPPERCASE", [](ExternalDataFormatterConfig &c) { c.text_case = ExternalDataTextCase::Uppercase; });
    add("lowercase", [](ExternalDataFormatterConfig &c) { c.text_case = ExternalDataTextCase::Lowercase; });
    add("Title Case", [](ExternalDataFormatterConfig &c) { c.text_case = ExternalDataTextCase::TitleCase; });
    add("Number: 12", [number](ExternalDataFormatterConfig &c) { number(c, 0, false); });
    add("Number: 12.3", [number](ExternalDataFormatterConfig &c) { number(c, 1, false); });
    add("Number: 12.34", [number](ExternalDataFormatterConfig &c) { number(c, 2, false); });
    add("Number: 12,345", [number](ExternalDataFormatterConfig &c) { number(c, 0, true); });
    add("Time: 21:30", [](ExternalDataFormatterConfig &c) { c.date_time_format = "%H:%M"; });
    add("Date: 31/12/2026", [](ExternalDataFormatterConfig &c) { c.date_time_format = "%d/%m/%Y"; });
    return presets;
}

std::vector<ExternalDataSourceDefinition> sources_from(const json &array)
{
    std::vector<ExternalDataSourceDefinition> sources;
    if (!array.is_array())
        return sources;
    for (json item : array) {
        normalize_typed_values(item);
        ExternalDataSourceDefinition source = fxm::data_json::source_from_json(item);
        if (source.id.empty())
            source.id = TitleDataStore::make_uuid();
        sources.push_back(std::move(source));
    }
    return sources;
}

json sources_json(const std::vector<ExternalDataSourceDefinition> &sources)
{
    json array = json::array();
    for (const auto &source : sources) {
        json item = fxm::data_json::source_to_json(source);
        annotate_values(item);
        array.push_back(std::move(item));
    }
    return array;
}

std::string formatted(const ExternalPropertyBinding &binding)
{
    const ExternalDataValue value = ExternalDataManager::instance().resolve_value(binding, {});
    return format_external_data_value(value, binding.formatter_config, binding.formatter);
}

json table_list(const std::string &sourceId)
{
    json tables = json::array();
    for (const std::string &path : ExternalDataManager::instance().table_paths(sourceId)) {
        std::size_t total = 0;
        const ExternalDataTableSnapshot head =
            ExternalDataManager::instance().table_slice(sourceId, path, 0, 0, &total);
        tables.push_back({{"path", path}, {"rows", total}, {"columns", head.columns}});
    }
    return tables;
}

/* What a source holds now: state, fields with their values, tables and the
 * rows of one of them. */
json source_view(json request)
{
    if (!request.is_object())
        request = json::object();
    const std::string id = str(request, "source");
    ExternalDataViewRequest viewRequest;
    viewRequest.max_table_rows = kExternalDataListedRows;
    viewRequest.filter = str(request, "filter");
    const ExternalDataSourceView view = ExternalDataManager::instance().source_view(id, viewRequest);
    const ExternalDataSourceState &state = view.state;
    json result = {{"source", id},
                   {"state", int(state.connection_state)},
                   {"stateName", external_data_connection_state_name(state.connection_state)},
                   {"error", state.error_message},
                   {"lastUpdate", state.last_update_timestamp_ms},
                   {"totalFields", view.total_fields},
                   {"revision", ExternalDataManager::instance().revision()}};

    json fields = json::array();
    std::set<std::string> listed;
    const bool everyPath = request.value("allPaths", false);
    const auto fieldList = everyPath ? available_external_data_fields(state.definition, viewRequest.filter)
                                     : primary_external_data_fields(state.definition, viewRequest.filter);
    for (const auto &field : fieldList) {
        if (fields.size() >= kListedFields)
            break;
        if (!listed.insert(field.path).second)
            continue;
        ExternalDataFieldState current;
        const bool found = ExternalDataManager::instance().find_field(id, field.path, &current);
        bool authored = false;
        for (const auto &definition : state.definition.fields)
            authored = authored || definition.path == field.path;
        fields.push_back({{"path", field.path},
                          {"name", field.name},
                          {"type", int(field.type)},
                          {"authored", authored},
                          {"value", found && current.has_current_value ? value_text(current.current_value) : std::string()}});
    }
    result["fields"] = std::move(fields);

    json tables = json::array();
    for (const auto &[path, snapshot] : state.tables) {
        const auto total = view.table_rows.find(path);
        tables.push_back({{"path", path},
                          {"rows", total != view.table_rows.end() ? total->second : snapshot.rows.size()},
                          {"columns", snapshot.columns}});
    }
    result["tables"] = std::move(tables);

    std::string table = str(request, "table");
    if (table.empty() && !state.tables.empty())
        table = state.tables.begin()->first;
    const auto found = state.tables.find(table);
    if (found != state.tables.end()) {
        json rows = json::array();
        for (const auto &row : found->second.rows) {
            json cells = json::array();
            for (const std::string &column : found->second.columns) {
                const auto cell = row.values.find(column);
                cells.push_back(cell != row.values.end() ? value_text(cell->second) : std::string());
            }
            rows.push_back(std::move(cells));
        }
        result["table"] = {{"path", table}, {"columns", found->second.columns}, {"rows", std::move(rows)}};
    }

    json shows = json::array();
    if (request.contains("bindings") && request["bindings"].is_array()) {
        for (json item : request["bindings"]) {
            normalize_typed_values(item);
            shows.push_back(formatted(fxm::data_json::binding_from_json(item)));
        }
    }
    result["shows"] = std::move(shows);
    return result;
}

/* The rows a table mapping would make, as its window previews them. */
json mapping_preview(const json &request)
{
    json item = request.is_object() ? request : json::object();
    normalize_typed_values(item);
    const LiveTextTableBinding mapping = fxm::data_json::table_binding_from_json(item);
    std::size_t total = 0;
    const ExternalDataTableSnapshot head =
        ExternalDataManager::instance().table_slice(mapping.source_id, mapping.table_path, 0, 0, &total);
    const std::size_t start = std::size_t(std::max(0, mapping.start_row));
    std::size_t available = total > start ? total - start : 0;
    if (mapping.maximum_rows > 0)
        available = std::min(available, std::size_t(mapping.maximum_rows));
    const ExternalDataTableSnapshot slice = ExternalDataManager::instance().table_slice(
        mapping.source_id, mapping.table_path, start, std::min<std::size_t>(available, 200), nullptr);
    json rows = json::array();
    for (const auto &row : slice.rows) {
        if (int(rows.size()) >= kMappingPreviewRows)
            break;
        json cells = json::array();
        bool empty = true;
        for (const auto &column : mapping.columns) {
            ExternalPropertyBinding binding = column.binding;
            const auto value = row.values.find(binding.field_path);
            if (value != row.values.end()) {
                binding.runtime_value = value->second;
                binding.has_runtime_value = true;
            }
            const std::string text = formatted(binding);
            empty = empty && text.empty();
            cells.push_back(text);
        }
        if (empty && mapping.ignore_empty_rows)
            continue;
        rows.push_back(std::move(cells));
    }
    const ExternalDataSourceState state = ExternalDataManager::instance().source_view(mapping.source_id, {0, 0}).state;
    return {{"total", total},
            {"available", available},
            {"columns", head.columns},
            {"rows", std::move(rows)},
            {"stateName", external_data_connection_state_name(state.connection_state)},
            {"tables", table_list(mapping.source_id)}};
}

/* Table mappings place values by cue column: the columns must be laid out
 * (the Flux Motion dock does it whenever it shows a title). */
bool synchronize_tables(const std::shared_ptr<Title> &title, const std::string &sourceId = {})
{
    const auto exposed = fxm::live_text::exposed_text_layers(title);
    if (exposed.empty())
        return false;
    fxm::live_text::normalize_live_text_rows(title, exposed);
    return synchronize_live_text_table_bindings(*title, sourceId);
}

/* Refreshes the row on air with what its cells read now, without a cue. */
void refresh_active_row(const std::shared_ptr<Title> &title)
{
    if (!title || title->current_cue_row < 0 || title->current_cue_row >= int(title->live_text_rows.size()))
        return;
    title_source_apply_cue_row(title, title->current_cue_row);
    TitleDataStore::instance().touch_runtime_change();
}

QString template_root()
{
    const auto *provider = fxm::host_context_provider();
    QString root = provider ? QString::fromStdString(provider->config_path("template-library"))
                            : QDir::homePath() + QStringLiteral("/Flux Motion Templates");
    QDir().mkpath(root);
    return root;
}

/* The screenshots of the library's templates, as files. */
QDir template_pictures()
{
    const auto *provider = fxm::host_context_provider();
    const QString path = provider ? QString::fromStdString(provider->config_path("template-pictures"))
                                  : QDir::temp().filePath(QStringLiteral("flux-template-pictures"));
    QDir().mkpath(path);
    return QDir(path);
}

QSettings template_settings()
{
    return QSettings(QStringLiteral("FluxMotion"), QStringLiteral("TemplateLibrary"));
}

double hold_time(const Title &title)
{
    const double time = title.playback_mode == 2 ? title.pause_time
                        : title.playback_mode == 1 ? title.loop_start
                                                   : title.duration * 0.5;
    return std::clamp(time, 0.0, std::max(0.0, title.duration));
}

std::string png_base64(const QImage &image)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (image.isNull() || !image.save(&buffer, "PNG"))
        return {};
    return png.toBase64().toStdString();
}

std::string template_screenshot(const Title &title)
{
    const QImage image = render_title_to_image(title, hold_time(title));
    if (image.isNull())
        return {};
    return png_base64(image.scaledToWidth(std::min(image.width(), 1920), Qt::SmoothTransformation));
}

/* The template's screenshot as a file of its own size, which the library's
 * window reads by itself: a full picture of every template would be too much
 * for the command pipe. Written once for each state of the template. */
std::string template_picture(const QDir &pictures, const QFileInfo &file, const QString &key, const QString &base64)
{
    if (base64.isEmpty())
        return {};
    const QByteArray name = QCryptographicHash::hash(
        (key + QLatin1Char('|') + QString::number(file.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|') +
         QString::number(file.size())).toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString path = pictures.filePath(QString::fromLatin1(name) + QStringLiteral(".png"));
    if (!QFileInfo::exists(path)) {
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(QByteArray::fromBase64(base64.toLatin1())) <= 0 ||
            !out.commit())
            return {};
    }
    return path.toStdString();
}

/* One template file, as the Flux Motion template library lists it. */
json template_entry(const QDir &root, const QDir &pictures, const QString &path, const QSet<QString> &favorites)
{
    QJsonObject document;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        document = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject meta = document.value(QStringLiteral("metadata")).toObject();
    const auto field = [&](const char *name) {
        const QString key = QString::fromLatin1(name);
        return meta.value(key).toString(document.value(key).toString()).trimmed();
    };
    const auto or_else = [](const QString &value, const QString &fallback) {
        return value.trimmed().isEmpty() ? fallback : value.trimmed();
    };
    const QString key = root.relativeFilePath(path);
    QString category = field("category");
    if (category.isEmpty() && key.contains(QLatin1Char('/')))
        category = key.section(QLatin1Char('/'), 0, 0);
    const QString other = QStringLiteral("Uncategorized");
    const QJsonObject title = document.value(QStringLiteral("title")).toObject();
    int sceneWindows = 0;
    bool editableText = false;
    QStringList fields;
    for (const QJsonValue &value : title.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject layer = value.toObject();
        if (layer.value(QStringLiteral("use_as_scene_mask")).toBool() ||
            layer.value(QStringLiteral("material_emissive_scene")).toBool())
            ++sceneWindows;
        for (const QJsonValue &edit : layer.value(QStringLiteral("object3d_material_edits")).toArray())
            sceneWindows += edit.toObject().value(QStringLiteral("emission_scene")).toBool() ? 1 : 0;
        const int type = layer.value(QStringLiteral("type")).toInt();
        if (!layer.value(QStringLiteral("expose_text")).toBool())
            continue;
        if (type == int(LayerType::Text) || type == int(LayerType::Ticker))
            editableText = true;
        fields << layer.value(QStringLiteral("name")).toString();
    }
    QJsonObject shot = meta.value(QStringLiteral("screenshot")).toObject();
    if (shot.isEmpty())
        shot = document.value(QStringLiteral("screenshot")).toObject();
    const QString creator = field("creator");
    json fieldNames = json::array();
    for (const QString &name : fields)
        fieldNames.push_back(name.toStdString());
    return {{"path", QDir::toNativeSeparators(path).toStdString()},
            {"key", key.toStdString()},
            {"title", or_else(meta.value(QStringLiteral("title"))
                                  .toString(document.value(QStringLiteral("template_title")).toString()),
                              QFileInfo(path).completeBaseName())
                          .toStdString()},
            {"description", field("description").toStdString()},
            {"creator", creator.toStdString()},
            {"created", field("creation_date").left(10).toStdString()},
            {"series", or_else(field("collection"), or_else(category, other)).toStdString()},
            {"type", or_else(field("subcategory"), or_else(category, other)).toStdString()},
            {"fields", std::move(fieldNames)},
            {"sceneWindows", sceneWindows},
            {"loops", title.value(QStringLiteral("playback_mode")).toInt() == 1},
            {"stinger", title.value(QStringLiteral("graphic_type")).toInt() == int(TitleGraphicType::Stinger)},
            {"editableText", editableText},
            {"builtIn", creator == QStringLiteral("Flux Motion")},
            {"favorite", favorites.contains(key)},
            {"picture", template_picture(pictures, QFileInfo(path), key,
                                         shot.value(QStringLiteral("data_base64")).toString())}};
}

/* Variables as their export document writes them, with what each shows now. */
json variables_json()
{
    auto &store = fxm::variables::Store::instance();
    const std::vector<fxm::variables::Variable> all = store.all();
    const QJsonObject document = QJsonDocument::fromJson(fxm::variables::to_document(all, true)).object();
    json list = qt_to_json(document.value(QStringLiteral("variables")));
    if (!list.is_array())
        list = json::array();
    for (std::size_t i = 0; i < list.size() && i < all.size(); ++i)
        list[i]["current"] = all[i].current();
    return list;
}

bool variables_from(const json &array, std::vector<fxm::variables::Variable> *variables, std::string *error)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QString::fromLatin1(fxm::variables::kDocumentFormat));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("variables"), json_to_qt(array.is_array() ? array : json::array()));
    QString message;
    if (!fxm::variables::parse_document(QJsonDocument(root).toJson(), fxm::variables::Scope::Collection, variables,
                                        &message)) {
        *error = message.toStdString();
        return false;
    }
    return true;
}

} // namespace

BroadcasterTitleData::BroadcasterTitleData(Hooks hooks) : hooks_(std::move(hooks)) {}

BroadcasterTitleData::~BroadcasterTitleData()
{
    if (callback_)
        ExternalDataManager::instance().remove_change_callback(callback_);
}

void BroadcasterTitleData::persistence(bool *background, bool *text)
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    settings.beginGroup(QStringLiteral("TitleDock"));
    *background = settings.value(QStringLiteral("backgroundPersistence"), false).toBool();
    *text = *background && settings.value(QStringLiteral("textPersistence"), false).toBool();
}

/* From a camera's first keyframe to its last, in title seconds; {0, 0} when it
 * stands still. */
static std::pair<double, double> camera_move_range(const TitleCamera &camera)
{
    double begin = 0.0, end = 0.0;
    bool any = false;
    const auto add = [&](const auto &property) {
        for (const auto &key : property.keyframes) {
            begin = any ? std::min(begin, double(key.time)) : double(key.time);
            end = any ? std::max(end, double(key.time)) : double(key.time);
            any = true;
        }
    };
    if (camera.position_3d_path_enabled)
        add(camera.position_3d);
    else
        for (const AnimatedProperty *p : {&camera.position_x, &camera.position_y, &camera.position_z})
            add(*p);
    if (camera.target_3d_path_enabled)
        add(camera.target_3d);
    else
        for (const AnimatedProperty *p : {&camera.target_x, &camera.target_y, &camera.target_z})
            add(*p);
    for (const AnimatedProperty *p :
         {&camera.orientation_x, &camera.orientation_y, &camera.orientation_z, &camera.rotation_x, &camera.rotation_y,
          &camera.rotation_z, &camera.focal_length, &camera.field_of_view, &camera.zoom, &camera.projection_mode})
        add(*p);
    return {std::max(0.0, begin), std::max(0.0, end)};
}

std::string BroadcasterTitleData::title_meta(const Title &title)
{
    /* A graphic with one camera has nothing to choose, but one placed in 3D can
     * still be played and adjusted. */
    json cameras = json::array();
    for (const auto &camera : title.cameras) {
        if (!camera.asset_space_owner_id.empty() ||
            (title_source_selectable_camera_count(title) < 2 && camera.use_canvas_default))
            continue;
        const auto [begin, end] = camera_move_range(camera);
        cameras.push_back({{"id", camera.id},
                           {"name", camera.name.empty() ? camera.id : camera.name},
                           {"begin", begin},
                           {"end", end}});
    }
    json masks = json::array();
    for (const auto &layer : title.layers)
        if (layer && layer->use_as_scene_mask && layer_type_can_be_scene_mask(layer->type))
            masks.push_back({{"id", layer->id}, {"name", layer->name.empty() ? layer->id : layer->name}});
    /* The surfaces that show a scene take the same options. */
    for (const auto &layer : title.layers)
        if (layer && layer_has_scene_surface(*layer))
            for (const fxm::object3d::SceneSurface &surface : fxm::object3d::scene_surfaces(*layer))
                masks.push_back({{"id", surface.id}, {"name", surface.name}, {"surface", true}});
    const json meta = {{"usesData", fxm::data_library::title_uses_data_sources(title)},
                       {"dataEnabled", title.external_data_enabled},
                       {"mappings", title.live_text_table_bindings.size()},
                       {"playbackMode", title.playback_mode},
                       {"portrait", fxm::title_format::has_portrait(title)},
                       {"cameras", cameras},
                       /* Empty: its own timeline switches the cameras. */
                       {"camera", title.active_camera.is_animated() ? std::string() : title.active_camera_id},
                       {"masks", masks},
                       /* The Graphics dock's badges, as the OBS dock draws them. */
                       {"typeIcon", std::filesystem::path(title_type_icon_name(title_display_graphic_type(title)))
                                        .stem().string()},
                       {"layers", title.layers.size()},
                       {"duration", title.duration},
                       {"description", title.description},
                       {"creator", title.creator},
                       {"creationDate", title.creation_date}};
    return QByteArray::fromStdString(meta.dump()).toBase64().toStdString();
}

void BroadcasterTitleData::start()
{
    /* Provider callbacks come from their own threads. */
    callback_ = ExternalDataManager::instance().on_change([this](const ExternalDataUpdate &update) {
        const std::string source = update.source_id;
        const bool table = update.table_changed;
        QMetaObject::invokeMethod(
            QCoreApplication::instance(), [this, source, table] { external_update(source, table); },
            Qt::QueuedConnection);
    });
    timer_ = std::make_unique<QTimer>();
    QObject::connect(timer_.get(), &QTimer::timeout, [this] { tick(); });
    timer_->start(100);
}

/* A source changed: mapped tables make their rows again and the row on air
 * shows the new values, as in the Flux Motion dock. */
void BroadcasterTitleData::external_update(const std::string &sourceId, bool tableChanged)
{
    linkedDirty_ = true;
    if (!tableChanged)
        return;
    std::vector<std::string> changed;
    for (const auto &title : TitleDataStore::instance().titles()) {
        if (!title || title->live_text_table_bindings.empty() || !synchronize_tables(title, sourceId))
            continue;
        refresh_active_row(title);
        CacheManager::instance().refreshLiveCueStructureAsync(title);
        changed.push_back(title->id);
    }
    if (changed.empty())
        return;
    TitleDataStore::instance().touch_runtime_change();
    if (hooks_.changed)
        hooks_.changed(changed);
}

/* Whatever changed a variable (this window, its data source or the Flux
 * Motion editor), the difference against what was last seen decides what
 * happens on air. */
void BroadcasterTitleData::tick()
{
    auto &store = fxm::variables::Store::instance();
    if (linkedDirty_ || store.revision() != linkedRevision_) {
        linkedDirty_ = false;
        refresh_linked_variables();
        linkedRevision_ = store.revision();
    }
    advance_recues();
    const std::uint64_t revision = store.revision();
    const std::string scopeFile = fxm::variables::collection_file().toStdString();
    if (valuesKnown_ && revision == valuesRevision_ && scopeFile == scopeFile_)
        return;
    std::map<std::string, std::string> values;
    for (const auto &variable : store.effective())
        values[variable.name] = variable.current();
    std::vector<std::string> changed;
    if (valuesKnown_ && scopeFile == scopeFile_) {
        for (const auto &[name, value] : values) {
            const auto before = values_.find(name);
            if (before == values_.end() || before->second != value)
                changed.push_back(name);
        }
        for (const auto &[name, value] : values_)
            if (!values.count(name))
                changed.push_back(name);
    } else {
        recues_.clear();
    }
    values_ = std::move(values);
    valuesRevision_ = revision;
    scopeFile_ = scopeFile;
    valuesKnown_ = true;
    if (!changed.empty())
        apply_variables_on_air(changed);
}

void BroadcasterTitleData::apply_variables_on_air(const std::vector<std::string> &names)
{
    auto &store = fxm::variables::Store::instance();
    std::vector<std::string> changed;
    for (const auto &title : TitleDataStore::instance().titles()) {
        if (!title || title->live_text_rows.empty())
            continue;
        bool references = false;
        for (int row = 0; row < int(title->live_text_rows.size()) && !references; ++row)
            references = live_text_row_references_variables(*title, row, names);
        if (!references)
            continue;
        CacheManager::instance().refreshLiveCueStructureAsync(title);
        changed.push_back(title->id);
        const int row = title->current_cue_row;
        if (row < 0 || row >= int(title->live_text_rows.size()))
            continue;
        bool recue = false;
        std::vector<std::string> immediate;
        for (const std::string &name : names) {
            if (!live_text_row_references_variables(*title, row, {name}))
                continue;
            const auto mode = store.on_air_mode(name);
            recue = recue || mode == fxm::variables::OnAir::Recue;
            if (mode == fxm::variables::OnAir::Immediate)
                immediate.push_back(name);
        }
        /* An outro or a queued cue is already under way. */
        if (title->cue_uncue_requested || title->pending_cue_row >= 0)
            continue;
        if (recue && hooks_.uncue) {
            const std::string rowId = live_text_row_id(*title, row);
            hooks_.uncue(title->id);
            if (title->cue_uncue_requested) {
                const auto patience = std::int64_t((std::max(0.0, title->duration) + 5.0) * 1000.0);
                recues_[title->id] = {rowId, QDateTime::currentMSecsSinceEpoch() + patience, false};
            }
        } else if (!immediate.empty()) {
            refresh_active_row(title);
            fxm::variables::OnAirRequests::instance().post(title->id, immediate);
        }
    }
    if (changed.empty())
        return;
    TitleDataStore::instance().touch_runtime_change();
    if (hooks_.changed)
        hooks_.changed(changed);
}

/* Cues a title again once the outro of an automatic uncue has finished. */
void BroadcasterTitleData::advance_recues()
{
    if (recues_.empty())
        return;
    const auto pending = recues_;
    for (const auto &[titleId, recue] : pending) {
        const auto title = TitleDataStore::instance().get_title(titleId);
        int row = -1;
        if (title)
            for (int i = 0; i < int(title->live_text_rows.size()); ++i)
                if (live_text_row_id(*title, i) == recue.rowId) {
                    row = i;
                    break;
                }
        if (row < 0) {
            recues_.erase(titleId);
        } else if (title->current_cue_row < 0 && title->pending_cue_row < 0) {
            recues_.erase(titleId);
            if (hooks_.cue)
                hooks_.cue(titleId, row);
        } else if (!title->cue_uncue_requested) {
            recues_.erase(titleId);
        } else if (!recue.forced && QDateTime::currentMSecsSinceEpoch() > recue.deadline) {
            /* Nothing is playing the outro: a second uncue ends it at once. */
            title->current_cue_row = -1;
            title->pending_cue_row = -1;
            title->cue_uncue_requested = false;
            ++title->cue_revision;
            TitleDataStore::instance().touch_runtime_change();
            recues_[titleId].forced = true;
        }
    }
}

std::optional<std::pair<bool, std::string>> BroadcasterTitleData::handle(const std::string &command,
                                                                        const std::vector<std::string> &args)
{
    using Reply = std::optional<std::pair<bool, std::string>>;
    const auto arg = [&](std::size_t index) { return index < args.size() ? args[index] : std::string(); };
    const auto ok = [](std::string text = {}) -> Reply { return std::make_pair(true, std::move(text)); };
    const auto fail = [](std::string text) -> Reply { return std::make_pair(false, std::move(text)); };
    TitleDataStore &store = TitleDataStore::instance();
    auto &library = fxm::data_library::Library::instance();
    auto &providers = ExternalDataProviderService::instance();

    /* Persistence. */
    if (command == "persistence-get") {
        bool background = false, text = false;
        persistence(&background, &text);
        return ok(json_result({{"background", background}, {"text", text}}));
    }
    if (command == "persistence-set") {
        const bool background = arg(0) == "1";
        QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
        settings.beginGroup(QStringLiteral("TitleDock"));
        settings.setValue(QStringLiteral("backgroundPersistence"), background);
        settings.setValue(QStringLiteral("textPersistence"), background && arg(1) == "1");
        return ok();
    }

    /* Data sources. */
    if (command == "data-detect") {
        std::string head;
        QFile file(QString::fromStdString(fxm::external_data::trimmed_location(arg(0))));
        if (!fxm::external_data::is_network_location(arg(0)) && file.open(QIODevice::ReadOnly))
            head = file.read(64 * 1024).toStdString();
        const auto detected = fxm::external_data::detect_source(arg(0), head);
        if (!detected.error.empty())
            return fail(detected.error);
        ExternalDataSourceDefinition source;
        source.id = TitleDataStore::make_uuid();
        source.name = detected.name;
        source.provider.type = detected.type;
        source.provider.location = detected.location;
        if (detected.type == ExternalDataProviderType::HttpJson)
            source.provider.polling_interval_ms = 5000;
        json item = fxm::data_json::source_to_json(source);
        annotate_values(item);
        return ok(json_result(item));
    }
    if (command == "data-new-id")
        return ok(TitleDataStore::make_uuid());
    if (command == "data-preview") {
        /* The sources being edited read their data, before they are saved. */
        const auto sources = sources_from(json_arg(arg(0)));
        for (const auto &source : sources)
            ExternalDataManager::instance().register_source(source);
        providers.synchronize(sources);
        return ok();
    }
    if (command == "data-cancel") {
        const auto sources = library.sources();
        for (const auto &source : sources)
            ExternalDataManager::instance().register_source(source);
        providers.synchronize(sources);
        return ok();
    }
    if (command == "data-view")
        return ok(json_result(source_view(json_arg(arg(0)))));
    if (command == "data-refresh") {
        if (!arg(0).empty()) {
            providers.connect_source(arg(0));
            providers.refresh_source(arg(0));
        } else {
            providers.refresh_all();
        }
        return ok();
    }
    if (command == "data-connect") {
        if (arg(1) == "1")
            providers.connect_source(arg(0));
        else
            providers.disconnect_source(arg(0));
        return ok();
    }
    if (command == "templates-list") {
        const QString root = template_root();
        fxm::templates::install_builtin_templates(root, template_screenshot);
        const QStringList favoriteList = template_settings().value(QStringLiteral("favorites")).toStringList();
        const QSet<QString> favorites(favoriteList.begin(), favoriteList.end());
        json entries = json::array();
        const QDir pictures = template_pictures();
        const QDir dir(root);
        QDirIterator it(root, {QStringLiteral("*.fxmt"), QStringLiteral("*.fxmp"), QStringLiteral("*.json")},
                        QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext())
            entries.push_back(template_entry(dir, pictures, it.next(), favorites));
        /* Those of templates that are gone or changed. */
        QSet<QString> used;
        for (const json &entry : entries)
            used.insert(QFileInfo(QString::fromStdString(entry["picture"].get<std::string>())).fileName());
        for (const QString &name : pictures.entryList({QStringLiteral("*.png")}, QDir::Files))
            if (!used.contains(name))
                QFile::remove(pictures.filePath(name));
        std::sort(entries.begin(), entries.end(), [](const json &a, const json &b) {
            const int series = QString::compare(QString::fromStdString(a["series"].get<std::string>()),
                                                QString::fromStdString(b["series"].get<std::string>()),
                                                Qt::CaseInsensitive);
            return series != 0 ? series < 0
                               : QString::compare(QString::fromStdString(a["title"].get<std::string>()),
                                                  QString::fromStdString(b["title"].get<std::string>()),
                                                  Qt::CaseInsensitive) < 0;
        });
        return ok(json_result({{"root", QDir::toNativeSeparators(root).toStdString()}, {"entries", entries}}));
    }
    if (command == "template-use") {
        std::string error;
        const auto title = store.import_title(arg(0), &error);
        if (!title)
            return fail(error.empty() ? "The template could not be added." : error);
        if (hooks_.saved)
            hooks_.saved();
        return ok(title->id);
    }
    if (command == "template-favorite") {
        QSettings settings = template_settings();
        QStringList favorites = settings.value(QStringLiteral("favorites")).toStringList();
        const QString key = QString::fromStdString(arg(0));
        favorites.removeAll(key);
        if (arg(1) == "1")
            favorites << key;
        settings.setValue(QStringLiteral("favorites"), favorites);
        return ok();
    }
    if (command == "template-delete") {
        const QString path = QString::fromStdString(arg(0));
        const QDir root(template_root());
        if (root.relativeFilePath(path).startsWith(QStringLiteral("..")))
            return fail("The file is not in the template library.");
        const json entry = template_entry(root, template_pictures(), path, {});
        if (entry.value("builtIn", false))
            return fail("Built-in templates cannot be deleted.");
        if (!QFile::remove(path))
            return fail("The template could not be deleted.");
        return ok();
    }

    /* Variables. */
    if (command == "vars-get") {
        json sources = json::array();
        for (const auto &source : library.sources()) {
            json fields = json::array();
            for (const auto &field : primary_external_data_fields(source)) {
                if (fields.size() >= kExternalDataListedRows)
                    break;
                fields.push_back(field.path);
            }
            sources.push_back({{"id", source.id},
                               {"name", source.name},
                               {"fields", std::move(fields)},
                               {"tables", table_list(source.id)}});
        }
        const auto *provider = fxm::host_context_provider();
        return ok(json_result(
            {{"defaultOnAir", fxm::variables::on_air_name(fxm::variables::Store::instance().default_on_air())},
             {"collection", provider ? provider->project_scope_name() : std::string()},
             {"variables", variables_json()},
             {"sources", std::move(sources)}}));
    }
    if (command == "vars-set") {
        const json document = json_arg(arg(0));
        std::vector<fxm::variables::Variable> variables;
        std::string error;
        if (!document.is_object() || !variables_from(document.value("variables", json::array()), &variables, &error))
            return fail(error.empty() ? "The variables could not be read." : error);
        auto &variableStore = fxm::variables::Store::instance();
        variableStore.set_all(variables);
        variableStore.set_default_on_air(
            fxm::variables::on_air_from_name(QString::fromStdString(str(document, "defaultOnAir"))));
        QString message;
        if (!fxm::variables::save(&message))
            return fail("The variables could not be saved: " + message.toStdString());
        linkedDirty_ = true;
        return ok();
    }
    if (command == "vars-read") {
        /* Reads a variables file for an import; the window merges it. */
        QFile file(QString::fromStdString(arg(0)));
        if (!file.open(QIODevice::ReadOnly))
            return fail("The file could not be opened.");
        std::vector<fxm::variables::Variable> variables;
        QString error;
        int skipped = 0;
        if (!fxm::variables::parse_document(file.readAll(), fxm::variables::Scope::Collection, &variables, &error,
                                            &skipped))
            return fail(error.toStdString());
        const QJsonObject document =
            QJsonDocument::fromJson(fxm::variables::to_document(variables, true)).object();
        return ok(json_result({{"variables", qt_to_json(document.value(QStringLiteral("variables")))},
                               {"skipped", skipped}}));
    }
    if (command == "vars-write") {
        std::vector<fxm::variables::Variable> variables;
        std::string error;
        if (!variables_from(json_arg(arg(1)), &variables, &error))
            return fail(error);
        QFile file(QString::fromStdString(arg(0)));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            file.write(fxm::variables::to_document(variables, true)) < 0)
            return fail("The file could not be written.");
        return ok(std::to_string(variables.size()));
    }

    /* Everything below works on one title. */
    static const std::set<std::string> titled = {"data-load", "data-save",    "data-enabled", "mapping-preview",
                                                 "mapping-set", "mapping-remove", "preview-image",
                                                 "template-save"};
    if (!titled.count(command))
        return std::nullopt;
    if (command == "mapping-preview")
        return ok(json_result(mapping_preview(json_arg(arg(0)))));
    const auto title = store.get_title(arg(0));
    if (!title)
        return fail("The title is no longer in Flux Motion.");

    if (command == "template-save") {
        /* <title id> <category>: the dock's "Save in Template Library". */
        const QDir root(template_root());
        QStringList parts;
        for (QString part : QString::fromStdString(arg(1)).replace('\\', '/').split('/', Qt::SkipEmptyParts)) {
            part = part.trimmed();
            part.remove(QRegularExpression(QStringLiteral("[<>:\"|?*]")));
            if (!part.isEmpty() && part != QStringLiteral(".") && part != QStringLiteral(".."))
                parts << part;
        }
        QString name = QString::fromStdString(title->name);
        name.replace(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*]")), QStringLiteral("_"));
        const QString folder = root.filePath(parts.join('/'));
        QDir().mkpath(folder);
        std::string error;
        if (!store.export_title(title->id, QDir(folder).filePath(name + QStringLiteral(".fxmt")).toStdString(), &error))
            return fail(error.empty() ? "The template could not be saved." : error);
        return ok();
    }

    if (command == "data-load") {
        json layers = json::array();
        for (const auto &layer : title->layers) {
            if (!layer || !bindable(*layer))
                continue;
            json bindings = json::array();
            for (const auto &binding : layer->external_bindings)
                bindings.push_back(fxm::data_json::binding_to_json(binding));
            annotate_values(bindings);
            layers.push_back({{"id", layer->id},
                              {"name", layer_label(*layer)},
                              {"kind", layer_kind(*layer)},
                              {"mainProperty", main_property(*layer)},
                              {"exposed", layer->expose_text},
                              {"bindings", std::move(bindings)}});
        }
        json exposed = json::array();
        for (const auto &layer : fxm::live_text::exposed_text_layers(title))
            if (layer)
                exposed.push_back({{"id", layer->id}, {"name", layer_label(*layer)}, {"kind", layer_kind(*layer)}});
        json mappings = json::array();
        for (const auto &mapping : title->live_text_table_bindings)
            mappings.push_back(fxm::data_json::table_binding_to_json(mapping));
        annotate_values(mappings);
        return ok(json_result({{"title", title->name},
                               {"enabled", title->external_data_enabled},
                               {"sources", sources_json(library.sources())},
                               {"layers", std::move(layers)},
                               {"exposed", std::move(exposed)},
                               {"mappings", std::move(mappings)},
                               {"presets", format_presets()}}));
    }
    if (command == "data-save") {
        /* data-save <title> <{sources, layers: [{id, bindings}], removed: [ids]}>:
         * what the Flux Motion data sources window keeps when it closes. */
        const json document = json_arg(arg(1));
        if (!document.is_object())
            return fail("The data sources could not be read.");
        auto sources = sources_from(document.value("sources", json::array()));
        std::set<std::string> removed;
        for (const json &id : document.value("removed", json::array()))
            if (id.is_string())
                removed.insert(id.get<std::string>());
        std::map<std::string, std::vector<ExternalPropertyBinding>> edited;
        for (json layer : document.value("layers", json::array())) {
            normalize_typed_values(layer);
            std::vector<ExternalPropertyBinding> bindings;
            for (const json &binding : layer.value("bindings", json::array())) {
                ExternalPropertyBinding parsed = fxm::data_json::binding_from_json(binding);
                if (parsed.source_id.empty() || parsed.field_path.empty() || parsed.property_path.empty() ||
                    removed.count(parsed.source_id))
                    continue;
                for (auto &source : sources)
                    if (source.id == parsed.source_id)
                        pin_external_data_field(source, parsed.field_path);
                bindings.push_back(std::move(parsed));
            }
            edited[str(layer, "id")] = std::move(bindings);
        }
        for (const std::string &id : removed) {
            std::vector<std::string> mappings;
            for (const auto &mapping : title->live_text_table_bindings)
                if (mapping.source_id == id)
                    mappings.push_back(mapping.id);
            for (const std::string &mapping : mappings)
                remove_live_text_table_binding(*title, mapping);
        }
        for (auto &layer : title->layers) {
            if (!layer)
                continue;
            auto &list = layer->external_bindings;
            list.erase(std::remove_if(list.begin(), list.end(),
                                      [&](const ExternalPropertyBinding &b) { return removed.count(b.source_id) > 0; }),
                       list.end());
            const auto found = edited.find(layer->id);
            if (found == edited.end())
                continue;
            list.clear();
            for (const auto &binding : found->second)
                set_external_binding(*layer, binding);
        }
        library.replace(sources);
        title->external_data_sources = sources;
        title->external_data_enabled = fxm::data_library::title_uses_data_sources(*title);
        synchronize_tables(title);
        refresh_active_row(title);
        CacheManager::instance().refreshLiveCueStructureAsync(title);
        if (hooks_.saved)
            hooks_.saved();
        return ok();
    }
    if (command == "data-enabled") {
        title->external_data_enabled = arg(1) == "1";
        refresh_active_row(title);
        CacheManager::instance().refreshLiveCueStructureAsync(title);
        if (hooks_.saved)
            hooks_.saved();
        return ok();
    }
    if (command == "mapping-set" || command == "mapping-remove") {
        bool changed = false;
        if (command == "mapping-remove") {
            changed = remove_live_text_table_binding(*title, arg(1), true);
        } else {
            json item = json_arg(arg(1));
            normalize_typed_values(item);
            LiveTextTableBinding mapping = fxm::data_json::table_binding_from_json(item);
            if (mapping.source_id.empty() || mapping.table_path.empty())
                return fail("Choose a source and a table.");
            if (mapping.id.empty())
                mapping.id = TitleDataStore::make_uuid();
            const std::string id = mapping.id;
            auto current = std::find_if(title->live_text_table_bindings.begin(), title->live_text_table_bindings.end(),
                                        [&id](const LiveTextTableBinding &m) { return m.id == id; });
            if (current == title->live_text_table_bindings.end())
                title->live_text_table_bindings.push_back(std::move(mapping));
            else
                *current = std::move(mapping);
            synchronize_tables(title);
            title->external_data_enabled = true;
            changed = true;
        }
        if (changed) {
            refresh_active_row(title);
            CacheManager::instance().refreshLiveCueStructureAsync(title);
            if (hooks_.saved)
                hooks_.saved();
        }
        return ok();
    }
    if (command == "preview-image") {
        /* preview-image <title> <row> <width> [portrait]: the row at the
         * title's hold point, on a copy, without touching what is on air. */
        const auto copy = clone_title_snapshot(title);
        const int row = std::atoi(arg(1).c_str());
        auto exposed = fxm::live_text::exposed_text_layers(copy);
        if (!exposed.empty())
            fxm::live_text::normalize_live_text_rows(copy, exposed);
        /* The columns are matched by id in the other design. */
        if (arg(3) == "portrait") {
            if (!fxm::title_format::project_portrait(*copy))
                return fail("The title has no portrait design.");
            exposed = fxm::live_text::exposed_text_layers(copy);
            if (!exposed.empty())
                fxm::live_text::normalize_live_text_rows(copy, exposed);
        }
        if (!exposed.empty() && row >= 0 && row < int(copy->live_text_rows.size()))
            title_source_apply_cue_row(copy, row);
        static std::uint64_t revision = 1u << 30;
        QImage image = render_title_to_image(*copy, hold_time(*copy), ++revision);
        if (image.isNull())
            return fail("The preview could not be drawn.");
        const int width = std::clamp(std::atoi(arg(2).c_str()), 64, 1920);
        if (image.width() > width)
            image = image.scaledToWidth(width, Qt::SmoothTransformation);
        return ok(png_base64(image));
    }
    return std::nullopt;
}
