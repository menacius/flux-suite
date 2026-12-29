#include "obs-convert.h"

#include "title-store.h"

#include <QCoreApplication>
#include <QDir>
#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTransform>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace obsimport {

namespace {

/* The context of the converter's messages, as lupdate reads it. */
struct ObsImport {
    Q_DECLARE_TR_FUNCTIONS(ObsImport)
};

/* The keys of both formats are plain ASCII. */
QString str(const QJsonObject &o, const char *key, const QString &fallback = {})
{
    return o.value(QLatin1String(key)).toString(fallback);
}
double num(const QJsonObject &o, const char *key, double fallback = 0.0)
{
    return o.value(QLatin1String(key)).toDouble(fallback);
}
bool flag(const QJsonObject &o, const char *key, bool fallback = false)
{
    return o.value(QLatin1String(key)).toBool(fallback);
}
QJsonObject obj(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toObject();
}
QJsonArray arr(const QJsonObject &o, const char *key)
{
    return o.value(QLatin1String(key)).toArray();
}

QJsonObject readJson(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QByteArray bytes = file.readAll();
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    return QJsonDocument::fromJson(bytes).object();
}

/* OBS keeps colours as 0xAABBGGRR. */
QColor obsColor(const QJsonObject &o, const char *key, quint32 fallback, int opacity = 100)
{
    const quint32 v = quint32(qint64(num(o, key, double(fallback))));
    return QColor(int(v & 0xff), int((v >> 8) & 0xff), int((v >> 16) & 0xff), qBound(0, opacity * 255 / 100, 255));
}
double rgbNumber(const QColor &c)
{
    return double((quint32(c.red()) << 16) | (quint32(c.green()) << 8) | quint32(c.blue()));
}

QJsonObject videoFilter(const QString &kind, const QString &name, bool enabled, const QJsonObject &values,
                        const QString &file = {})
{
    QJsonObject f{{QStringLiteral("kind"), kind},
                  {QStringLiteral("name"), name},
                  {QStringLiteral("enabled"), enabled},
                  {QStringLiteral("values"), values}};
    if (!file.isEmpty())
        f.insert(QStringLiteral("file"), file);
    return f;
}

/* "Cam Link 4K:\\?\usb#22vid..." with OBS's escapes (#22 is #, #3A is :). */
QString obsUnescape(QString text)
{
    text.replace(QStringLiteral("#3A"), QStringLiteral(":"));
    text.replace(QStringLiteral("#22"), QStringLiteral("#"));
    return text;
}

/* The device instance, without the interface class at the end: it is the
 * same for DirectShow (OBS) and Media Foundation (Flux Broadcaster). */
QString instancePath(const QString &path)
{
    const int at = path.indexOf(QStringLiteral("#{"));
    return (at < 0 ? path : path.left(at)).toLower();
}

/* ---- text sources, made into graphics ---- */

struct TextLook {
    QString text;
    QFont font;
    QColor color, color2, background, outline;
    bool gradient = false, hasOutline = false, shadow = false;
    double outlineSize = 0;
    int align = 0, valign = 0; /* 0 left/top, 1 middle, 2 right/bottom */
    QSize extents;             /* empty: the text's own size */
    bool wrap = false;
};

/* The box OBS would draw the text in. */
QSize textSize(const TextLook &look)
{
    if (!look.extents.isEmpty())
        return look.extents.boundedTo({8192, 8192});
    const QFontMetricsF metrics(look.font);
    const QStringList lines = look.text.split(QLatin1Char('\n'));
    double widest = 0;
    for (const QString &line : lines)
        widest = std::max(widest, metrics.horizontalAdvance(line));
    const double pad = look.hasOutline ? look.outlineSize : 0.0;
    /* A little room, so that the graphic does not wrap a line OBS did not. */
    const double width = widest + 2 * pad + look.font.pixelSize() * 0.2;
    const double height = (metrics.ascent() + metrics.descent()) * double(lines.size()) + 2 * pad;
    return QSize(int(std::ceil(width)), int(std::ceil(height))).expandedTo({1, 1}).boundedTo({8192, 8192});
}

QString uuid()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QJsonObject still(const QJsonValue &value)
{
    return {{QStringLiteral("keyframes"), QJsonArray()}, {QStringLiteral("static_value"), value}};
}

double argb(const QColor &color)
{
    return double(color.rgba());
}

/* A graphic of one text layer filling it: it holds still once cued. Each
 * further text is a cue row of its own. textFile: the text follows the file. */
QJsonObject textGraphic(const QString &name, const TextLook &look, const QSize &size, int fps,
                        const QStringList &rows, const QString &textFile)
{
    const QString layerId = uuid();
    const QPointF middle(size.width() / 2.0, size.height() / 2.0);
    QJsonObject layer{
        {QStringLiteral("id"), layerId},
        {QStringLiteral("name"), name},
        {QStringLiteral("type"), 0}, /* text */
        {QStringLiteral("visible"), true},
        {QStringLiteral("in_time"), 0.0},
        {QStringLiteral("out_time"), 5.0},
        {QStringLiteral("position"),
         still(QJsonObject{{QStringLiteral("x"), middle.x()}, {QStringLiteral("y"), middle.y()},
                           {QStringLiteral("z"), 0.0}})},
        {QStringLiteral("origin_x"), 0.5},
        {QStringLiteral("origin_y"), 0.5},
        {QStringLiteral("size"),
         still(QJsonObject{{QStringLiteral("x"), size.width()}, {QStringLiteral("y"), size.height()},
                           {QStringLiteral("z"), 0.0}})},
        {QStringLiteral("rect_width"), size.width()},
        {QStringLiteral("rect_height"), size.height()},
        {QStringLiteral("text_content"), look.text},
        {QStringLiteral("font_family"), look.font.family()},
        {QStringLiteral("font_style"), look.font.styleName().isEmpty() ? QStringLiteral("Regular")
                                                                        : look.font.styleName()},
        {QStringLiteral("font_size"), std::min(look.font.pixelSize(), 512)},
        {QStringLiteral("font_bold"), look.font.bold()},
        {QStringLiteral("font_italic"), look.font.italic()},
        {QStringLiteral("text_underline"), look.font.underline()},
        {QStringLiteral("text_strikethrough"), look.font.strikeOut()},
        {QStringLiteral("text_color"), argb(look.color)},
        {QStringLiteral("align_h"), look.align},
        {QStringLiteral("align_v"), look.valign},
        {QStringLiteral("expose_text"), textFile.isEmpty()},
    };
    if (look.gradient) {
        layer.insert(QStringLiteral("fill_type"), 1);
        layer.insert(QStringLiteral("gradient_start_color"), argb(look.color));
        layer.insert(QStringLiteral("gradient_end_color"), argb(look.color2));
        layer.insert(QStringLiteral("gradient_angle"), 90.0);
    }
    if (look.hasOutline && look.outlineSize > 0) {
        layer.insert(QStringLiteral("outline_enabled"), true);
        layer.insert(QStringLiteral("stroke_color"), argb(look.outline));
        layer.insert(QStringLiteral("stroke_width"), look.outlineSize);
    }
    if (look.background.alpha() > 0) {
        QColor solid = look.background;
        solid.setAlpha(255);
        layer.insert(QStringLiteral("background_enabled"), true);
        layer.insert(QStringLiteral("background_color"), argb(solid));
        layer.insert(QStringLiteral("background_opacity"), look.background.alphaF());
    }
    if (look.shadow) {
        layer.insert(QStringLiteral("shadow_enabled"), true);
        layer.insert(QStringLiteral("shadow_angle"), 45.0);
        layer.insert(QStringLiteral("shadow_distance"), look.font.pixelSize() / 16.0);
    }
    QJsonObject title{
        {QStringLiteral("id"), uuid()},
        {QStringLiteral("name"), name},
        {QStringLiteral("schema_version"), 6},
        {QStringLiteral("development_version"), 265},
        {QStringLiteral("graphic_type"), 1},
        {QStringLiteral("width"), size.width()},
        {QStringLiteral("height"), size.height()},
        {QStringLiteral("frame_rate"), fps},
        {QStringLiteral("duration"), 5.0},
        {QStringLiteral("loop_start"), 1.0},
        {QStringLiteral("loop_end"), 4.0},
        {QStringLiteral("playback_mode"), 2},
        {QStringLiteral("pause_time"), 1.0},
    };
    if (!textFile.isEmpty()) {
        const QString source = uuid();
        title.insert(QStringLiteral("external_data_enabled"), true);
        title.insert(
            QStringLiteral("external_data_sources"),
            QJsonArray{QJsonObject{
                {QStringLiteral("id"), source},
                {QStringLiteral("name"), name},
                {QStringLiteral("provider"),
                 QJsonObject{{QStringLiteral("type"), 5},
                             {QStringLiteral("enabled"), true},
                             {QStringLiteral("location"), textFile},
                             {QStringLiteral("refresh_mode"), 1},
                             {QStringLiteral("text_field_path"), QStringLiteral("text")}}},
                {QStringLiteral("fields"),
                 QJsonArray{QJsonObject{{QStringLiteral("path"), QStringLiteral("text")},
                                        {QStringLiteral("name"), QStringLiteral("Text")},
                                        {QStringLiteral("type"), 0}}}}}});
        layer.insert(QStringLiteral("external_bindings"),
                     QJsonArray{QJsonObject{{QStringLiteral("enabled"), true},
                                            {QStringLiteral("property_path"), QStringLiteral("text.content")},
                                            {QStringLiteral("source_id"), source},
                                            {QStringLiteral("field_path"), QStringLiteral("text")}}});
    } else {
        QJsonArray cues, ids;
        for (const QString &row : rows) {
            cues.append(QJsonArray{row});
            ids.append(uuid());
        }
        title.insert(QStringLiteral("live_text_rows"), cues);
        title.insert(QStringLiteral("live_text_row_ids"), ids);
        title.insert(QStringLiteral("live_text_column_order"), QJsonArray{layerId});
    }
    title.insert(QStringLiteral("layers"), QJsonArray{layer});
    return title;
}

QString readText(const QString &path, bool *found)
{
    QFile file(path);
    *found = file.open(QIODevice::ReadOnly);
    if (!*found)
        return {};
    const QByteArray bytes = file.read(64 * 1024);
    if (bytes.startsWith("\xFF\xFE"))
        return QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes.constData() + 2), (bytes.size() - 2) / 2);
    QString text = QString::fromUtf8(bytes);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    text.remove(QLatin1Char('\r'));
    while (text.endsWith(QLatin1Char('\n')))
        text.chop(1);
    return text;
}

QFont obsFont(const QJsonObject &settings, int defaultSize)
{
    const QJsonObject f = obj(settings, "font");
    QFont font(str(f, "face", QStringLiteral("Arial")));
    const int styles = int(num(f, "flags"));
    if (const QString style = str(f, "style"); !style.isEmpty())
        font.setStyleName(style);
    font.setBold(styles & 1);
    font.setItalic(styles & 2);
    font.setUnderline(styles & 4);
    font.setStrikeOut(styles & 8);
    /* OBS's size is the line's height, Qt's pixel size the em square. */
    const int size = std::clamp(int(num(f, "size", defaultSize)), 4, 2000);
    font.setPixelSize(1000);
    const QFontMetricsF metrics(font);
    const double cell = metrics.ascent() + metrics.descent();
    font.setPixelSize(std::max(1, int(std::lround(size * 1000.0 / (cell > 0 ? cell : 1150.0)))));
    return font;
}

/* ---- the collection ---- */

/* Where an OBS item draws: its alignment point, the signed size of what it
 * draws there and its turn. */
struct Placed {
    QPointF at;
    double width = 0, height = 0, rotation = 0;
    double alignX = 0, alignY = 0; /* 0, 0.5, 1 */
};

double alignAxis(int align, int low, int high)
{
    return (align & low) ? 0.0 : (align & high) ? 1.0 : 0.5;
}

QPointF turned(const QPointF &p, double degrees)
{
    const double a = degrees * 3.14159265358979 / 180.0, c = std::cos(a), s = std::sin(a);
    return {p.x() * c - p.y() * s, p.x() * s + p.y() * c};
}

class Collection {
public:
    Collection(const QJsonObject &root, const Context &context, Result &result)
        : m_root(root), m_context(context), m_result(result)
    {
        for (const char *key : {"sources", "groups"})
            for (const QJsonValue &value : arr(root, key)) {
                const QJsonObject source = value.toObject();
                if (const QString uuid = str(source, "uuid"); !uuid.isEmpty())
                    m_byUuid.insert(uuid, source);
                m_byName.insert(str(source, "name"), source);
            }
        const QJsonObject resolution = obj(root, "resolution");
        m_canvas = QSize(int(num(resolution, "x", context.canvas.width())),
                         int(num(resolution, "y", context.canvas.height())));
        if (m_canvas.isEmpty())
            m_canvas = context.canvas;
    }

    void run()
    {
        numberScenes();
        globalAudio();
        convertScenes();
        const QJsonArray transitions = convertTransitions();
        QJsonObject out{{QStringLiteral("format"), 1},
                        {QStringLiteral("canvases"), QJsonArray()},
                        {QStringLiteral("viewCanvas"), 0},
                        {QStringLiteral("transitionMs"), int(num(m_root, "transition_duration", 300))},
                        {QStringLiteral("transitions"), transitions},
                        {QStringLiteral("transition"),
                         m_transitionIds.value(str(m_root, "current_transition"), 2)},
                        {QStringLiteral("hotkeys"), QJsonObject()}};
        const int program = m_sceneIds.value(str(m_root, "current_program_scene"),
                                             m_sceneIds.value(str(m_root, "current_scene")));
        out.insert(QStringLiteral("program"), program);
        out.insert(QStringLiteral("preview"), m_sceneIds.value(str(m_root, "current_scene"), program));
        quickTransitions(out);
        sceneTransitions(out);
        downstreamKeyers(out);
        out.insert(QStringLiteral("scenes"), m_scenes);
        out.insert(QStringLiteral("sources"), m_sources);
        m_result.json = out;

        const QJsonObject modules = obj(m_root, "modules");
        if (!arr(obj(modules, "advanced-scene-switcher"), "macros").isEmpty())
            note(ObsImport::tr("Advanced Scene Switcher macros are not imported: set them up in Scene Automations."));
        if (!arr(m_root, "canvases").isEmpty())
            note(ObsImport::tr("Additional canvases (vertical) are not imported."));
        if (m_canvas != m_context.canvas)
            note(ObsImport::tr("This collection was made for a %1×%2 canvas: use a profile of that size.")
                     .arg(m_canvas.width())
                     .arg(m_canvas.height()));
    }

private:
    void note(const QString &text)
    {
        if (!m_result.notes.contains(text))
            m_result.notes << text;
    }

    QJsonObject find(const QJsonObject &item) const
    {
        const auto byUuid = m_byUuid.constFind(str(item, "source_uuid"));
        return byUuid != m_byUuid.constEnd() ? *byUuid : m_byName.value(str(item, "name"));
    }

    /* Scenes in the order the dock lists them. */
    void numberScenes()
    {
        QStringList order;
        for (const QJsonValue &value : arr(m_root, "scene_order"))
            order << str(value.toObject(), "name");
        for (const QJsonValue &value : arr(m_root, "sources")) {
            const QJsonObject source = value.toObject();
            if (str(source, "id") == QLatin1String("scene") && !order.contains(str(source, "name")))
                order << str(source, "name");
        }
        for (const QString &name : order)
            if (str(m_byName.value(name), "id") == QLatin1String("scene")) {
                m_sceneNames << name;
                m_sceneIds.insert(name, m_sceneIds.size() + 1);
            }
    }

    /* ---- sources ---- */

    struct Made {
        int id = 0;
        QSize size;          /* as it is drawn, when that is known */
        QRect crop;          /* from its crop filters: left, top, right, bottom */
        bool knownSize = false;
    };

    int addSource(const QString &kind, const QString &name, const QJsonObject &settings,
                  const QJsonArray &filters = {}, const QJsonArray &audioFilters = {})
    {
        const int id = ++m_nextSource;
        QJsonObject source{{QStringLiteral("id"), id},
                           {QStringLiteral("kind"), kind},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("settings"), settings}};
        if (!filters.isEmpty())
            source.insert(QStringLiteral("filters"), filters);
        if (!audioFilters.isEmpty())
            source.insert(QStringLiteral("audioFilters"), audioFilters);
        m_sources.append(source);
        return id;
    }

    /* Volume, mute, monitoring, offset, mono, balance and tracks. */
    static void audioSettings(const QJsonObject &source, QJsonObject &settings)
    {
        const double volume = num(source, "volume", 1.0);
        if (std::abs(volume - 1.0) > 0.001)
            settings.insert(QStringLiteral("volumeDb"),
                            QString::number(volume > 0 ? std::max(-96.0, 20.0 * std::log10(volume)) : -96.0, 'f', 1));
        if (flag(source, "muted"))
            settings.insert(QStringLiteral("muted"), QStringLiteral("1"));
        const int monitoring = int(num(source, "monitoring_type"));
        if (monitoring)
            settings.insert(QStringLiteral("monitor"),
                            monitoring == 1 ? QStringLiteral("only") : QStringLiteral("both"));
        if (const double sync = num(source, "sync"); sync != 0)
            settings.insert(QStringLiteral("audioOffsetMs"), QString::number(qint64(sync / 1e6)));
        if (int(num(source, "flags")) & 2)
            settings.insert(QStringLiteral("mono"), QStringLiteral("1"));
        if (const double balance = num(source, "balance", 0.5); std::abs(balance - 0.5) > 0.001)
            settings.insert(QStringLiteral("pan"), QString::number(int(std::lround((balance - 0.5) * 200))));
        const int mixers = int(num(source, "mixers", 0xff));
        if (mixers != 0xff && mixers != 0x3f && mixers != 0)
            settings.insert(QStringLiteral("tracks"), QString::number(mixers));
    }

    void globalAudio()
    {
        static const char *const keys[] = {"DesktopAudioDevice1", "DesktopAudioDevice2", "AuxAudioDevice1",
                                           "AuxAudioDevice2",     "AuxAudioDevice3",     "AuxAudioDevice4"};
        for (const char *key : keys) {
            const QJsonObject source = obj(m_root, key);
            if (source.isEmpty())
                continue;
            const bool output = str(source, "id") == QLatin1String("wasapi_output_capture");
            const QString device = str(obj(source, "settings"), "device_id");
            QJsonObject settings{{QStringLiteral("device"),
                                  device == QLatin1String("default") ? QString() : device},
                                 {QStringLiteral("global"), QStringLiteral("1")}};
            audioSettings(source, settings);
            QJsonArray video, audio;
            convertFilters(source, video, audio, nullptr, settings);
            addSource(output ? QStringLiteral("audio_output") : QStringLiteral("audio_input"),
                      str(source, "name"), settings, {}, audio);
        }
    }

    /* crop: what OBS's crop filters cut, taken to the layers instead. */
    void convertFilters(const QJsonObject &source, QJsonArray &video, QJsonArray &audio, QRect *crop,
                        QJsonObject &settings)
    {
        const QString owner = str(source, "name");
        int left = 0, top = 0, right = 0, bottom = 0;
        for (const QJsonValue &value : arr(source, "filters")) {
            const QJsonObject filter = value.toObject();
            const QString id = str(filter, "id"), name = str(filter, "name");
            const QJsonObject s = obj(filter, "settings");
            const bool enabled = flag(filter, "enabled", true);
            const auto v = [&](const char *kind, const QJsonObject &values, const QString &file = {}) {
                video.append(videoFilter(QLatin1String(kind), name, enabled, values, file));
            };
            const auto a = [&](const char *kind, const QJsonObject &values) {
                audio.append(videoFilter(QLatin1String(kind), name, enabled, values));
            };
            const auto value2 = [&s](const char *from, const char *to, double fallback, QJsonObject &into) {
                into.insert(QLatin1String(to), num(s, from, fallback));
            };
            if (id == QLatin1String("color_filter") || id == QLatin1String("color_filter_v2")) {
                QJsonObject values;
                value2("gamma", "gamma", 0, values);
                value2("contrast", "contrast", 0, values);
                value2("brightness", "brightness", 0, values);
                value2("saturation", "saturation", 0, values);
                value2("hue_shift", "hue", 0, values);
                const bool v1 = id == QLatin1String("color_filter");
                values.insert(QStringLiteral("opacity"), num(s, "opacity", v1 ? 100 : 1) / (v1 ? 100.0 : 1.0));
                const char *multiply = v1 ? "color" : "color_multiply";
                if (s.contains(QLatin1String(multiply)))
                    values.insert(QStringLiteral("multiply"), rgbNumber(obsColor(s, multiply, 0xffffffff)));
                v("color_correction", values);
            } else if (id == QLatin1String("chroma_key_filter") || id == QLatin1String("chroma_key_filter_v2")) {
                const QString type = str(s, "key_color_type", QStringLiteral("green"));
                const double key = type == QLatin1String("blue")      ? 0x0000ff
                                   : type == QLatin1String("magenta") ? 0xff00ff
                                   : type == QLatin1String("custom")  ? rgbNumber(obsColor(s, "key_color", 0xff00ff00))
                                                                      : 0x00ff00;
                v("chroma_key", {{QStringLiteral("key_color"), key}});
                note(ObsImport::tr("Chroma keys keep their key colour; check the other values of the key."));
            } else if (id.startsWith(QLatin1String("color_key_filter"))) {
                const QString type = str(s, "key_color_type", QStringLiteral("green"));
                const double key = type == QLatin1String("blue")      ? 0x0000ff
                                   : type == QLatin1String("magenta") ? 0xff00ff
                                   : type == QLatin1String("custom")  ? rgbNumber(obsColor(s, "key_color", 0xff00ff00))
                                                                      : 0x00ff00;
                v("color_key", {{QStringLiteral("key_color"), key},
                                {QStringLiteral("similarity"), num(s, "similarity", 80) / 1000.0},
                                {QStringLiteral("smoothness"), num(s, "smoothness", 50) / 1000.0}});
            } else if (id.startsWith(QLatin1String("sharpness_filter"))) {
                v("sharpen", {{QStringLiteral("amount"), num(s, "sharpness", 0.08)}});
            } else if (id == QLatin1String("clut_filter")) {
                const QString path = str(s, "image_path");
                if (path.endsWith(QLatin1String(".cube"), Qt::CaseInsensitive))
                    v("lut", {{QStringLiteral("amount"), num(s, "clut_amount", 1)}}, path);
                else
                    note(ObsImport::tr("%1: the LUT “%2” is not a .cube file and was left out.")
                             .arg(owner, QFileInfo(path).fileName()));
            } else if (id == QLatin1String("crop_filter")) {
                if (!enabled || !crop)
                    continue;
                if (!flag(s, "relative", true)) {
                    note(ObsImport::tr("%1: a crop filter with a fixed size was left out.").arg(owner));
                    continue;
                }
                left += int(num(s, "left"));
                top += int(num(s, "top"));
                right += int(num(s, "right"));
                bottom += int(num(s, "bottom"));
            } else if (id == QLatin1String("gain_filter")) {
                a("gain", {{QStringLiteral("db"), num(s, "db")}});
            } else if (id == QLatin1String("invert_polarity_filter")) {
                a("invert", {});
            } else if (id == QLatin1String("compressor_filter")) {
                QJsonObject values;
                value2("threshold", "threshold_db", -18, values);
                value2("ratio", "ratio", 10, values);
                value2("attack_time", "attack_ms", 6, values);
                value2("release_time", "release_ms", 60, values);
                value2("output_gain", "output_db", 0, values);
                a("compressor", values);
            } else if (id == QLatin1String("limiter_filter")) {
                QJsonObject values;
                value2("threshold", "threshold_db", -6, values);
                value2("release_time", "release_ms", 60, values);
                a("limiter", values);
            } else if (id == QLatin1String("expander_filter")) {
                QJsonObject values;
                value2("threshold", "threshold_db", -40, values);
                value2("ratio", "ratio", 2, values);
                value2("attack_time", "attack_ms", 10, values);
                value2("release_time", "release_ms", 50, values);
                value2("output_gain", "output_db", 0, values);
                a("expander", values);
            } else if (id == QLatin1String("noise_gate_filter")) {
                QJsonObject values;
                value2("open_threshold", "open_db", -26, values);
                value2("close_threshold", "close_db", -32, values);
                value2("attack_time", "attack_ms", 25, values);
                value2("hold_time", "hold_ms", 200, values);
                value2("release_time", "release_ms", 150, values);
                a("noise_gate", values);
            } else if (id == QLatin1String("basic_eq_filter")) {
                QJsonObject values;
                value2("low", "low_db", 0, values);
                value2("mid", "mid_db", 0, values);
                value2("high", "high_db", 0, values);
                a("eq3", values);
            } else if (id.startsWith(QLatin1String("noise_suppress_filter"))) {
                const QString method = str(s, "method", QStringLiteral("rnnoise"));
                a(method == QLatin1String("speex") ? "noise_suppress_speex" : "noise_suppress",
                  {{QStringLiteral("suppress_db"), num(s, "suppress_level", -30)}});
                if (method != QLatin1String("speex") && method != QLatin1String("rnnoise"))
                    note(ObsImport::tr("NVIDIA noise removal became RNNoise noise suppression."));
            } else if (id == QLatin1String("audio_monitor")) {
                if (enabled && !settings.contains(QStringLiteral("monitor")))
                    settings.insert(QStringLiteral("monitor"), QStringLiteral("both"));
                note(ObsImport::tr("Audio Monitor filters became “monitor and output” on the first monitoring device."));
            } else {
                note(ObsImport::tr("Filter not available: %1 (on “%2”).").arg(id, owner));
            }
        }
        if (crop)
            *crop = QRect(QPoint(left, top), QPoint(right, bottom));
    }

    /* One Flux source for each OBS source that is shown somewhere. */
    Made source(const QJsonObject &source)
    {
        const QString name = str(source, "name"), id = str(source, "id");
        const QString key = str(source, "uuid", name);
        if (const auto made = m_made.constFind(key); made != m_made.constEnd())
            return *made;

        Made made;
        const QJsonObject s = obj(source, "settings");
        QJsonObject settings;
        QJsonArray video, audio;
        audioSettings(source, settings);
        convertFilters(source, video, audio, &made.crop, settings);
        const auto set = [&settings](const char *k, const QString &v) { settings.insert(QLatin1String(k), v); };
        const auto on = [&set](const char *k, bool v) { set(k, v ? QStringLiteral("1") : QStringLiteral("0")); };
        const auto sized = [&made](const QSize &size) {
            if (size.isEmpty())
                return;
            made.size = size;
            made.knownSize = true;
        };
        QString kind;

        if (id == QLatin1String("color_source")) {
            kind = QStringLiteral("color");
            const QColor color = obsColor(s, "color", 0xffd1d1d1);
            const quint32 value = quint32(qint64(num(s, "color", double(0xffd1d1d1u))));
            set("color", color.name());
            if (value >> 24 != 0xff)
                video.prepend(videoFilter(QStringLiteral("color_correction"), ObsImport::tr("Opacity"), true,
                                          {{QStringLiteral("opacity"), double(value >> 24) / 255.0}}));
            /* Flux's colour is 1920×1080; the layers are sized from OBS's. */
            sized({1920, 1080});
            m_colourSizes.insert(key, QSize(int(num(s, "width", m_canvas.width())),
                                            int(num(s, "height", m_canvas.height()))));
        } else if (id == QLatin1String("image_source")) {
            kind = QStringLiteral("image");
            set("path", str(s, "file"));
            sized(QImageReader(str(s, "file")).size());
            if (!str(s, "file").isEmpty() && !QFileInfo::exists(str(s, "file")))
                note(ObsImport::tr("Missing file: %1").arg(str(s, "file")));
        } else if (id == QLatin1String("ffmpeg_source")) {
            kind = QStringLiteral("media");
            const bool local = flag(s, "is_local_file", true);
            const QString path = local ? str(s, "local_file") : str(s, "input");
            set("path", path);
            on("loop", local && flag(s, "looping"));
            on("hardware", flag(s, "hw_decode", true));
            on("preload", true);
            set("start", QStringLiteral("always"));
            on("restartOnActive", flag(s, "restart_on_activate", true));
            on("closeWhenInactive", flag(s, "close_when_inactive"));
            if (const double speed = num(s, "speed_percent", 100); speed != 100)
                set("speed", QString::number(speed));
            if (local && !path.isEmpty() && !QFileInfo::exists(path))
                note(ObsImport::tr("Missing file: %1").arg(path));
            if (num(s, "speed_percent", 100) != 100)
                note(ObsImport::tr("%1: playback speed is not available.").arg(name));
        } else if (id == QLatin1String("vlc_source")) {
            kind = QStringLiteral("media");
            QStringList list;
            for (const QJsonValue &entry : arr(s, "playlist"))
                list << str(entry.toObject(), "value");
            set("path", list.value(0));
            if (list.size() > 1)
                set("playlist", list.join(QLatin1Char('\n')));
            on("loop", flag(s, "loop", true));
            on("hardware", true);
            set("start", QStringLiteral("always"));
            on("restartOnActive", str(s, "playback_behavior", QStringLiteral("stop_restart")) ==
                                      QLatin1String("stop_restart"));
        } else if (id == QLatin1String("slideshow") || id == QLatin1String("slideshow_v2")) {
            kind = QStringLiteral("slideshow");
            QStringList files;
            for (const QJsonValue &entry : arr(s, "files")) {
                const QString path = str(entry.toObject(), "value");
                const QFileInfo info(path);
                if (!info.isDir()) {
                    files << path;
                    continue;
                }
                for (const QFileInfo &file : QDir(path).entryInfoList(
                         {QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"),
                          QStringLiteral("*.bmp"), QStringLiteral("*.tga"), QStringLiteral("*.webp")},
                         QDir::Files, QDir::Name))
                    files << file.absoluteFilePath();
            }
            set("files", files.join(QLatin1Char('\n')));
            set("interval", QString::number(num(s, "slide_time", 8000) / 1000.0));
            on("loop", flag(s, "loop", true));
            on("shuffle", flag(s, "randomize"));
        } else if (id == QLatin1String("text-gdiplus-slideshow") || id.startsWith(QLatin1String("text_"))) {
            kind = QStringLiteral("title");
            QSize size;
            set("title", textTitle(source, &size));
            on("cueOnActive", true);
            sized(size);
        } else if (id == QLatin1String("browser_source")) {
            kind = QStringLiteral("browser");
            const bool local = flag(s, "is_local_file");
            const int width = int(num(s, "width", 800)), height = int(num(s, "height", 600));
            set("url", local ? str(s, "local_file") : str(s, "url", QStringLiteral("https://obsproject.com/browser-source")));
            set("width", QString::number(width));
            set("height", QString::number(height));
            set("css", str(s, "css", QStringLiteral(
                              "body { background-color: rgba(0, 0, 0, 0); margin: 0px auto; overflow: hidden; }")));
            set("audio", flag(s, "reroute_audio") ? QStringLiteral("mixer") : QStringLiteral("desktop"));
            on("refreshOnAir", flag(s, "restart_when_active"));
            set("profile", QUuid::createUuid().toString(QUuid::WithoutBraces));
            sized({width, height});
        } else if (id == QLatin1String("dshow_input") || id == QLatin1String("decklink-input") ||
                   id == QLatin1String("droidcam_obs")) {
            kind = QStringLiteral("camera");
            camera(source, settings, made);
        } else if (id == QLatin1String("wasapi_input_capture") || id == QLatin1String("wasapi_output_capture")) {
            kind = id == QLatin1String("wasapi_input_capture") ? QStringLiteral("audio_input")
                                                               : QStringLiteral("audio_output");
            const QString device = str(s, "device_id");
            set("device", device == QLatin1String("default") ? QString() : device);
        } else if (id == QLatin1String("wasapi_process_output_capture")) {
            kind = QStringLiteral("audio_app");
            set("device", obsUnescape(str(s, "window").section(QLatin1Char(':'), 2)));
        } else if (id == QLatin1String("monitor_capture")) {
            kind = QStringLiteral("display");
            const int index = int(num(s, "monitor", 0));
            set("target", m_context.displays.value(index));
            set("cursor", flag(s, "capture_cursor", true) ? QStringLiteral("1") : QStringLiteral("0"));
            note(ObsImport::tr("%1: check which display it captures.").arg(name));
        } else if (id == QLatin1String("window_capture") ||
                   (id == QLatin1String("game_capture") &&
                    str(s, "capture_mode") == QLatin1String("window"))) {
            kind = id == QLatin1String("game_capture") ? QStringLiteral("game_capture") : QStringLiteral("window");
            /* "title:class:exe"; Flux Broadcaster finds a window by its title. */
            set("target", obsUnescape(str(s, "window").section(QLatin1Char(':'), 0, 0)));
            const bool cursor = flag(s, id == QLatin1String("window_capture") ? "cursor" : "capture_cursor", true);
            set("cursor", cursor ? QStringLiteral("1") : QStringLiteral("0"));
            on("audio", flag(s, "capture_audio"));
        } else if (id == QLatin1String("game_capture")) {
            /* Any full-screen application ("capture_mode" any_fullscreen or
             * a hotkey's). */
            kind = QStringLiteral("game_capture");
            set("target", QString());
            on("compatible", !s.contains(QStringLiteral("anti_cheat_hook")) || flag(s, "anti_cheat_hook"));
            on("audio", flag(s, "capture_audio"));
        } else if (id == QLatin1String("ndi_source")) {
            kind = QStringLiteral("ndi");
            set("device", str(s, "ndi_source_name"));
            if (int(num(s, "ndi_bw_mode")) == 1)
                set("bandwidth", QStringLiteral("lowest"));
        } else if (id == QLatin1String("flux_motion_source") || id == QLatin1String("obs_titles_source")) {
            kind = QStringLiteral("title");
            set("title", str(s, "title_id"));
            if (const QString view = str(s, "camera_override"); !view.isEmpty())
                set("camera", view);
            if (flag(s, "cue_first_row_when_active"))
                on("cueOnActive", true);
            if (s.contains(QStringLiteral("uncue_before_scene_transition")))
                on("uncueBeforeTransition", flag(s, "uncue_before_scene_transition"));
            on("clipMasks", flag(s, "scene_masks_clip_to_bounds"));
            masks(s, settings);
            sized(m_canvas);
            if (id == QLatin1String("obs_titles_source"))
                note(ObsImport::tr("%1 comes from the older OBS Titles plugin: choose its graphic again.").arg(name));
        } else if (id == QLatin1String("nextcloud_talk")) {
            kind = QStringLiteral("plugin");
            const QString target = str(s, "target");
            set("plugin", QStringLiteral("org.flux.nextcloudtalk.video"));
            set("participant", target.section(QLatin1Char('|'), 1));
            note(ObsImport::tr("Nextcloud Talk sources need the Talk plugin; check the participant of each."));
        } else {
            /* An image with no file: it keeps the name, the place and the
             * size, for the user to replace. */
            kind = QStringLiteral("image");
            note(ObsImport::tr("Source not available: %1 (“%2”). An empty image holds its place.").arg(id, name));
        }
        made.id = addSource(kind, name, settings, video, audio);
        m_made.insert(key, made);
        return made;
    }

    void camera(const QJsonObject &source, QJsonObject &settings, Made &made)
    {
        const QJsonObject s = obj(source, "settings");
        const QString name = str(source, "name"), id = str(source, "id");
        const QString saved = str(s, "video_device_id");
        const int colon = saved.indexOf(QStringLiteral(":\\"));
        QString device = obsUnescape(colon < 0 ? saved.section(QLatin1Char(':'), 0, 0) : saved.left(colon));
        const QString path = colon < 0 ? QString() : obsUnescape(saved.mid(colon + 1));
        if (id == QLatin1String("decklink-input"))
            device = str(s, "device_name");

        const Camera *found = nullptr;
        for (const Camera &c : m_context.cameras)
            if (!path.isEmpty() && instancePath(c.id) == instancePath(path))
                found = &c;
        for (const Camera &c : m_context.cameras)
            if (!found && !device.isEmpty() && (c.name == device || c.deviceName == device))
                found = &c;
        settings.insert(QStringLiteral("device"), found ? found->id : device);
        if (!found)
            note(ObsImport::tr("%1: its camera (%2) is not connected; choose it again if it does not open.")
                     .arg(name, device.isEmpty() ? id : device));

        const QString audioDevice = obsUnescape(str(s, "audio_device_id"));
        if (flag(s, "use_custom_audio_device") && !audioDevice.isEmpty())
            note(ObsImport::tr("%1: choose its sound input again.").arg(name));

        const QString resolution = str(s, "resolution");
        const QStringList parts = resolution.split(QLatin1Char('x'));
        if (parts.size() == 2) {
            made.size = QSize(parts[0].toInt(), parts[1].toInt());
            made.knownSize = !made.size.isEmpty();
        }
        if (int(num(s, "res_type")) == 1 && made.knownSize) {
            settings.insert(QStringLiteral("mode"), QStringLiteral("custom"));
            settings.insert(QStringLiteral("resolution"), resolution);
            const double interval = num(s, "frame_interval");
            if (interval > 0)
                settings.insert(QStringLiteral("fps"), QString::number(1e7 / interval, 'f', 2));
        }
        if (str(s, "color_range") == QLatin1String("full"))
            settings.insert(QStringLiteral("colorRange"), QStringLiteral("full"));
        if (str(s, "color_space") == QLatin1String("601"))
            settings.insert(QStringLiteral("colorSpace"), QStringLiteral("601"));
        if (flag(s, "flip_vertically"))
            settings.insert(QStringLiteral("flipV"), QStringLiteral("1"));
    }

    /* OBS: scene_mask_<base64 of the layer id>_<field>. */
    void masks(const QJsonObject &s, QJsonObject &settings)
    {
        static const QRegularExpression pattern(
            QStringLiteral("^scene_mask_([A-Za-z0-9_-]+?)_(scene|zoom_percent|x|y|move_with_mask|box_mode|box_anchor)$"));
        for (auto it = s.begin(); it != s.end(); ++it) {
            const QRegularExpressionMatch match = pattern.match(it.key());
            if (!match.hasMatch())
                continue;
            const QString layer = QString::fromUtf8(
                QByteArray::fromBase64(match.captured(1).toLatin1(), QByteArray::Base64UrlEncoding));
            const QString field = match.captured(2);
            const QString prefix = QStringLiteral("mask.") + layer + QLatin1Char('.');
            if (field == QLatin1String("scene")) {
                const int scene = m_sceneIds.value(it.value().toString());
                if (scene)
                    settings.insert(prefix + QStringLiteral("scene"), QString::number(scene));
                continue;
            }
            const char *to = field == QLatin1String("zoom_percent")     ? "zoom"
                             : field == QLatin1String("move_with_mask") ? "move"
                             : field == QLatin1String("box_mode")       ? "box"
                             : field == QLatin1String("box_anchor")     ? "anchor"
                             : field == QLatin1String("x")              ? "x"
                                                                        : "y";
            const QString value = it.value().isBool() ? (it.value().toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                                                      : QString::number(it.value().toDouble(), 'g', 10);
            settings.insert(prefix + QLatin1String(to), value);
        }
    }

    TextLook gdiLook(const QJsonObject &s)
    {
        TextLook look;
        look.font = obsFont(s, 256);
        const int opacity = int(num(s, "opacity", 100));
        look.color = obsColor(s, "color", 0xffffffff, opacity);
        look.gradient = flag(s, "gradient");
        look.color2 = obsColor(s, "gradient_color", 0xffffffff, int(num(s, "gradient_opacity", 100)));
        look.background = obsColor(s, "bk_color", 0x000000, int(num(s, "bk_opacity", 0)));
        look.hasOutline = flag(s, "outline");
        look.outline = obsColor(s, "outline_color", 0xffffffff, int(num(s, "outline_opacity", 100)));
        look.outlineSize = num(s, "outline_size", 2) / 2.0;
        const QString align = str(s, "align"), valign = str(s, "valign");
        look.align = align == QLatin1String("center") ? 1 : align == QLatin1String("right") ? 2 : 0;
        look.valign = valign == QLatin1String("center") ? 1 : valign == QLatin1String("bottom") ? 2 : 0;
        if (flag(s, "extents"))
            look.extents = QSize(int(num(s, "extents_cx", 100)), int(num(s, "extents_cy", 100)));
        look.wrap = flag(s, "extents_wrap");
        return look;
    }

    static QString transformed(QString text, int how)
    {
        if (how == 1)
            return text.toUpper();
        if (how == 2)
            return text.toLower();
        if (how == 3) {
            bool start = true;
            for (QChar &c : text) {
                if (start && c.isLetter())
                    c = c.toUpper();
                start = c.isSpace();
            }
        }
        return text;
    }

    /* The graphic of a text source (or text slide show); its id. */
    QString textTitle(const QJsonObject &source, QSize *size)
    {
        const QString name = str(source, "name"), id = str(source, "id");
        const QJsonObject s = obj(source, "settings");
        TextLook look = gdiLook(s);
        const int transform = int(num(s, "transform"));
        QStringList rows;
        QString file;
        if (id == QLatin1String("text-gdiplus-slideshow")) {
            rows = slideTexts(s);
            if (rows.size() > 1)
                note(ObsImport::tr("%1: each slide is a cue row of its graphic.").arg(name));
        } else {
            QString text = str(s, "text");
            if (id.startsWith(QLatin1String("text_ft2"))) {
                look.color = obsColor(s, "color1", 0xffffffff);
                look.color2 = obsColor(s, "color2", 0xffffffff);
                look.gradient = look.color != look.color2;
                look.hasOutline = flag(s, "outline");
                look.outline = Qt::black;
                look.outlineSize = 2;
                look.shadow = flag(s, "drop_shadow");
                if (const int width = int(num(s, "custom_width")); width > 0 && flag(s, "word_wrap"))
                    look.extents = QSize(width, int(num(obj(s, "font"), "size", 256) * 4));
                if (flag(s, "from_file"))
                    file = str(s, "text_file");
            } else if (flag(s, "read_from_file")) {
                file = str(s, "file");
            }
            if (!file.isEmpty()) {
                bool found = false;
                const QString read = readText(file, &found);
                if (found)
                    text = read;
                else
                    note(ObsImport::tr("Missing file: %1").arg(file));
            }
            rows = {text};
        }
        if (rows.isEmpty())
            rows = {QString()};
        /* One size for all the rows, as OBS's slide show has. */
        QSize largest(1, 1);
        for (QString &row : rows) {
            row = transformed(row, transform);
            look.text = row;
            largest = largest.expandedTo(textSize(look));
        }
        look.text = rows.first();
        *size = largest;
        const QJsonObject title = textGraphic(name, look, largest, m_context.fps, rows, file);
        m_result.titles.append(title);
        note(ObsImport::tr("Text sources became graphics: they are cued when they go on the program."));
        return str(title, "id");
    }

    QStringList slideTexts(const QJsonObject &s)
    {
        QStringList texts;
        bool found = false;
        if (flag(s, "read_single_file")) {
            const QString delimiter = flag(s, "custom_delim") ? str(s, "custom_delimiter") : QStringLiteral("\n");
            texts = readText(str(s, "txt_file"), &found).split(delimiter.isEmpty() ? QStringLiteral("\n") : delimiter,
                                                               Qt::SkipEmptyParts);
            if (!found)
                note(ObsImport::tr("Missing file: %1").arg(str(s, "txt_file")));
        } else {
            for (const QJsonValue &entry : arr(s, flag(s, "read_multiple_files") ? "files" : "texts")) {
                const QString value = str(entry.toObject(), "value");
                texts << (flag(s, "read_multiple_files") ? readText(value, &found) : value);
            }
        }
        return texts;
    }

    /* A nested scene: the same source for every item that shows it. */
    Made sceneSource(const QJsonObject &scene)
    {
        const QString name = str(scene, "name"), key = QStringLiteral("scene:") + name;
        if (const auto made = m_made.constFind(key); made != m_made.constEnd())
            return *made;
        Made made;
        made.id = addSource(QStringLiteral("scene"), name,
                            {{QStringLiteral("scene"), QString::number(m_sceneIds.value(name))}});
        made.size = m_canvas;
        made.knownSize = true;
        m_made.insert(key, made);
        return made;
    }

    /* ---- layers ---- */

    static Placed place(const QJsonObject &item, double width, double height)
    {
        const QJsonObject pos = obj(item, "pos");
        const int align = int(num(item, "align", 5));
        Placed p;
        p.at = QPointF(num(pos, "x"), num(pos, "y"));
        p.width = width;
        p.height = height;
        p.rotation = num(item, "rot");
        p.alignX = alignAxis(align, 1, 2);
        p.alignY = alignAxis(align, 4, 8);
        return p;
    }

    static QPointF centre(const Placed &p)
    {
        return p.at + turned({(0.5 - p.alignX) * p.width, (0.5 - p.alignY) * p.height}, p.rotation);
    }

    /* A group in a scene: where its own coordinates go. */
    struct Frame {
        QPointF origin; /* of the group's (cropLeft, cropTop), in the scene */
        double sx = 1, sy = 1, rotation = 0;
        double left = 0, top = 0;
    };

    QSizeF groupSize(const QJsonObject &group)
    {
        const QJsonObject s = obj(group, "settings");
        if (num(s, "cx") > 0 && num(s, "cy") > 0)
            return {num(s, "cx"), num(s, "cy")};
        double right = 0, bottom = 0;
        for (const QJsonValue &value : arr(s, "items")) {
            const QJsonObject item = value.toObject();
            const QJsonObject child = find(item);
            QSizeF size;
            if (const int type = int(num(item, "bounds_type")); type != 0) {
                size = {num(obj(item, "bounds"), "x"), num(obj(item, "bounds"), "y")};
            } else {
                const Made made = str(child, "id") == QLatin1String("scene") ? sceneSource(child) : source(child);
                QSizeF natural = m_colourSizes.value(str(child, "uuid", str(child, "name")), made.size);
                if (natural.isEmpty())
                    natural = m_canvas;
                const QJsonObject scale = obj(item, "scale");
                size = {(natural.width() - num(item, "crop_left") - num(item, "crop_right")) *
                            std::abs(num(scale, "x", 1)),
                        (natural.height() - num(item, "crop_top") - num(item, "crop_bottom")) *
                            std::abs(num(scale, "y", 1))};
            }
            const Placed p = place(item, size.width(), size.height());
            const QPointF c = centre(p);
            right = std::max(right, c.x() + size.width() / 2);
            bottom = std::max(bottom, c.y() + size.height() / 2);
        }
        return {right, bottom};
    }

    Frame groupFrame(const QJsonObject &item, const QJsonObject &group)
    {
        const QSizeF size = groupSize(group);
        Frame f;
        f.left = num(item, "crop_left");
        f.top = num(item, "crop_top");
        const double width = std::max(1.0, size.width() - f.left - num(item, "crop_right"));
        const double height = std::max(1.0, size.height() - f.top - num(item, "crop_bottom"));
        const QJsonObject scale = obj(item, "scale");
        f.sx = num(scale, "x", 1);
        f.sy = num(scale, "y", 1);
        const int type = int(num(item, "bounds_type"));
        QPointF inBox;
        double boxWidth = width * f.sx, boxHeight = height * f.sy;
        if (type != 0) {
            const QJsonObject bounds = obj(item, "bounds");
            boxWidth = num(bounds, "x");
            boxHeight = num(bounds, "y");
            const double across = boxWidth / width, down = boxHeight / height;
            double sx = across, sy = down;
            if (type == 2)
                sx = sy = std::min(across, down);
            else if (type == 3)
                sx = sy = std::max(across, down);
            else if (type == 4)
                sx = sy = across;
            else if (type == 5)
                sx = sy = down;
            else if (type == 6)
                sx = sy = std::min(1.0, std::min(across, down));
            f.sx = f.sx < 0 ? -sx : sx;
            f.sy = f.sy < 0 ? -sy : sy;
            const int align = int(num(item, "bounds_align"));
            inBox = {(boxWidth - width * sx) * alignAxis(align, 1, 2),
                     (boxHeight - height * sy) * alignAxis(align, 4, 8)};
        }
        const Placed p = place(item, boxWidth, boxHeight);
        f.rotation = p.rotation;
        f.origin = p.at + turned(QPointF(-p.alignX * p.width, -p.alignY * p.height) + inBox, p.rotation);
        return f;
    }

    static QJsonObject itemTransition(const QJsonObject &transition)
    {
        const QString id = str(transition, "id", str(transition, "versioned_id"));
        QString kind = QStringLiteral("none");
        if (id.startsWith(QLatin1String("fade_transition")))
            kind = QStringLiteral("fade");
        else if (id.startsWith(QLatin1String("slide_transition")))
            kind = QStringLiteral("slide");
        else if (id.startsWith(QLatin1String("swipe_transition")))
            kind = QStringLiteral("swipe");
        return {{QStringLiteral("kind"), kind},
                {QStringLiteral("direction"), str(obj(transition, "transition"), "direction", QStringLiteral("left"))},
                {QStringLiteral("ms"), int(num(transition, "duration", 300))}};
    }

    void addLayer(QJsonArray &layers, const QJsonObject &item, int group, const Frame *frame)
    {
        const QJsonObject child = find(item);
        if (child.isEmpty()) {
            note(ObsImport::tr("An item of a missing source was left out: %1").arg(str(item, "name")));
            return;
        }
        const Made made = str(child, "id") == QLatin1String("scene") ? sceneSource(child) : source(child);
        const QString key = str(child, "uuid", str(child, "name"));

        const double filterLeft = made.crop.left(), filterTop = made.crop.top();
        const double filterRight = made.crop.right(), filterBottom = made.crop.bottom();
        double cropLeft = num(item, "crop_left") + filterLeft, cropTop = num(item, "crop_top") + filterTop;
        double cropRight = num(item, "crop_right") + filterRight, cropBottom = num(item, "crop_bottom") + filterBottom;

        QSizeF natural = made.size;
        const bool colour = m_colourSizes.contains(key);
        const bool known = made.knownSize || colour;
        if (!known)
            natural = QSizeF(std::max<double>(m_canvas.width(), cropLeft + cropRight + 16),
                             std::max<double>(m_canvas.height(), cropTop + cropBottom + 16));
        const QJsonObject scale = obj(item, "scale");
        double sx = num(scale, "x", 1), sy = num(scale, "y", 1);
        /* A colour source is drawn 1920×1080 here: its own size goes into
         * the scale, and its crop into the same measure. */
        if (colour) {
            const QSizeF own = m_colourSizes.value(key);
            const double kx = own.width() / natural.width(), ky = own.height() / natural.height();
            sx *= kx;
            sy *= ky;
            cropLeft /= kx, cropRight /= kx;
            cropTop /= ky, cropBottom /= ky;
        }
        const double width = std::max(1.0, natural.width() - cropLeft - cropRight);
        const double height = std::max(1.0, natural.height() - cropTop - cropBottom);

        const int bounds = int(num(item, "bounds_type"));
        static const char *const kBounds[] = {"none",           "stretch",         "scale_inner", "scale_outer",
                                              "scale_to_width", "scale_to_height", "max_only"};
        Placed p;
        if (bounds > 0 && bounds < 7)
            p = place(item, num(obj(item, "bounds"), "x"), num(obj(item, "bounds"), "y"));
        else
            p = place(item, width * sx, height * sy);
        QPointF middle = centre(p);
        double w = p.width, h = p.height, rotation = p.rotation;
        bool flipH = sx < 0, flipV = sy < 0;
        if (frame) {
            const QPointF local((middle.x() - frame->left) * frame->sx, (middle.y() - frame->top) * frame->sy);
            middle = frame->origin + turned(local, frame->rotation);
            w *= frame->sx;
            h *= frame->sy;
            rotation = frame->rotation + ((frame->sx < 0) != (frame->sy < 0) ? -rotation : rotation);
            flipH = flipH != (frame->sx < 0);
            flipV = flipV != (frame->sy < 0);
        }
        w = std::abs(w);
        h = std::abs(h);
        if (!known && bounds == 0 && (p.alignX != 0 || p.alignY != 0))
            note(ObsImport::tr("%1: its size was not known, check where it is.").arg(str(child, "name")));

        const int boxAlign = int(num(item, "bounds_align"));
        const int column = int(alignAxis(boxAlign, 1, 2) * 2), row = int(alignAxis(boxAlign, 4, 8) * 2);
        const QString blend = str(item, "blend_type", QStringLiteral("normal"));
        layers.append(QJsonObject{
            {QStringLiteral("source"), made.id},
            {QStringLiteral("visible"), flag(item, "visible", true)},
            {QStringLiteral("locked"), flag(item, "locked")},
            {QStringLiteral("group"), group},
            {QStringLiteral("color"), QString()},
            {QStringLiteral("camera"), QString()},
            {QStringLiteral("blend"), blend},
            {QStringLiteral("show"), itemTransition(obj(item, "show_transition"))},
            {QStringLiteral("hide"), itemTransition(obj(item, "hide_transition"))},
            {QStringLiteral("flipH"), flipH},
            {QStringLiteral("flipV"), flipV},
            {QStringLiteral("fit"), false},
            {QStringLiteral("x"), middle.x() - w / 2},
            {QStringLiteral("y"), middle.y() - h / 2},
            {QStringLiteral("width"), w},
            {QStringLiteral("height"), h},
            {QStringLiteral("rotation"), rotation},
            {QStringLiteral("opacity"), 1.0},
            {QStringLiteral("cropLeft"), cropLeft},
            {QStringLiteral("cropTop"), cropTop},
            {QStringLiteral("cropRight"), cropRight},
            {QStringLiteral("cropBottom"), cropBottom},
            {QStringLiteral("bounds"), QLatin1String(kBounds[bounds > 0 && bounds < 7 ? bounds : 0])},
            {QStringLiteral("boundsAlign"), column + row * 3},
            {QStringLiteral("boundsCrop"), flag(item, "bounds_crop")},
            {QStringLiteral("forWidth"), bounds == 0 ? width : 0.0},
            {QStringLiteral("forHeight"), bounds == 0 ? height : 0.0},
            {QStringLiteral("scaling"), QStringLiteral("bilinear")},
            {QStringLiteral("fsrSharpness"), 0.9},
        });
    }

    void convertScenes()
    {
        for (const QString &name : m_sceneNames) {
            const QJsonObject scene = m_byName.value(name);
            QJsonArray layers, groups;
            const QJsonArray items = arr(obj(scene, "settings"), "items");
            int nextGroup = 0;
            /* OBS lists bottom first, Flux Broadcaster top first. */
            for (int i = items.size() - 1; i >= 0; --i) {
                const QJsonObject item = items.at(i).toObject();
                const QJsonObject child = find(item);
                if (str(child, "id") != QLatin1String("group")) {
                    addLayer(layers, item, 0, nullptr);
                    continue;
                }
                const Frame frame = groupFrame(item, child);
                const int id = ++nextGroup;
                const QJsonArray members = arr(obj(child, "settings"), "items");
                const int before = layers.size();
                for (int j = members.size() - 1; j >= 0; --j)
                    addLayer(layers, members.at(j).toObject(), id, &frame);
                if (layers.size() == before)
                    continue;
                QJsonObject group{{QStringLiteral("id"), id},
                                  {QStringLiteral("name"), str(child, "name")},
                                  {QStringLiteral("visible"), flag(item, "visible", true)},
                                  {QStringLiteral("locked"), flag(item, "locked")},
                                  {QStringLiteral("expanded"), false}};
                QJsonArray video, audio;
                QJsonObject unused;
                convertFilters(child, video, audio, nullptr, unused);
                if (!video.isEmpty())
                    group.insert(QStringLiteral("filters"), video);
                groups.append(group);
            }
            QJsonObject out{{QStringLiteral("id"), m_sceneIds.value(name)},
                            {QStringLiteral("name"), name},
                            {QStringLiteral("layers"), layers}};
            QJsonArray video, audio;
            QJsonObject unused;
            convertFilters(scene, video, audio, nullptr, unused);
            if (!video.isEmpty())
                out.insert(QStringLiteral("filters"), video);
            if (!groups.isEmpty())
                out.insert(QStringLiteral("groups"), groups);
            m_scenes.append(out);
        }
    }

    /* ---- transitions ---- */

    QJsonArray convertTransitions()
    {
        m_transitionIds.insert(QStringLiteral("Cut"), 1);
        m_transitionIds.insert(QStringLiteral("Fade"), 2);
        QJsonArray list;
        int next = 2;
        for (const QJsonValue &value : arr(m_root, "transitions")) {
            const QJsonObject t = value.toObject();
            const QString id = str(t, "id"), name = str(t, "name");
            const QJsonObject s = obj(t, "settings");
            QString kind;
            QJsonObject settings;
            if (id == QLatin1String("cut_transition")) {
                m_transitionIds.insert(name, 1);
                continue;
            } else if (id == QLatin1String("fade_transition")) {
                kind = QStringLiteral("fade");
            } else if (id == QLatin1String("fade_to_color_transition")) {
                kind = QStringLiteral("fade_color");
                settings = {{QStringLiteral("color"), obsColor(s, "color", 0xff000000).name()},
                            {QStringLiteral("colorPoint"), num(s, "switch_point", 50)}};
            } else if (id == QLatin1String("swipe_transition") || id == QLatin1String("slide_transition")) {
                kind = id == QLatin1String("swipe_transition") ? QStringLiteral("swipe") : QStringLiteral("slide");
                settings = {{QStringLiteral("direction"), str(s, "direction", QStringLiteral("left"))},
                            {QStringLiteral("swipeIn"), flag(s, "swipe_in")}};
            } else if (id == QLatin1String("wipe_transition")) {
                kind = QStringLiteral("luma_wipe");
                QString pattern = str(s, "luma_image", QStringLiteral("linear-h.png")).section(QLatin1Char('.'), 0, 0);
                pattern.replace(QLatin1Char('-'), QLatin1Char('_'));
                settings = {{QStringLiteral("pattern"), pattern},
                            {QStringLiteral("softness"), num(s, "luma_softness", 0.03) * 100.0},
                            {QStringLiteral("invert"), flag(s, "luma_invert")}};
            } else if (id == QLatin1String("obs_stinger_transition")) {
                kind = QStringLiteral("stinger");
                const int monitor = int(num(s, "audio_monitoring"));
                const int layout = int(num(s, "track_matte_layout"));
                settings = {
                    {QStringLiteral("path"), str(s, "path")},
                    {QStringLiteral("point"), num(s, "transition_point", 500)},
                    {QStringLiteral("pointType"), int(num(s, "tp_type")) == 1 ? QStringLiteral("frame")
                                                                              : QStringLiteral("ms")},
                    {QStringLiteral("audioFade"), int(num(s, "audio_fade_style")) == 1 ? QStringLiteral("crossfade")
                                                                                       : QStringLiteral("fade_out_in")},
                    {QStringLiteral("monitor"), monitor == 1   ? QStringLiteral("only")
                                                : monitor == 2 ? QStringLiteral("both")
                                                               : QStringLiteral("off")},
                    {QStringLiteral("trackMatte"), flag(s, "track_matte_enabled")},
                    {QStringLiteral("matteLayout"), layout == 1   ? QStringLiteral("vertical")
                                                    : layout == 2 ? QStringLiteral("mask")
                                                                  : QStringLiteral("horizontal")},
                    {QStringLiteral("invertMatte"), flag(s, "invert_matte")},
                    {QStringLiteral("preload"), flag(s, "preload")},
                    {QStringLiteral("hardware"), flag(s, "hw_decode", true)}};
                if (!QFileInfo::exists(str(s, "path")))
                    note(ObsImport::tr("Missing file: %1").arg(str(s, "path")));
            } else {
                kind = QStringLiteral("fade");
                note(ObsImport::tr("Transition “%1” (%2) is not available and became a fade.").arg(name, id));
            }
            const int number = ++next;
            m_transitionIds.insert(name, number);
            list.append(QJsonObject{{QStringLiteral("id"), number},
                                    {QStringLiteral("kind"), kind},
                                    {QStringLiteral("name"), name},
                                    {QStringLiteral("settings"), settings}});
        }
        return list;
    }

    void quickTransitions(QJsonObject &out)
    {
        QJsonArray list;
        int id = 0;
        for (const QJsonValue &value : arr(m_root, "quick_transitions")) {
            const QJsonObject q = value.toObject();
            const int transition = m_transitionIds.value(str(q, "name"));
            if (transition)
                list.append(QJsonObject{{QStringLiteral("id"), ++id},
                                        {QStringLiteral("transition"), transition},
                                        {QStringLiteral("ms"), int(num(q, "duration", 300))},
                                        {QStringLiteral("black"), flag(q, "fade_to_black")}});
        }
        out.insert(QStringLiteral("quickTransitions"), list);
    }

    /* The scenes' own transitions, and the Transition Table plugin's. */
    void sceneTransitions(QJsonObject &out)
    {
        QJsonObject scenes;
        for (const QString &name : m_sceneNames) {
            const QJsonObject own = obj(m_byName.value(name), "private_settings");
            const int transition = m_transitionIds.value(str(own, "transition"));
            if (transition)
                scenes.insert(QString::number(m_sceneIds.value(name)),
                              QJsonObject{{QStringLiteral("transition"), transition},
                                          {QStringLiteral("ms"), int(num(own, "transition_duration", 300))}});
        }
        out.insert(QStringLiteral("sceneTransitions"), scenes);

        QJsonArray rules;
        const QJsonObject table = obj(obj(m_root, "modules"), "transition-table");
        for (const QJsonValue &value : arr(table, "transitions")) {
            const QJsonObject rule = value.toObject();
            if (str(rule, "canvas", QStringLiteral("Main")) != QLatin1String("Main"))
                continue;
            const auto side = [this](const QString &name, bool *ok) {
                if (name == QLatin1String("Any"))
                    return QString();
                const int scene = m_sceneIds.value(name);
                *ok = *ok && scene != 0;
                return QString::number(scene);
            };
            bool ok = true;
            const QString from = side(str(rule, "from_scene"), &ok), to = side(str(rule, "to_scene"), &ok);
            const int transition = m_transitionIds.value(str(rule, "transition"));
            if (!ok || !transition || from == to)
                continue;
            const int ms = int(num(rule, "duration", 300));
            /* Anything to one scene is that scene's own transition. */
            if (from.isEmpty()) {
                out_insertScene(scenes, to, transition, ms);
                continue;
            }
            rules.append(QJsonObject{{QStringLiteral("source"), 0},
                                     {QStringLiteral("from"), from},
                                     {QStringLiteral("to"), to},
                                     {QStringLiteral("transition"), transition},
                                     {QStringLiteral("ms"), ms}});
        }
        out.insert(QStringLiteral("sceneTransitions"), scenes);
        out.insert(QStringLiteral("transitionTable"),
                   QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("rules"), rules}});
    }

    static void out_insertScene(QJsonObject &scenes, const QString &scene, int transition, int ms)
    {
        scenes.insert(scene, QJsonObject{{QStringLiteral("transition"), transition}, {QStringLiteral("ms"), ms}});
    }

    /* The Downstream Keyer plugin's keyers: a group of the keyer for each. */
    void downstreamKeyers(QJsonObject &out)
    {
        QJsonArray keys, groups;
        int group = 0;
        for (const QJsonValue &value : arr(obj(m_root, "modules"), "downstream_keyers")) {
            const QJsonObject keyer = value.toObject();
            const int current = m_sceneIds.value(str(keyer, "scene"));
            QJsonArray members;
            const bool fade = !str(keyer, "show_transition").isEmpty();
            for (const QJsonValue &entry : arr(keyer, "scenes")) {
                const int scene = m_sceneIds.value(str(entry.toObject(), "name"));
                if (!scene)
                    continue;
                if (members.isEmpty())
                    ++group;
                members.append(scene);
                keys.append(QJsonObject{
                    {QStringLiteral("scene"), scene},
                    {QStringLiteral("source"), 0},
                    {QStringLiteral("group"), group},
                    {QStringLiteral("enabled"), scene == current},
                    {QStringLiteral("on"), scene == current},
                    {QStringLiteral("transition"),
                     QJsonObject{{QStringLiteral("kind"), fade ? QStringLiteral("fade") : QStringLiteral("none")},
                                 {QStringLiteral("direction"), QStringLiteral("left")},
                                 {QStringLiteral("ms"), int(num(keyer, "show_transition_duration", 300))}}}});
            }
            if (members.isEmpty())
                continue;
            QSet<int> excluded;
            for (const QJsonValue &entry : arr(keyer, "exclude_scenes"))
                excluded.insert(m_sceneIds.value(str(entry.toObject(), "name")));
            QJsonArray shownOn;
            for (const QString &name : m_sceneNames)
                if (!excluded.contains(m_sceneIds.value(name)))
                    shownOn.append(m_sceneIds.value(name));
            groups.append(QJsonObject{{QStringLiteral("id"), group},
                                      {QStringLiteral("name"), str(keyer, "name")},
                                      {QStringLiteral("expanded"), true},
                                      {QStringLiteral("scenes"), shownOn}});
        }
        out.insert(QStringLiteral("downstream"), keys);
        out.insert(QStringLiteral("downstreamGroups"), groups);
    }

    const QJsonObject &m_root;
    const Context &m_context;
    Result &m_result;
    QSize m_canvas;
    QHash<QString, QJsonObject> m_byUuid, m_byName;
    QStringList m_sceneNames;
    QHash<QString, int> m_sceneIds, m_transitionIds;
    QHash<QString, Made> m_made;
    QHash<QString, QSize> m_colourSizes;
    QJsonArray m_sources, m_scenes;
    int m_nextSource = 0;
};

/* ---- profiles ---- */

/* OBS's basic.ini: [Section] and Key=value, the values taken as they are. */
QHash<QString, QString> readIni(const QString &path)
{
    QHash<QString, QString> values;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return values;
    QString section;
    for (const QByteArray &raw : file.readAll().split('\n')) {
        QString line = QString::fromUtf8(raw).trimmed();
        if (line.startsWith(QChar(0xFEFF)))
            line.remove(0, 1);
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2);
            continue;
        }
        const int at = line.indexOf(QLatin1Char('='));
        if (at > 0)
            values.insert(section + QLatin1Char('/') + line.left(at), line.mid(at + 1));
    }
    return values;
}

struct Ini {
    QHash<QString, QString> values;
    QString text(const char *key, const QString &fallback = {}) const
    {
        return values.value(QLatin1String(key), fallback);
    }
    int number(const char *key, int fallback) const
    {
        bool ok = false;
        const int v = values.value(QLatin1String(key)).toInt(&ok);
        return ok ? v : fallback;
    }
    bool on(const char *key) const { return text(key) == QLatin1String("true"); }
};

int frameRate(const Ini &ini)
{
    const int type = ini.number("Video/FPSType", 0);
    double fps = 30;
    if (type == 0)
        fps = ini.text("Video/FPSCommon", QStringLiteral("30")).section(QLatin1Char(' '), 0, 0).toDouble();
    else if (type == 1)
        fps = ini.number("Video/FPSInt", 30);
    else
        fps = double(ini.number("Video/FPSNum", 30)) / std::max(1, ini.number("Video/FPSDen", 1));
    return std::clamp(int(std::lround(fps > 0 ? fps : 30)), 1, 240);
}

/* "1280x720"; empty when it is not one. */
QSize sizeOf(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char('x'));
    return parts.size() == 2 ? QSize(parts[0].toInt(), parts[1].toInt()) : QSize();
}

} // namespace

QString defaultFolder()
{
    const QString roaming = qEnvironmentVariable("APPDATA");
    return roaming.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                                   QStringLiteral("/obs-studio")
                             : QDir::fromNativeSeparators(roaming) + QStringLiteral("/obs-studio");
}

QList<CollectionInfo> collections(const QString &obsFolder)
{
    QList<CollectionInfo> list;
    const QDir dir(obsFolder + QStringLiteral("/basic/scenes"));
    for (const QFileInfo &info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        const QJsonObject root = readJson(info.filePath());
        if (!root.contains(QStringLiteral("sources")))
            continue;
        CollectionInfo collection;
        collection.file = info.filePath();
        collection.name = str(root, "name", info.completeBaseName());
        for (const QJsonValue &source : arr(root, "sources"))
            collection.scenes += str(source.toObject(), "id") == QLatin1String("scene");
        list << collection;
    }
    return list;
}

QList<ProfileInfo> profiles(const QString &obsFolder)
{
    QList<ProfileInfo> list;
    const QDir dir(obsFolder + QStringLiteral("/basic/profiles"));
    for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        const Ini ini{readIni(info.filePath() + QStringLiteral("/basic.ini"))};
        if (ini.values.isEmpty())
            continue;
        list << ProfileInfo{info.filePath(), ini.text("General/Name", info.fileName()),
                            QSize(ini.number("Video/BaseCX", 1920), ini.number("Video/BaseCY", 1080)), frameRate(ini)};
    }
    return list;
}

Result convertCollection(const QString &file, const Context &context)
{
    Result result;
    const QJsonObject root = readJson(file);
    if (!root.contains(QStringLiteral("sources"))) {
        result.notes << ObsImport::tr("%1 is not an OBS scene collection.").arg(QFileInfo(file).fileName());
        return result;
    }
    result.name = str(root, "name", QFileInfo(file).completeBaseName());
    Collection(root, context, result).run();
    result.ok = true;
    return result;
}

Result convertProfile(const QString &profileFolder, const std::function<QString(const QString &)> &protect)
{
    Result result;
    const Ini ini{readIni(profileFolder + QStringLiteral("/basic.ini"))};
    if (ini.values.isEmpty()) {
        result.notes << ObsImport::tr("%1 is not an OBS profile.").arg(QFileInfo(profileFolder).fileName());
        return result;
    }
    result.name = ini.text("General/Name", QFileInfo(profileFolder).fileName());
    const int width = std::clamp(ini.number("Video/BaseCX", 1920), 16, 7680);
    const int height = std::clamp(ini.number("Video/BaseCY", 1080), 16, 4320);
    const int fps = frameRate(ini);
    const QSize scaled(ini.number("Video/OutputCX", width), ini.number("Video/OutputCY", height));
    const bool advanced = ini.text("Output/Mode") == QLatin1String("Advanced");
    const QJsonObject streamEncoder = readJson(profileFolder + QStringLiteral("/streamEncoder.json"));
    const QJsonObject recordEncoder = readJson(profileFolder + QStringLiteral("/recordEncoder.json"));
    const QJsonObject service = readJson(profileFolder + QStringLiteral("/service.json"));

    /* The encoder of an output: OBS's id to Flux Broadcaster's encoder and codec. */
    const auto encoder = [](const QString &id, QJsonObject &output) {
        const QString text = id.toLower();
        const bool nvenc = text.contains(QLatin1String("nvenc"));
        output.insert(QStringLiteral("encoder"), nvenc ? QStringLiteral("nvenc")
                                                 : text.contains(QLatin1String("x264")) ? QStringLiteral("x264")
                                                                                        : QStringLiteral("mf"));
        output.insert(QStringLiteral("codec"), text.contains(QLatin1String("av1"))    ? QStringLiteral("av1")
                                               : text.contains(QLatin1String("hevc")) ? QStringLiteral("hevc")
                                                                                      : QStringLiteral("h264"));
    };
    const auto quality = [](const QJsonObject &s, QJsonObject &output, int fallbackBitrate) {
        const QString rate = str(s, "rate_control", QStringLiteral("CBR")).toLower();
        output.insert(QStringLiteral("rateControl"), rate == QLatin1String("vbr")   ? QStringLiteral("vbr")
                                                     : rate == QLatin1String("cqp") ||
                                                             rate == QLatin1String("crf")
                                                         ? QStringLiteral("cqp")
                                                         : QStringLiteral("cbr"));
        output.insert(QStringLiteral("bitrate"), int(num(s, "bitrate", fallbackBitrate)));
        if (s.contains(QStringLiteral("cqp")) || s.contains(QStringLiteral("crf")))
            output.insert(QStringLiteral("cq"), int(num(s, "cqp", num(s, "crf", 20))));
        if (const double keyint = num(s, "keyint_sec"); keyint > 0)
            output.insert(QStringLiteral("keyframeSeconds"), keyint);
        const QString preset = str(s, "preset2");
        if (preset.startsWith(QLatin1Char('p')))
            output.insert(QStringLiteral("preset"), preset.mid(1).toInt());
    };
    const auto common = [](const QString &id, const QString &kind, const QString &name, bool goLive) {
        return QJsonObject{{QStringLiteral("id"), id},         {QStringLiteral("kind"), kind},
                           {QStringLiteral("name"), name},     {QStringLiteral("goLive"), goLive},
                           {QStringLiteral("enabled"), true},  {QStringLiteral("feed"), QStringLiteral("canvas:0")},
                           {QStringLiteral("downstreamKeys"), true}};
    };

    QJsonObject stream = common(QStringLiteral("out1"), QStringLiteral("stream"), ObsImport::tr("Stream"), true);
    {
        const QJsonObject s = obj(service, "settings");
        const QString server = str(s, "server"), key = str(s, "key");
        if (str(service, "type") == QLatin1String("rtmp_common") && !server.contains(QLatin1String("://")))
            result.notes << ObsImport::tr("The streaming service (%1) has no server address saved: enter it in the stream output.")
                                .arg(str(s, "service"));
        else {
            stream.insert(QStringLiteral("server"), server);
            stream.insert(QStringLiteral("protocol"), server.startsWith(QLatin1String("srt://"))    ? QStringLiteral("srt")
                                                      : server.startsWith(QLatin1String("rist://")) ? QStringLiteral("rist")
                                                                                                    : QStringLiteral("rtmp"));
        }
        if (!key.isEmpty())
            stream.insert(QStringLiteral("keyProtected"), protect(key));
        QString id;
        if (advanced) {
            id = ini.text("AdvOut/Encoder", QStringLiteral("obs_x264"));
            quality(streamEncoder, stream, 2500);
            stream.insert(QStringLiteral("audioBitrate"), ini.number("AdvOut/Track1Bitrate", 160));
            stream.insert(QStringLiteral("audioTracks"), 1 << (std::clamp(ini.number("AdvOut/TrackIndex", 1), 1, 6) - 1));
        } else {
            id = ini.text("SimpleOutput/StreamEncoder", QStringLiteral("x264"));
            stream.insert(QStringLiteral("rateControl"), QStringLiteral("cbr"));
            stream.insert(QStringLiteral("bitrate"), ini.number("SimpleOutput/VBitrate", 2500));
            stream.insert(QStringLiteral("audioBitrate"), ini.number("SimpleOutput/ABitrate", 160));
        }
        encoder(id, stream);
        const QSize rescale = advanced && ini.on("AdvOut/UseRescale") ? sizeOf(ini.text("AdvOut/RescaleRes"))
                                                                      : QSize();
        const QSize size = rescale.isEmpty() ? scaled : rescale;
        stream.insert(QStringLiteral("width"), size.width());
        stream.insert(QStringLiteral("height"), size.height());
    }

    QJsonObject record = common(QStringLiteral("out2"), QStringLiteral("record"), ObsImport::tr("Recording"), false);
    QString folder, format;
    if (advanced) {
        folder = ini.text("AdvOut/RecFilePath");
        format = ini.text("AdvOut/RecFormat2", ini.text("AdvOut/RecFormat", QStringLiteral("mkv")));
        const QString id = ini.text("AdvOut/RecEncoder", QStringLiteral("none"));
        if (id == QLatin1String("none")) {
            /* "Use stream encoder". */
            for (const char *key : {"encoder", "codec", "rateControl", "bitrate", "cq", "preset", "keyframeSeconds"})
                if (stream.contains(QLatin1String(key)))
                    record.insert(QLatin1String(key), stream.value(QLatin1String(key)));
        } else {
            encoder(id, record);
            quality(recordEncoder, record, 6000);
        }
        record.insert(QStringLiteral("audioBitrate"), ini.number("AdvOut/Track1Bitrate", 160));
        /* The recording's tracks, as OBS keeps them: a bit mask. */
        if (const int tracks = ini.number("AdvOut/RecTracks", 1) & 0x3f)
            record.insert(QStringLiteral("audioTracks"), tracks);
        const QSize rescale = ini.on("AdvOut/RecUseRescale") ? sizeOf(ini.text("AdvOut/RecRescaleRes")) : QSize();
        if (!rescale.isEmpty()) {
            record.insert(QStringLiteral("width"), rescale.width());
            record.insert(QStringLiteral("height"), rescale.height());
        }
    } else {
        folder = ini.text("SimpleOutput/FilePath");
        format = ini.text("SimpleOutput/RecFormat2", ini.text("SimpleOutput/RecFormat", QStringLiteral("mkv")));
        const QString recQuality = ini.text("SimpleOutput/RecQuality", QStringLiteral("Stream"));
        encoder(ini.text("SimpleOutput/RecEncoder", ini.text("SimpleOutput/StreamEncoder")), record);
        if (recQuality == QLatin1String("Stream")) {
            record.insert(QStringLiteral("rateControl"), QStringLiteral("cbr"));
            record.insert(QStringLiteral("bitrate"), ini.number("SimpleOutput/VBitrate", 2500));
        } else {
            record.insert(QStringLiteral("rateControl"), QStringLiteral("cqp"));
            record.insert(QStringLiteral("cq"), recQuality == QLatin1String("Small") ? 23 : 18);
        }
        record.insert(QStringLiteral("audioBitrate"), ini.number("SimpleOutput/ABitrate", 160));
    }
    if (!folder.isEmpty())
        record.insert(QStringLiteral("folder"), QDir::fromNativeSeparators(folder));
    record.insert(QStringLiteral("format"), format.contains(QLatin1String("mp4")) ||
                                                    format.contains(QLatin1String("mov"))
                                                ? QStringLiteral("mp4")
                                                : QStringLiteral("mkv"));

    QJsonArray outputs{stream, record};
    if (ini.on(advanced ? "AdvOut/RecRB" : "SimpleOutput/RecRB")) {
        QJsonObject replay = record;
        replay.insert(QStringLiteral("id"), QStringLiteral("out3"));
        replay.insert(QStringLiteral("kind"), QStringLiteral("replay"));
        replay.insert(QStringLiteral("name"), ObsImport::tr("Replay buffer"));
        replay.insert(QStringLiteral("replaySeconds"),
                      ini.number(advanced ? "AdvOut/RecRBTime" : "SimpleOutput/RecRBTime", 20));
        outputs.append(replay);
    }

    QJsonObject audio;
    if (const QString device = ini.text("Audio/MonitoringDeviceId");
        !device.isEmpty() && device != QLatin1String("default")) {
        audio.insert(QStringLiteral("monitorDevice"), device);
        audio.insert(QStringLiteral("monitors"),
                     QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("mon1")},
                                            {QStringLiteral("name"), ini.text("Audio/MonitoringDeviceName")},
                                            {QStringLiteral("device"), device}}});
    }
    result.json = QJsonObject{
        {QStringLiteral("format"), 3},
        {QStringLiteral("video"),
         QJsonObject{{QStringLiteral("canvas"), QJsonObject{{QStringLiteral("width"), width},
                                                            {QStringLiteral("height"), height},
                                                            {QStringLiteral("fps"), fps}}},
                     {QStringLiteral("studioMode"), true},
                     {QStringLiteral("swapScenes"), true},
                     {QStringLiteral("uncueBeforeTransition"), true}}},
        {QStringLiteral("audio"), audio},
        {QStringLiteral("outputs"), outputs}};
    result.ok = true;
    return result;
}

QString fileName(const QString &name)
{
    QString safe = name.trimmed();
    static const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    for (QChar &ch : safe)
        if (forbidden.contains(ch) || ch.unicode() < 32)
            ch = QLatin1Char('-');
    while (safe.endsWith(QLatin1Char('.')) || safe.endsWith(QLatin1Char(' ')))
        safe.chop(1);
    return safe.isEmpty() ? ObsImport::tr("Imported from OBS") : safe;
}

bool writeJson(const QString &path, const QJsonDocument &document)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(document.toJson()) >= 0 && file.commit();
}

bool writeCollection(Result &result, const QString &obsFolder, const QString &path, const QString &motionRoot)
{
    const QString scope = titlestore::newScope();
    result.json.insert(QStringLiteral("titleScope"), scope);

    /* Flux Motion in OBS names a scene collection's files by its name. */
    const QString from = obsFolder + QStringLiteral("/plugin_config/flux-motion/");
    const QString source = titlestore::fileStem(result.name) + QStringLiteral(".json");
    const QString target = titlestore::fileStem(scope) + QStringLiteral(".json");
    QJsonArray titles;
    for (const char *folder : kMotionFolders) {
        const QString file = from + QLatin1String(folder) + QLatin1Char('/') + source;
        const QString to = motionRoot + QLatin1Char('/') + QLatin1String(folder) + QLatin1Char('/') + target;
        if (!QFileInfo::exists(file))
            continue;
        if (QLatin1String(folder) == QLatin1String(kMotionFolders[0])) {
            QFile input(file);
            QJsonDocument document;
            if (input.open(QIODevice::ReadOnly))
                document = QJsonDocument::fromJson(input.readAll());
            if (!document.isArray()) {
                result.notes << ObsImport::tr("The graphics of %1 could not be read.").arg(result.name);
                continue;
            }
            titles = document.array();
        } else {
            QDir().mkpath(QFileInfo(to).absolutePath());
            if (!QFile::copy(file, to))
                result.notes << ObsImport::tr("%1 could not be written.").arg(to);
        }
    }
    result.graphics = int(titles.size() + result.titles.size());
    for (const QJsonValue &title : std::as_const(result.titles))
        titles.append(title);
    if (!titles.isEmpty() &&
        !writeJson(motionRoot + QLatin1Char('/') + QLatin1String(kMotionFolders[0]) + QLatin1Char('/') + target,
                   QJsonDocument(titles))) {
        result.notes << ObsImport::tr("The graphics of %1 could not be written.").arg(result.name);
        return false;
    }
    return writeJson(path, QJsonDocument(result.json));
}

} // namespace obsimport
