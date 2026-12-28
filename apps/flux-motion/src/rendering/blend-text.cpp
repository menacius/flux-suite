/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Font scaling and line alignment follow Blender (vfont.cc, blf.cc),
 * copyright the Blender Authors. */
#include "blend-text.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPainterPath>
#include <QPolygonF>
#include <QRawFont>
#include <QStringList>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace fxm::object3d::blend {
namespace {

int big_endian_16(const QByteArray &data, int at)
{
    if (at + 2 > data.size())
        return 0;
    return static_cast<qint16>((static_cast<unsigned char>(data[at]) << 8) |
                               static_cast<unsigned char>(data[at + 1]));
}

QByteArray font_bytes(const TextSettings &settings)
{
    if (!settings.font_data.isEmpty())
        return settings.font_data;
    const QString windows = qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows")) +
                            QStringLiteral("/Fonts/");
    QStringList candidates;
    if (!settings.font_path.isEmpty())
        candidates << settings.font_path << windows + QFileInfo(settings.font_path).fileName();
    /* Blender's built-in font, or a missing one. */
    candidates << windows + QStringLiteral("arial.ttf") << windows + QStringLiteral("segoeui.ttf");
#ifndef Q_OS_WIN
    /* The fonts Linux distributions ship. */
    candidates << QStringLiteral("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf")
               << QStringLiteral("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
               << QStringLiteral("/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf")
               << QStringLiteral("/usr/share/fonts/TTF/DejaVuSans.ttf");
#endif
    for (const QString &candidate : candidates) {
        QFile file(candidate);
        if (file.open(QIODevice::ReadOnly))
            return file.readAll();
    }
    return {};
}

/* Winding number of a point against every contour. */
int winding(const std::vector<QPolygonF> &contours, const QPointF &p)
{
    int count = 0;
    for (const QPolygonF &c : contours)
        for (qsizetype i = 0; i + 1 < c.size(); ++i) {
            const QPointF &a = c[i], &b = c[i + 1];
            if ((a.y() <= p.y()) == (b.y() <= p.y()))
                continue;
            if (a.x() + (b.x() - a.x()) * (p.y() - a.y()) / (b.y() - a.y()) > p.x())
                count += b.y() > a.y() ? 1 : -1;
        }
    return count;
}

struct Builder {
    RawMesh mesh;

    int vertex(double x, double y, double z)
    {
        mesh.positions.push_back({static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)});
        return static_cast<int>(mesh.positions.size()) - 1;
    }
    void face(std::initializer_list<int> corners, bool smooth)
    {
        mesh.corner_verts.insert(mesh.corner_verts.end(), corners.begin(), corners.end());
        mesh.face_offsets.push_back(static_cast<int>(mesh.corner_verts.size()));
        mesh.face_smooth.push_back(smooth ? 1 : 0);
    }
};

/* Fills the contours (non-zero winding) with horizontal trapezoids. */
void add_caps(Builder &out, const std::vector<QPolygonF> &contours, double extrude)
{
    std::vector<double> levels;
    struct Edge { QPointF low, high; int direction; };
    std::vector<Edge> edges;
    for (const QPolygonF &c : contours)
        for (qsizetype i = 0; i < c.size(); ++i) {
            levels.push_back(c[i].y());
            if (i + 1 >= c.size() || c[i].y() == c[i + 1].y())
                continue;
            if (c[i].y() < c[i + 1].y())
                edges.push_back({c[i], c[i + 1], 1});
            else
                edges.push_back({c[i + 1], c[i], -1});
        }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
    auto x_at = [](const Edge &e, double y) {
        return e.low.x() + (e.high.x() - e.low.x()) * (y - e.low.y()) / (e.high.y() - e.low.y());
    };
    for (std::size_t s = 0; s + 1 < levels.size(); ++s) {
        const double bottom = levels[s], top = levels[s + 1], middle = (bottom + top) / 2;
        std::vector<std::pair<double, const Edge *>> crossing;
        for (const Edge &e : edges)
            if (e.low.y() <= bottom && e.high.y() >= top)
                crossing.push_back({x_at(e, middle), &e});
        std::sort(crossing.begin(), crossing.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
        int count = 0;
        const Edge *left = nullptr;
        for (const auto &[x, edge] : crossing) {
            const int before = count;
            count += edge->direction;
            if (before == 0 && count != 0) {
                left = edge;
            } else if (before != 0 && count == 0 && left) {
                const double corners[4][2] = {{x_at(*left, bottom), bottom}, {x_at(*edge, bottom), bottom},
                                              {x_at(*edge, top), top}, {x_at(*left, top), top}};
                for (int side = extrude > 0 ? 1 : 0; side >= 0; --side) {
                    const double z = extrude > 0 ? (side ? extrude : -extrude) : 0.0;
                    int v[4];
                    for (int i = 0; i < 4; ++i)
                        v[i] = out.vertex(corners[i][0], corners[i][1], z);
                    if (extrude > 0 && side == 0)
                        out.face({v[3], v[2], v[1], v[0]}, false);
                    else
                        out.face({v[0], v[1], v[2], v[3]}, false);
                }
            }
        }
    }
}

void add_sides(Builder &out, const std::vector<QPolygonF> &contours, double extrude)
{
    for (const QPolygonF &c : contours) {
        const int points = static_cast<int>(c.size()) - 1; /* the last repeats the first */
        if (points < 3)
            continue;
        /* Whether the fill lies to the left of the contour's direction. */
        bool interior_left = true;
        for (int i = 0; i < points; ++i) {
            const QPointF d = c[i + 1] - c[i];
            const double length = std::hypot(d.x(), d.y());
            if (length < 1.0e-9)
                continue;
            const QPointF probe = (c[i] + c[i + 1]) / 2 +
                                  QPointF(-d.y(), d.x()) / length * std::min(length, 1.0e-3);
            interior_left = winding(contours, probe) != 0;
            break;
        }
        std::vector<int> back, front;
        for (int i = 0; i < points; ++i) {
            const QPointF &p = c[interior_left ? i : points - 1 - i];
            back.push_back(out.vertex(p.x(), p.y(), -extrude));
            front.push_back(out.vertex(p.x(), p.y(), extrude));
        }
        for (int i = 0; i < points; ++i) {
            const int j = (i + 1) % points;
            out.face({back[static_cast<std::size_t>(i)], back[static_cast<std::size_t>(j)],
                      front[static_cast<std::size_t>(j)], front[static_cast<std::size_t>(i)]}, true);
        }
    }
}

} // namespace

RawMesh text_mesh(const TextSettings &settings)
{
    Builder out;
    out.mesh.face_offsets.push_back(0);
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        out.mesh.error = "Text objects cannot be read here.";
        return out.mesh;
    }
    const QByteArray data = font_bytes(settings);
    QRawFont probe;
    probe.loadFromData(data, 1000.0, QFont::PreferNoHinting);
    if (!probe.isValid())
        return out.mesh;
    const QByteArray head = probe.fontTable("head"), hhea = probe.fontTable("hhea");
    const double units = static_cast<quint16>(big_endian_16(head, 18));
    const double height = big_endian_16(head, 42) - big_endian_16(head, 38); /* bbox */
    const double ascender = big_endian_16(hhea, 4), descender = big_endian_16(hhea, 6);
    if (units <= 0 || height <= 0)
        return out.mesh;
    QRawFont font;
    font.loadFromData(data, units, QFont::PreferNoHinting);
    if (!font.isValid())
        return out.mesh;

    const double scale = 1.0 / height;
    const double em_height = ascender > descender ? (ascender - descender) / height : 1.0;
    const double ascent = (ascender > descender ? ascender / (ascender - descender) : 0.8) * em_height;
    const double descent = em_height - ascent;
    const double extra = 0.5 * settings.spacing - 0.5;

    QString text = settings.text.left(4000);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    const QStringList lines = text.split(QLatin1Char('\n'));
    const int line_count = static_cast<int>(lines.size());
    double lift = 0.0;
    switch (settings.align_y) {
    case 1: lift = -ascent; break;
    case 2: lift = (em_height + (line_count - 1) * settings.line_distance) * 0.5 - ascent; break;
    case 3: lift = (line_count - 1) * settings.line_distance; break;
    case 4: lift = (line_count - 1) * settings.line_distance + descent; break;
    default: break;
    }

    std::vector<QPolygonF> contours;
    const int pieces = std::clamp(settings.resolution, 1, 32);
    for (int line = 0; line < line_count; ++line) {
        const QList<quint32> glyphs = font.glyphIndexesForString(lines[line]);
        const QList<QPointF> advances =
            font.advancesForGlyphIndexes(glyphs, QRawFont::SeparateAdvances);
        double width = 0.0;
        for (const QPointF &advance : advances)
            width += advance.x() * scale + extra;
        double x = settings.align_x == 1 ? -width / 2 : settings.align_x == 2 ? -width : 0.0;
        const double y = -line * settings.line_distance + lift;
        for (qsizetype g = 0; g < glyphs.size() && g < advances.size(); ++g) {
            const QPainterPath path = font.pathForGlyph(glyphs[g]);
            /* Glyph paths run Y down in font units; each curve becomes
             * `pieces` straight lines. */
            QPolygonF contour;
            auto place = [&](const QPointF &p) {
                return QPointF((p.x() * scale + x) * settings.size,
                               (-p.y() * scale + y) * settings.size);
            };
            auto close = [&]() {
                if (contour.size() > 2) {
                    if (contour.first() != contour.last())
                        contour.append(contour.first());
                    contours.push_back(contour);
                }
                contour.clear();
            };
            QPointF current;
            for (int i = 0; i < path.elementCount(); ++i) {
                const QPainterPath::Element e = path.elementAt(i);
                if (e.isMoveTo()) {
                    close();
                    current = e;
                    contour.append(place(current));
                } else if (e.isLineTo()) {
                    current = e;
                    contour.append(place(current));
                } else if (e.isCurveTo() && i + 2 < path.elementCount()) {
                    const QPointF c1 = e, c2 = path.elementAt(i + 1), end = path.elementAt(i + 2);
                    for (int step = 1; step <= pieces; ++step) {
                        const double t = static_cast<double>(step) / pieces, u = 1.0 - t;
                        contour.append(place(u * u * u * current + 3 * u * u * t * c1 +
                                             3 * u * t * t * c2 + t * t * t * end));
                    }
                    current = end;
                    i += 2;
                }
            }
            close();
            x += advances[g].x() * scale + extra;
        }
    }

    const double extrude = std::max(0.0, settings.extrude);
    add_caps(out, contours, extrude);
    if (extrude > 0)
        add_sides(out, contours, extrude);
    /* Round walls shade smoothly, letter corners stay sharp. */
    out.mesh.smooth_angle = 0.7;
    return out.mesh;
}

} // namespace fxm::object3d::blend
