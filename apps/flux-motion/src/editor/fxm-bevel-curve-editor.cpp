#include "fxm-bevel-curve-editor.h"

#include "fxm-modern-controls.h"
#include "title-assets.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace fxm::ui {
namespace {

constexpr int kMargin = 7;
constexpr double kHitRadius = 8.0;
constexpr double kZoomSteps[] = {1.0, 1.5, 2.0, 3.0, 4.0};
constexpr int kLastZoom = 4;

QString preset_path()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.flux-motion");
    QDir dir(base);
    dir.mkpath(QStringLiteral("style-presets"));
    return dir.filePath(QStringLiteral("style-presets/bevel-profiles.json"));
}

QJsonArray points_to_json(const std::vector<BevelCurvePoint> &points)
{
    QJsonArray array;
    for (const BevelCurvePoint &point : points)
        array.append(QJsonArray {point.x, point.y, point.smooth});
    return array;
}

std::vector<BevelCurvePoint> points_from_json(const QJsonArray &array)
{
    std::vector<BevelCurvePoint> points;
    for (const QJsonValue &value : array) {
        const QJsonArray entry = value.toArray();
        if (entry.size() >= 3)
            points.push_back({entry.at(0).toDouble(), entry.at(1).toDouble(),
                              entry.at(2).toBool()});
    }
    return fxm::bevel_curve::sanitized(std::move(points));
}

bool same_shape(const std::vector<BevelCurvePoint> &a,
                const std::vector<BevelCurvePoint> &b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::abs(a[i].x - b[i].x) > 1.0e-4 ||
            std::abs(a[i].y - b[i].y) > 1.0e-4 || a[i].smooth != b[i].smooth)
            return false;
    return true;
}

std::vector<std::pair<QString, std::vector<BevelCurvePoint>>> built_in_presets()
{
    return {
        {QStringLiteral("Linear"), fxm::bevel_curve::straight()},
        {QStringLiteral("Round"), {{0, 1, true}, {1, 0, true}}},
        {QStringLiteral("Cove"),
         {{0, 1, false}, {0.076, 0.617, true}, {0.293, 0.293, true},
          {0.617, 0.076, true}, {1, 0, false}}},
        {QStringLiteral("Ogee"),
         {{0, 1, true}, {0.22, 0.88, true}, {0.5, 0.5, true},
          {0.78, 0.12, true}, {1, 0, false}}},
        {QStringLiteral("Steps"),
         {{0, 1, false}, {0.3, 1, false}, {0.34, 0.67, false},
          {0.63, 0.67, false}, {0.67, 0.33, false}, {0.96, 0.33, false},
          {1, 0, false}}},
        {QStringLiteral("Groove"),
         {{0, 1, false}, {0.3, 0.86, false}, {0.45, 0.55, true},
          {0.6, 0.82, false}, {1, 0, false}}},
    };
}

} // namespace

/* The graph: face level on top, flat face to the left, wall to the right. */
class BevelGraph final : public QWidget {
public:
    explicit BevelGraph(BevelCurveEditor *owner) : QWidget(owner), owner_(owner)
    {
        setMinimumHeight(120);
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setFocusPolicy(Qt::ClickFocus);
        setMouseTracking(true);
        setToolTip(QStringLiteral(
            "Cross-section of the bevel: the flat face is on the left, the side "
            "wall on the right. Click the curve or double-click to add a point, "
            "drag to move it, Delete or right-click to remove it. Drag the "
            "background to pan when zoomed."));
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return std::clamp(width, 120, 240); }
    QSize sizeHint() const override { return QSize(200, 200); }
    void resizeEvent(QResizeEvent *) override
    {
        const int height = heightForWidth(width());
        if (minimumHeight() != height)
            setFixedHeight(height);
    }

    int selected = -1;
    bool dragging = false;

    int zoom_level() const { return zoom_; }
    void set_zoom(int level)
    {
        zoom_ = std::clamp(level, 0, kLastZoom);
        if (selected >= 0 && selected < static_cast<int>(owner_->points_.size()))
            centre_ = QPointF(owner_->points_[selected].x, owner_->points_[selected].y);
        clamp_centre();
        owner_->refresh_controls();
        update();
    }

    void remove_selected()
    {
        auto points = owner_->points_;
        if (selected <= 0 || selected + 1 >= static_cast<int>(points.size()))
            return;
        points.erase(points.begin() + selected);
        selected = -1;
        owner_->apply(std::move(points));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = palette();
        const QRectF frame = plot();
        const QColor base = pal.color(QPalette::Base);
        const bool dark = base.lightness() < 128;
        const QColor air = dark ? base.lighter(170) : base;
        const QColor solid = dark ? base.lighter(122) : base.darker(112);
        painter.fillRect(frame, air);
        painter.save();
        painter.setClipRect(frame);

        QPainterPath curve;
        const auto &points = owner_->points_;
        curve.moveTo(map(points.front().x, points.front().y));
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const fxm::bevel_curve::Span span = fxm::bevel_curve::span(points, i);
            curve.cubicTo(map(span.x[1], span.y[1]), map(span.x[2], span.y[2]),
                          map(span.x[3], span.y[3]));
        }
        QPainterPath below = curve;
        below.lineTo(map(1.0, -1.0));
        below.lineTo(map(-1.0, -1.0));
        below.lineTo(map(-1.0, 1.0));
        below.closeSubpath();
        painter.fillPath(below, solid);

        QColor grid = pal.color(QPalette::Text);
        grid.setAlpha(36);
        painter.setPen(QPen(grid, 1.0));
        for (int k = 0; k <= 4; ++k) {
            const double v = k / 4.0;
            painter.drawLine(map(v, -0.0), map(v, 1.0));
            painter.drawLine(map(0.0, v), map(1.0, v));
        }
        painter.setPen(QPen(pal.color(QPalette::Text), 1.6));
        painter.drawPath(curve);
        painter.restore();

        painter.setPen(QPen(pal.color(QPalette::Mid), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(frame);
        for (int i = 0; i < static_cast<int>(points.size()); ++i) {
            const QPointF at = map(points[i].x, points[i].y);
            if (!frame.adjusted(-1, -1, 1, 1).contains(at))
                continue;
            painter.setPen(QPen(pal.color(QPalette::Base), 1.0));
            painter.setBrush(i == selected ? pal.color(QPalette::Highlight)
                                           : pal.color(QPalette::Text));
            const double radius = i == selected ? 5.0 : 4.0;
            if (points[i].smooth)
                painter.drawEllipse(at, radius, radius);
            else
                painter.drawRect(QRectF(at.x() - radius + 0.5, at.y() - radius + 0.5,
                                        2 * radius - 1, 2 * radius - 1));
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        const QPointF at = event->position();
        const int hit = point_at(at);
        if (event->button() == Qt::RightButton) {
            if (hit >= 0) {
                selected = hit;
                owner_->refresh_controls();
                update();
                owner_->show_menu();
            }
            return;
        }
        if (event->button() != Qt::LeftButton)
            return;
        if (hit >= 0) {
            selected = hit;
            owner_->refresh_controls();
            if (hit > 0 && hit + 1 < static_cast<int>(owner_->points_.size()))
                begin_drag();
        } else if (near_curve(at)) {
            if (insert(at))
                begin_drag();
        } else {
            selected = -1;
            owner_->refresh_controls();
            panning_ = zoom_ > 0;
            pan_from_ = at;
        }
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && point_at(event->position()) < 0 &&
            plot().contains(event->position()) && insert(event->position()))
            update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        const QPointF at = event->position();
        if (dragging && selected > 0 &&
            selected + 1 < static_cast<int>(owner_->points_.size())) {
            const QPointF value = unmap(at);
            auto &points = owner_->points_;
            const double low = points[selected - 1].x + fxm::bevel_curve::kMinimumGap;
            const double high = points[selected + 1].x - fxm::bevel_curve::kMinimumGap;
            points[selected].x = std::clamp(value.x(), low, std::max(low, high));
            points[selected].y = std::clamp(value.y(), 0.0, 1.0);
            owner_->edited();
            update();
        } else if (panning_) {
            const QPointF delta = at - pan_from_;
            pan_from_ = at;
            const double zoom = kZoomSteps[zoom_];
            centre_ -= QPointF(delta.x() / plot().width() / zoom,
                               -delta.y() / plot().height() / zoom);
            clamp_centre();
            update();
        } else {
            setCursor(point_at(at) >= 0 ? Qt::SizeAllCursor
                      : near_curve(at) ? Qt::CrossCursor : Qt::ArrowCursor);
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        panning_ = false;
        if (dragging) {
            dragging = false;
            if (owner_->on_drag)
                owner_->on_drag(false);
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            remove_selected();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    /* Delete must reach the graph, not the layer-delete shortcut. */
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ShortcutOverride) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
                event->accept();
                return true;
            }
        }
        return QWidget::event(event);
    }

private:
    QRectF plot() const
    {
        return QRectF(rect()).adjusted(kMargin, kMargin, -kMargin, -kMargin);
    }
    QPointF map(double x, double y) const
    {
        const QRectF frame = plot();
        const double zoom = kZoomSteps[zoom_];
        return QPointF(
            frame.center().x() + (x - centre_.x()) * zoom * frame.width(),
            frame.center().y() - (y - centre_.y()) * zoom * frame.height());
    }
    QPointF unmap(const QPointF &p) const
    {
        const QRectF frame = plot();
        const double zoom = kZoomSteps[zoom_];
        return QPointF(
            centre_.x() + (p.x() - frame.center().x()) / (zoom * frame.width()),
            centre_.y() - (p.y() - frame.center().y()) / (zoom * frame.height()));
    }
    void clamp_centre()
    {
        const double half = 0.5 / kZoomSteps[zoom_];
        centre_.setX(std::clamp(centre_.x(), half, 1.0 - half));
        centre_.setY(std::clamp(centre_.y(), half, 1.0 - half));
    }
    int point_at(const QPointF &p) const
    {
        int best = -1;
        double distance = kHitRadius;
        for (int i = 0; i < static_cast<int>(owner_->points_.size()); ++i) {
            const QPointF delta = map(owner_->points_[i].x, owner_->points_[i].y) - p;
            const double d = std::hypot(delta.x(), delta.y());
            if (d <= distance) {
                best = i;
                distance = d;
            }
        }
        return best;
    }
    bool near_curve(const QPointF &p) const
    {
        const auto &points = owner_->points_;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const fxm::bevel_curve::Span span = fxm::bevel_curve::span(points, i);
            for (int k = 0; k <= 64; ++k) {
                double x = 0.0, y = 0.0;
                span.evaluate(k / 64.0, x, y);
                const QPointF delta = map(x, y) - p;
                if (std::hypot(delta.x(), delta.y()) <= 6.0)
                    return true;
            }
        }
        return false;
    }
    bool insert(const QPointF &p)
    {
        auto points = owner_->points_;
        if (points.size() >= fxm::bevel_curve::kMaximumPoints)
            return false;
        const QPointF value = unmap(p);
        std::size_t at = 1;
        while (at + 1 < points.size() && points[at].x < value.x())
            ++at;
        const double low = points[at - 1].x + fxm::bevel_curve::kMinimumGap;
        const double high = points[at].x - fxm::bevel_curve::kMinimumGap;
        if (low > high)
            return false;
        const bool smooth = fxm::bevel_curve::span_is_curved(points, at - 1);
        points.insert(points.begin() + static_cast<std::ptrdiff_t>(at),
                      {std::clamp(value.x(), low, high),
                       std::clamp(value.y(), 0.0, 1.0), smooth});
        selected = static_cast<int>(at);
        owner_->apply(std::move(points));
        return true;
    }
    void begin_drag()
    {
        dragging = true;
        if (owner_->on_drag)
            owner_->on_drag(true);
    }

    BevelCurveEditor *owner_;
    int zoom_ = 0;
    QPointF centre_ {0.5, 0.5};
    bool panning_ = false;
    QPointF pan_from_;
};

BevelCurveEditor::BevelCurveEditor(QWidget *parent) : QWidget(parent)
{
    QFile file(preset_path());
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonArray stored = QJsonDocument::fromJson(file.readAll())
            .object().value(QStringLiteral("presets")).toArray();
        for (const QJsonValue &value : stored) {
            const QJsonObject object = value.toObject();
            const QString name = object.value(QStringLiteral("name")).toString();
            if (!name.isEmpty())
                user_presets_.push_back({name, points_from_json(
                    object.value(QStringLiteral("points")).toArray())});
        }
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 2, 0, 2);
    root->setSpacing(4);

    presets_box_ = new QComboBox(this);
    presets_box_->setFixedHeight(24);
    presets_box_->setPlaceholderText(QStringLiteral("Preset"));
    root->addWidget(presets_box_);

    auto *tools = new QHBoxLayout();
    tools->setSpacing(2);
    auto tool = [&](const char *icon, const QString &tip) {
        auto *button = new QToolButton(this);
        button->setProperty("fxmPreserveButtonMetrics", true);
        button->setIcon(fxm_icon(icon));
        button->setIconSize(QSize(14, 14));
        button->setFixedSize(24, 22);
        button->setToolTip(tip);
        button->setAccessibleName(tip);
        return button;
    };
    zoom_in_ = tool("zoom-in.svg", QStringLiteral("Zoom in"));
    zoom_out_ = tool("zoom-out.svg", QStringLiteral("Zoom out"));
    auto *reverse = tool("curve-reverse.svg",
                         QStringLiteral("Flip profile (turns convex into concave)"));
    smooth_ = tool("curve-point-smooth.svg",
                   QStringLiteral("Smooth point: round the curve through the selected point"));
    smooth_->setCheckable(true);
    auto *more = tool("chevron-down.svg", QStringLiteral("Profile options and presets"));
    tools->addWidget(zoom_in_);
    tools->addWidget(zoom_out_);
    tools->addStretch(1);
    tools->addWidget(reverse);
    tools->addWidget(smooth_);
    tools->addWidget(more);
    root->addLayout(tools);

    graph_ = new BevelGraph(this);
    root->addWidget(graph_);

    straight_ = new FxmSwitch(QStringLiteral("Sample Straight Edges"), this);
    straight_->setToolTip(QStringLiteral(
        "Also spend Bevel Segments on the straight parts of the profile."));
    even_ = new FxmSwitch(QStringLiteral("Sample Even Lengths"), this);
    even_->setToolTip(QStringLiteral(
        "Spread Bevel Segments so that they are equally long."));
    root->addWidget(straight_);
    root->addWidget(even_);

    connect(presets_box_, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        const auto list = presets();
        const int preset = presets_box_->itemData(index).toInt();
        if (preset < 0 || preset >= static_cast<int>(list.size()))
            return;
        graph_->selected = -1;
        apply(list[preset].points);
    });
    connect(zoom_in_, &QToolButton::clicked, this,
            [this]() { graph_->set_zoom(graph_->zoom_level() + 1); });
    connect(zoom_out_, &QToolButton::clicked, this,
            [this]() { graph_->set_zoom(graph_->zoom_level() - 1); });
    connect(reverse, &QToolButton::clicked, this, [this]() {
        std::vector<BevelCurvePoint> flipped;
        for (auto it = points_.rbegin(); it != points_.rend(); ++it)
            flipped.push_back({1.0 - it->x, 1.0 - it->y, it->smooth});
        if (graph_->selected >= 0)
            graph_->selected = static_cast<int>(points_.size()) - 1 - graph_->selected;
        apply(std::move(flipped));
    });
    connect(smooth_, &QToolButton::clicked, this, [this](bool on) {
        if (graph_->selected < 0 || graph_->selected >= static_cast<int>(points_.size()))
            return;
        auto points = points_;
        points[graph_->selected].smooth = on;
        apply(std::move(points));
    });
    connect(more, &QToolButton::clicked, this, [this]() { show_menu(); });
    connect(straight_, &QCheckBox::toggled, this, [this]() { edited(); });
    connect(even_, &QCheckBox::toggled, this, [this]() { edited(); });

    refresh_presets();
    refresh_controls();
}

bool BevelCurveEditor::sample_straight() const { return straight_->isChecked(); }
bool BevelCurveEditor::sample_even() const { return even_->isChecked(); }

void BevelCurveEditor::set_profile(const std::vector<BevelCurvePoint> &points,
                                   bool sample_straight, bool sample_even)
{
    if (graph_->dragging)
        return;
    auto next = fxm::bevel_curve::sanitized(points);
    if (!same_shape(next, points_)) {
        if (next.size() != points_.size())
            graph_->selected = -1;
        points_ = std::move(next);
    }
    {
        const QSignalBlocker block_straight(straight_);
        const QSignalBlocker block_even(even_);
        straight_->setChecked(sample_straight);
        even_->setChecked(sample_even);
    }
    refresh_controls();
    graph_->update();
}

void BevelCurveEditor::apply(std::vector<BevelCurvePoint> points)
{
    points_ = fxm::bevel_curve::sanitized(std::move(points));
    if (graph_->selected >= static_cast<int>(points_.size()))
        graph_->selected = -1;
    edited();
    graph_->update();
}

void BevelCurveEditor::edited()
{
    refresh_controls();
    if (on_changed)
        on_changed();
}

std::vector<BevelCurveEditor::Preset> BevelCurveEditor::presets() const
{
    std::vector<Preset> list;
    for (auto &preset : built_in_presets())
        list.push_back({preset.first, preset.second});
    list.insert(list.end(), user_presets_.begin(), user_presets_.end());
    return list;
}

void BevelCurveEditor::refresh_presets()
{
    const QSignalBlocker block(presets_box_);
    presets_box_->clear();
    const auto list = presets();
    const int built_in = static_cast<int>(built_in_presets().size());
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        if (i == built_in)
            presets_box_->insertSeparator(presets_box_->count());
        presets_box_->addItem(list[i].name, i);
    }
    presets_box_->setCurrentIndex(-1);
}

void BevelCurveEditor::refresh_controls()
{
    const bool has_point =
        graph_ && graph_->selected >= 0 &&
        graph_->selected < static_cast<int>(points_.size());
    smooth_->setEnabled(has_point);
    smooth_->setChecked(has_point && points_[graph_->selected].smooth);
    zoom_in_->setEnabled(graph_ && graph_->zoom_level() < kLastZoom);
    zoom_out_->setEnabled(graph_ && graph_->zoom_level() > 0);

    /* The list names the shown curve when it is a preset. */
    int match = -1;
    const auto list = presets();
    for (int i = 0; i < static_cast<int>(list.size()) && match < 0; ++i)
        if (same_shape(list[i].points, points_))
            match = presets_box_->findData(i);
    const QSignalBlocker block(presets_box_);
    presets_box_->setCurrentIndex(match);
}

void BevelCurveEditor::save_preset()
{
    bool accepted = false;
    const QString name = QInputDialog::getText(
        this, QStringLiteral("Save Bevel Preset"), QStringLiteral("Preset name:"),
        QLineEdit::Normal, QString(), &accepted).trimmed();
    if (!accepted || name.isEmpty())
        return;
    auto existing = std::find_if(user_presets_.begin(), user_presets_.end(),
        [&](const Preset &preset) {
            return preset.name.compare(name, Qt::CaseInsensitive) == 0;
        });
    if (existing != user_presets_.end())
        *existing = {name, points_};
    else
        user_presets_.push_back({name, points_});
    store_presets();
}

void BevelCurveEditor::store_presets()
{
    QJsonArray stored;
    for (const Preset &preset : user_presets_)
        stored.append(QJsonObject {{QStringLiteral("name"), preset.name},
                                   {QStringLiteral("points"), points_to_json(preset.points)}});
    QSaveFile file(preset_path());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject {{QStringLiteral("presets"), stored}}).toJson());
        file.commit();
    }
    refresh_presets();
    refresh_controls();
}

void BevelCurveEditor::show_menu()
{
    QMenu menu(this);
    const int selected = graph_->selected;
    QAction *remove = menu.addAction(QStringLiteral("Delete Point"),
                                     [this]() { graph_->remove_selected(); });
    remove->setEnabled(selected > 0 && selected + 1 < static_cast<int>(points_.size()));
    auto set_all = [this](bool smooth) {
        auto points = points_;
        for (BevelCurvePoint &point : points)
            point.smooth = smooth;
        apply(std::move(points));
    };
    menu.addAction(QStringLiteral("Smooth All Points"), [set_all]() { set_all(true); });
    menu.addAction(QStringLiteral("Sharpen All Points"), [set_all]() { set_all(false); });
    menu.addAction(QStringLiteral("Reset Curve"), [this]() {
        graph_->selected = -1;
        graph_->set_zoom(0);
        apply(fxm::bevel_curve::straight());
    });
    menu.addSeparator();
    menu.addAction(QStringLiteral("Save as Preset…"), [this]() { save_preset(); });
    QMenu *removal = menu.addMenu(QStringLiteral("Delete Preset"));
    removal->setEnabled(!user_presets_.empty());
    for (std::size_t i = 0; i < user_presets_.size(); ++i)
        removal->addAction(user_presets_[i].name, [this, i]() {
            if (i >= user_presets_.size())
                return;
            user_presets_.erase(user_presets_.begin() + static_cast<std::ptrdiff_t>(i));
            store_presets();
        });
    menu.exec(QCursor::pos());
}

} // namespace fxm::ui
