#include "text-picture.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

namespace flux::vision {

QString text_default(const QString &name, bool caption)
{
    static const QMap<QString, QString> usual{
        {QStringLiteral("font"), QStringLiteral("Segoe UI")}, {QStringLiteral("size"), QStringLiteral("90")},
        {QStringLiteral("bold"), QStringLiteral("1")},        {QStringLiteral("italic"), QStringLiteral("0")},
        {QStringLiteral("color"), QStringLiteral("#ffffff")}, {QStringLiteral("align"), QStringLiteral("center")},
        {QStringLiteral("leading"), QStringLiteral("100")},   {QStringLiteral("tracking"), QStringLiteral("0")},
        {QStringLiteral("stroke"), QStringLiteral("0")},      {QStringLiteral("stroke_color"), QStringLiteral("#000000")},
        {QStringLiteral("shadow"), QStringLiteral("40")},     {QStringLiteral("box"), QStringLiteral("0")},
        {QStringLiteral("box_color"), QStringLiteral("#000000")}, {QStringLiteral("box_opacity"), QStringLiteral("60")},
        {QStringLiteral("place"), QStringLiteral("middle")}};
    if (caption) {
        static const QMap<QString, QString> own{{QStringLiteral("size"), QStringLiteral("44")},
                                                {QStringLiteral("bold"), QStringLiteral("0")},
                                                {QStringLiteral("shadow"), QStringLiteral("0")},
                                                {QStringLiteral("box"), QStringLiteral("1")},
                                                {QStringLiteral("place"), QStringLiteral("bottom")}};
        if (own.contains(name))
            return own.value(name);
    }
    return usual.value(name);
}

namespace {

struct Line {
    QString text;
    double width;
};

struct Layout {
    QFont font;
    QList<Line> lines;
    double size = 0, left = 0, top = 0, wide = 0, tall = 0, height = 0, ascent = 0, step = 0;
};

QString word_of(const TextLook &look, const char *name)
{
    const QString key = QLatin1String(name);
    return look.value(key, text_default(key, false));
}

Layout lay_out(const QString &text, const TextLook &look, int width, int height)
{
    const auto word = [&](const char *name) { return word_of(look, name); };
    const auto number = [&](const char *name) { return word(name).toDouble(); };
    Layout l;
    l.size = std::clamp(number("size"), 4.0, 1000.0) * std::min(width, height) / 1080.0;
    l.font = QFont(word("font"));
    l.font.setPixelSize(std::max(1, int(std::lround(l.size))));
    l.font.setBold(word("bold") == QLatin1String("1"));
    l.font.setItalic(word("italic") == QLatin1String("1"));
    l.font.setHintingPreference(QFont::PreferNoHinting);
    l.font.setLetterSpacing(QFont::AbsoluteSpacing, number("tracking") / 100 * l.size);
    const QFontMetricsF metrics(l.font);
    l.height = metrics.height();
    l.ascent = metrics.ascent();
    l.step = l.height * std::clamp(number("leading"), 10.0, 500.0) / 100;

    /* In lines no wider than the safe part of the picture. */
    const double room = width * 0.9;
    for (const QString &paragraph : text.split(QLatin1Char('\n'))) {
        if (paragraph.isEmpty()) {
            l.lines.append({QString(), 0});
            continue;
        }
        QTextLayout layout(paragraph, l.font);
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            line.setLineWidth(room);
            QString part = paragraph.mid(line.textStart(), line.textLength());
            while (part.endsWith(QLatin1Char(' ')))
                part.chop(1);
            l.lines.append({part, metrics.horizontalAdvance(part)});
        }
        layout.endLayout();
    }
    for (const Line &line : std::as_const(l.lines))
        l.wide = std::max(l.wide, line.width);
    l.tall = l.height + l.step * double(l.lines.size() - 1);
    const QString place = word("place");
    l.top = place == QLatin1String("top")      ? height * 0.07
            : place == QLatin1String("bottom") ? height * 0.93 - l.tall
                                               : (height - l.tall) / 2;
    l.left = (width - l.wide) / 2;
    return l;
}

} // namespace

TextPlace text_place(const QString &text, const TextLook &look, int width, int height)
{
    const Layout l = lay_out(text, look, width, height);
    return {QRectF(l.left, l.top, l.wide, l.tall), l.size, l.height, l.step, l.lines.size() > text.count(QLatin1Char('\n')) + 1};
}

QImage text_picture(const QString &text, const TextLook &look, int width, int height)
{
    if (text.trimmed().isEmpty() || width < 1 || height < 1)
        return {};
    const auto word = [&](const char *name) { return word_of(look, name); };
    const auto number = [&](const char *name) { return word(name).toDouble(); };
    const double scale = std::min(width, height) / 1080.0;
    const Layout l = lay_out(text, look, width, height);
    const auto &[font, lines, size, left, top, wide, tall, lineHeight, ascent, step] = l;
    const QString align = word("align");

    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    for (int i = 0; i < lines.size(); ++i) {
        const double x = align == QLatin1String("left")    ? left
                         : align == QLatin1String("right") ? left + wide - lines[i].width
                                                           : left + (wide - lines[i].width) / 2;
        path.addText(x, top + ascent + step * i, font, lines[i].text);
    }

    QImage image(width, height, QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if (word("box") == QLatin1String("1")) {
        QColor box(word("box_color"));
        box.setAlphaF(float(std::clamp(number("box_opacity") / 100, 0.0, 1.0)));
        p.setBrush(box);
        const double padX = size * 0.35, padY = size * 0.14;
        p.drawRoundedRect(QRectF(left - padX, top - padY, wide + 2 * padX, tall + 2 * padY), size * 0.12, size * 0.12);
    }
    if (const double shadow = std::clamp(number("shadow") / 100, 0.0, 1.0); shadow > 0) {
        /* Soft: the same words, a few times around where it falls. */
        const double reach = size * 0.05;
        QColor dark(Qt::black);
        dark.setAlphaF(float(shadow / 6));
        p.setBrush(dark);
        for (int i = 0; i < 12; ++i) {
            const double turn = i * 3.14159265 / 6, r = reach * (i % 2 ? 0.45 : 0.9);
            p.drawPath(path.translated(reach * 0.8 + std::cos(turn) * r, reach * 0.8 + std::sin(turn) * r));
        }
    }
    if (const double stroke = number("stroke") * scale; stroke > 0) {
        QPen pen(QColor(word("stroke_color")), stroke * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.strokePath(path, pen);
    }
    p.fillPath(path, QColor(word("color")));
    p.end();
    return image.convertToFormat(QImage::Format_RGBA8888);
}

} // namespace flux::vision
