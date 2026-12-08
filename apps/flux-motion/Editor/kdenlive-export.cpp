#include "kdenlive-export.h"
#include "title-localization.h"

#include "export-preview-view.h"
#include "mogrt-exporter.h"
#include "timecode-spinbox.h"
#include "title-assets.h"
#include "title-frame-renderer.h"

#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QXmlStreamWriter>
#include <QDialogButtonBox>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include "fxm-theme-style.h"

namespace fxm::kdenlive {

void frame_rate_fraction(double fps, int *numerator, int *denominator)
{
    fps = fps > 0.0 ? fps : 30.0;
    /* NTSC rates are exact multiples of 1000/1001. */
    const double ntsc = fps * 1.001;
    if (std::abs(ntsc - std::round(ntsc)) < 0.002 && std::abs(fps - std::round(fps)) > 0.002) {
        *numerator = static_cast<int>(std::lround(ntsc)) * 1000;
        *denominator = 1001;
        return;
    }
    int num = static_cast<int>(std::lround(fps * 1000.0));
    int den = 1000;
    const int divisor = std::gcd(num, den);
    *numerator = num / std::max(1, divisor);
    *denominator = den / std::max(1, divisor);
}

QString mlt_clip_xml(const MltClip &clip, const QString &root_folder)
{
    int fps_num = 30, fps_den = 1;
    frame_rate_fraction(clip.fps, &fps_num, &fps_den);
    const int divisor = std::max(1, std::gcd(clip.size.width(), clip.size.height()));
    QString xml;
    QXmlStreamWriter w(&xml);
    w.setAutoFormatting(true);
    w.writeStartDocument();
    w.writeStartElement(QStringLiteral("mlt"));
    w.writeAttribute(QStringLiteral("LC_NUMERIC"), QStringLiteral("C"));
    w.writeAttribute(QStringLiteral("version"), QStringLiteral("7.0.0"));
    w.writeAttribute(QStringLiteral("root"), QDir::fromNativeSeparators(root_folder));
    w.writeAttribute(QStringLiteral("producer"), QStringLiteral("producer0"));
    w.writeStartElement(QStringLiteral("profile"));
    w.writeAttribute(QStringLiteral("description"), fxm_tr("OBSTitles.FluxMotionXFps")
        .arg(clip.size.width()).arg(clip.size.height()).arg(clip.fps, 0, 'g', 5));
    w.writeAttribute(QStringLiteral("width"), QString::number(clip.size.width()));
    w.writeAttribute(QStringLiteral("height"), QString::number(clip.size.height()));
    w.writeAttribute(QStringLiteral("progressive"), QStringLiteral("1"));
    w.writeAttribute(QStringLiteral("sample_aspect_num"), QStringLiteral("1"));
    w.writeAttribute(QStringLiteral("sample_aspect_den"), QStringLiteral("1"));
    w.writeAttribute(QStringLiteral("display_aspect_num"), QString::number(clip.size.width() / divisor));
    w.writeAttribute(QStringLiteral("display_aspect_den"), QString::number(clip.size.height() / divisor));
    w.writeAttribute(QStringLiteral("frame_rate_num"), QString::number(fps_num));
    w.writeAttribute(QStringLiteral("frame_rate_den"), QString::number(fps_den));
    w.writeAttribute(QStringLiteral("colorspace"), QStringLiteral("709"));
    w.writeEndElement();

    w.writeStartElement(QStringLiteral("producer"));
    w.writeAttribute(QStringLiteral("id"), QStringLiteral("producer0"));
    w.writeAttribute(QStringLiteral("in"), QStringLiteral("0"));
    w.writeAttribute(QStringLiteral("out"), QString::number(std::max(0, clip.frame_count - 1)));
    auto property = [&w](const QString &name, const QString &value) {
        w.writeStartElement(QStringLiteral("property"));
        w.writeAttribute(QStringLiteral("name"), name);
        w.writeCharacters(value);
        w.writeEndElement();
    };
    property(QStringLiteral("length"), QString::number(clip.frame_count));
    property(QStringLiteral("eof"), QStringLiteral("pause"));
    property(QStringLiteral("resource"), clip.frames_folder + QLatin1Char('/') + clip.frame_pattern);
    property(QStringLiteral("ttl"), QStringLiteral("1"));
    property(QStringLiteral("begin"), QStringLiteral("0"));
    property(QStringLiteral("aspect_ratio"), QStringLiteral("1"));
    property(QStringLiteral("progressive"), QStringLiteral("1"));
    property(QStringLiteral("mlt_service"), QStringLiteral("qimage"));
    property(QStringLiteral("kdenlive:clipname"), clip.clip_name);
    w.writeEndElement();
    w.writeEndElement();
    w.writeEndDocument();
    return xml;
}

namespace {

using frame_export::TitleFrameRenderer;

const QString kTitle = fxm_tr("OBSTitles.ExportForKdenlive");

QString safe_file_stem(QString name)
{
    static const QString forbidden = QStringLiteral("<>:\"/\\|?*%");
    for (QChar &ch : name)
        if (forbidden.contains(ch) || ch.unicode() < 32)
            ch = QLatin1Char('_');
    name = name.trimmed();
    while (name.endsWith(QLatin1Char('.')))
        name.chop(1);
    return name.isEmpty() ? fxm_tr("OBSTitles.DockName") : name.left(120);
}

QString kdenlive_color(const QColor &color)
{
    return QStringLiteral("%1,%2,%3,%4").arg(color.red()).arg(color.green()).arg(color.blue()).arg(color.alpha());
}

QColor json_color(const QJsonValue &value, double alpha)
{
    const QJsonArray rgb = value.toArray();
    if (rgb.size() < 3)
        return QColor(255, 255, 255, std::clamp(static_cast<int>(std::lround(alpha * 255.0)), 0, 255));
    auto channel = [&rgb](int i) { return std::clamp(static_cast<int>(std::lround(rgb.at(i).toDouble() * 255.0)), 0, 255); };
    return QColor(channel(0), channel(1), channel(2),
                  std::clamp(static_cast<int>(std::lround(alpha * 255.0)), 0, 255));
}

int weight_from_style(const QString &style, bool bold)
{
    const QString s = style.toLower().remove(QLatin1Char(' ')).remove(QLatin1Char('-'));
    int weight = 400;
    const std::pair<const char *, int> names[] = {
        {"thin", 100}, {"hairline", 100}, {"extralight", 200}, {"ultralight", 200}, {"light", 300},
        {"medium", 500}, {"semibold", 600}, {"demibold", 600}, {"extrabold", 800},
        {"ultrabold", 800}, {"black", 900}, {"heavy", 900}, {"bold", 700}};
    for (const auto &entry : names) {
        if (s.contains(QLatin1String(entry.first))) {
            weight = entry.second;
            break;
        }
    }
    return bold ? std::max(weight, 700) : weight;
}

/* A text layer Kdenlive can reproduce as its own editable text: flat, upright
 * and without effects other than outline and drop shadow. */
bool text_layer_is_editable(const Layer &layer, double time)
{
    if (layer.type != LayerType::Text || layer.dimension_mode != LayerDimensionMode::TwoD ||
        !layer.transform_parent_id.empty() || layer.mask_mode != MaskMode::None ||
        layer.blend_mode != EffectBlendMode::Normal || layer.rich_text.ranges.size() > 1)
        return false;
    const double local = std::clamp(time - layer.in_time, 0.0, std::max(0.0, layer.out_time - layer.in_time));
    if (std::abs(std::fmod(layer.rotation.evaluate(local), 360.0)) > 0.01)
        return false;
    for (const LayerEffect &effect : layer.effects)
        if (effect.enabled && effect.type != LayerEffectType::DropShadow &&
            effect.type != LayerEffectType::Outline)
            return false;
    for (const TextAnimator &animator : layer.text_animators.animators)
        if (animator.enabled && !animator.transition_managed)
            return false;
    return true;
}

struct TitleItem {
    bool text = false;
    QString name;
    QPointF position;
    /* pixmap */
    QByteArray png;
    /* text */
    QString content;
    QFont font;
    QColor color;
    int alignment = 1;
    double line_spacing = 0.0;
    double letter_spacing = 0.0;
    double outline = 0.0;
    QColor outline_color;
    QString shadow;
};

QString kdenlive_title_xml(const std::vector<TitleItem> &items, const QSize &size, int duration_frames)
{
    QString xml;
    QXmlStreamWriter w(&xml);
    w.setAutoFormatting(true);
    w.writeStartElement(QStringLiteral("kdenlivetitle"));
    w.writeAttribute(QStringLiteral("LC_NUMERIC"), QStringLiteral("C"));
    w.writeAttribute(QStringLiteral("duration"), QString::number(duration_frames));
    w.writeAttribute(QStringLiteral("out"), QString::number(std::max(0, duration_frames - 1)));
    w.writeAttribute(QStringLiteral("width"), QString::number(size.width()));
    w.writeAttribute(QStringLiteral("height"), QString::number(size.height()));
    int z = 0;
    for (const TitleItem &item : items) {
        w.writeStartElement(QStringLiteral("item"));
        w.writeAttribute(QStringLiteral("type"), item.text ? QStringLiteral("QGraphicsTextItem")
                                                           : QStringLiteral("QGraphicsPixmapItem"));
        w.writeAttribute(QStringLiteral("z-index"), QString::number(z++));
        w.writeStartElement(QStringLiteral("position"));
        w.writeAttribute(QStringLiteral("x"), QString::number(item.position.x(), 'f', 2));
        w.writeAttribute(QStringLiteral("y"), QString::number(item.position.y(), 'f', 2));
        w.writeStartElement(QStringLiteral("transform"));
        w.writeAttribute(QStringLiteral("zoom"), QStringLiteral("100"));
        w.writeCharacters(QStringLiteral("1,0,0,0,1,0,0,0,1"));
        w.writeEndElement();
        w.writeEndElement();
        w.writeStartElement(QStringLiteral("content"));
        if (item.text) {
            w.writeAttribute(QStringLiteral("font"), item.font.family());
            w.writeAttribute(QStringLiteral("font-weight"), QString::number(item.font.weight()));
            w.writeAttribute(QStringLiteral("font-bold"), item.font.weight() >= 600 ? QStringLiteral("1") : QStringLiteral("0"));
            w.writeAttribute(QStringLiteral("font-pixel-size"), QString::number(item.font.pixelSize()));
            w.writeAttribute(QStringLiteral("font-italic"), item.font.italic() ? QStringLiteral("1") : QStringLiteral("0"));
            w.writeAttribute(QStringLiteral("font-underline"), QStringLiteral("0"));
            w.writeAttribute(QStringLiteral("font-color"), kdenlive_color(item.color));
            w.writeAttribute(QStringLiteral("letter-spacing"), QString::number(qRound(item.letter_spacing)));
            w.writeAttribute(QStringLiteral("line-spacing"), QString::number(qRound(item.line_spacing)));
            w.writeAttribute(QStringLiteral("alignment"), QString::number(item.alignment));
            if (item.outline > 0.0) {
                w.writeAttribute(QStringLiteral("font-outline"), QString::number(item.outline, 'f', 1));
                w.writeAttribute(QStringLiteral("font-outline-color"), kdenlive_color(item.outline_color));
            }
            w.writeAttribute(QStringLiteral("shadow"),
                             item.shadow.isEmpty() ? QStringLiteral("0;#64000000;3;3;3") : item.shadow);
            w.writeAttribute(QStringLiteral("typewriter"), QStringLiteral("0;2;1;0;0"));
            w.writeCharacters(item.content);
        } else {
            w.writeAttribute(QStringLiteral("url"), item.name);
            w.writeAttribute(QStringLiteral("base64"), QString::fromLatin1(item.png.toBase64()));
        }
        w.writeEndElement();
        w.writeEndElement();
    }
    const QString viewport = QStringLiteral("0,0,%1,%2").arg(size.width()).arg(size.height());
    w.writeStartElement(QStringLiteral("startviewport"));
    w.writeAttribute(QStringLiteral("rect"), viewport);
    w.writeEndElement();
    w.writeStartElement(QStringLiteral("endviewport"));
    w.writeAttribute(QStringLiteral("rect"), viewport);
    w.writeEndElement();
    w.writeStartElement(QStringLiteral("background"));
    w.writeAttribute(QStringLiteral("color"), QStringLiteral("0,0,0,0"));
    w.writeEndElement();
    w.writeEndElement();
    return xml;
}

QByteArray png_of(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    writer.setQuality(30);
    writer.write(image);
    return bytes;
}

bool save_text(const QString &path, const QString &text, QString *error)
{
    QSaveFile file(path);
    const QByteArray data = text.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = QStringLiteral("Could not write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString());
        return false;
    }
    return true;
}

QLabel *muted_label(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setStyleSheet(fxm_themed(QStringLiteral("color: @muted;")));
    return label;
}

class KdenliveExportDialog final : public QDialog {
public:
    KdenliveExportDialog(QWidget *parent, const Title &title, double current_time)
        : QDialog(parent), renderer_(std::make_unique<TitleFrameRenderer>(title))
    {
        fxm_apply_brand_icon(this);
        setWindowTitle(kTitle);
        setMinimumSize(900, 560);
        resize(1080, 640);
        build_ui(current_time);
        load_settings();
        preview_timer_.setSingleShot(true);
        connect(&preview_timer_, &QTimer::timeout, this, [this]() { render_preview(); });
        refresh_state();
        preview_timer_.start(0);
    }

protected:
    void reject() override
    {
        if (busy_) {
            cancel_ = true;
            return;
        }
        closing_ = true;
        QDialog::reject();
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (busy_) {
            cancel_ = true;
            event->ignore();
            return;
        }
        closing_ = true;
        QDialog::closeEvent(event);
    }

private:
    const Title &title() const { return renderer_->title(); }
    bool clip_mode() const { return clip_radio_->isChecked(); }
    double fps() const { return renderer_->frame_rate(); }

    void build_ui(double current_time)
    {
        auto *root = new QHBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);

        auto *left = new QWidget(this);
        auto *left_layout = new QVBoxLayout(left);
        left_layout->setContentsMargins(14, 14, 10, 12);
        preview_ = new frame_export::ExportPreviewView(left);
        left_layout->addWidget(preview_, 1);
        auto *scrub_row = new QHBoxLayout;
        scrub_ = new QSlider(Qt::Horizontal, left);
        times_ = frame_export::sample_times(0.0, std::max(title().duration, 1.0 / fps()), fps());
        scrub_->setRange(0, static_cast<int>(times_.size()) - 1);
        const auto it = std::lower_bound(times_.begin(), times_.end(), current_time - 1e-6);
        scrub_->setValue(static_cast<int>(std::min<std::ptrdiff_t>(it - times_.begin(),
                                                                   static_cast<std::ptrdiff_t>(times_.size()) - 1)));
        scrub_label_ = new QLabel(left);
        scrub_label_->setProperty("fxmRole", QStringLiteral("timecode"));
        scrub_label_->setMinimumWidth(170);
        scrub_label_->setAlignment(Qt::AlignCenter);
        scrub_row->addWidget(scrub_, 1);
        scrub_row->addWidget(scrub_label_);
        left_layout->addLayout(scrub_row);
        root->addWidget(left, 1);

        auto *divider = new QFrame(this);
        divider->setFixedWidth(1);
        divider->setStyleSheet(fxm_themed(QStringLiteral("background: @border;")));
        root->addWidget(divider);

        auto *right = new QWidget(this);
        right->setFixedWidth(392);
        auto *right_layout = new QVBoxLayout(right);
        right_layout->setContentsMargins(16, 14, 16, 12);
        right_layout->setSpacing(6);

        right_layout->addWidget(muted_label(QStringLiteral(
            "Creates a graphic that Kdenlive uses directly. Both kinds keep the transparency, "
            "so the graphic can sit on a track above your video."), right));

        clip_radio_ = new QRadioButton(fxm_tr("OBSTitles.AnimatedClip"), right);
        title_radio_ = new QRadioButton(fxm_tr("OBSTitles.TitleClipKdenlivetitle"), right);
        auto *group = new QButtonGroup(right);
        group->addButton(clip_radio_);
        group->addButton(title_radio_);
        clip_radio_->setChecked(true);
        QFont strong = clip_radio_->font();
        strong.setWeight(QFont::DemiBold);
        clip_radio_->setFont(strong);
        title_radio_->setFont(strong);
        right_layout->addSpacing(6);
        right_layout->addWidget(clip_radio_);
        auto *clip_hint = muted_label(QStringLiteral(
            "The full animation as PNG frames with an .mlt clip file. Add the .mlt to the "
            "Project Bin and it plays as one clip at the title's frame rate."), right);
        clip_hint->setContentsMargins(22, 0, 0, 4);
        right_layout->addWidget(clip_hint);
        right_layout->addWidget(title_radio_);
        auto *title_hint = muted_label(QStringLiteral(
            "One frame as a Title Editor document. Every top-level layer is a separate item "
            "you can move, resize or replace in Kdenlive."), right);
        title_hint->setContentsMargins(22, 0, 0, 4);
        right_layout->addWidget(title_hint);

        auto *form = new QFormLayout;
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(6);
        range_combo_ = new QComboBox(right);
        range_combo_->addItem(fxm_tr("OBSTitles.WholeTitle"), 0);
        if (title().loop_end > title().loop_start + 1e-6)
            range_combo_->addItem(fxm_tr("OBSTitles.LoopRegion"), 1);
        range_label_ = new QLabel(fxm_tr("OBSTitles.Range"), right);
        form->addRow(range_label_, range_combo_);
        duration_ = new QDoubleSpinBox(right);
        duration_->setRange(1.0 / fps(), 36000.0);
        duration_->setDecimals(2);
        duration_->setSuffix(QStringLiteral(" s"));
        duration_->setValue(std::max(1.0, title().duration));
        duration_label_ = new QLabel(fxm_tr("OBSTitles.ClipLength"), right);
        form->addRow(duration_label_, duration_);
        editable_text_ = new QCheckBox(fxm_tr("OBSTitles.KeepTextEditable"), right);
        editable_text_->setChecked(true);
        editable_text_->setToolTip(QStringLiteral(
            "Plain, upright text layers become Kdenlive text. Kdenlive draws text itself, so "
            "spacing can differ slightly; other layers are exact images."));
        form->addRow(QString(), editable_text_);
        right_layout->addLayout(form);
        summary_ = muted_label(QString(), right);
        right_layout->addWidget(summary_);

        auto *save_heading = new QLabel(fxm_tr("OBSTitles.SAVETO"), right);
        save_heading->setStyleSheet(fxm_themed(QStringLiteral("color: @muted; padding-top: 10px; font-weight: 600;")));
        right_layout->addWidget(save_heading);
        auto *path_row = new QHBoxLayout;
        path_edit_ = new QLineEdit(right);
        auto *browse = new QToolButton(right);
        browse->setText(QStringLiteral("…"));
        path_row->addWidget(path_edit_, 1);
        path_row->addWidget(browse);
        right_layout->addLayout(path_row);
        files_label_ = muted_label(QString(), right);
        right_layout->addWidget(files_label_);
        right_layout->addStretch(1);

        progress_ = new QProgressBar(right);
        progress_->hide();
        status_ = muted_label(QString(), right);
        status_->hide();
        right_layout->addWidget(progress_);
        right_layout->addWidget(status_);
        auto *buttons = new QDialogButtonBox(right);
        export_ = buttons->addButton(fxm_tr("OBSTitles.Export"), QDialogButtonBox::AcceptRole);
        export_->setIcon(fxm_icon("export.svg"));
        export_->setDefault(true);
        export_->setMinimumWidth(110);
        close_ = buttons->addButton(fxm_tr("OBSTitles.Close"), QDialogButtonBox::RejectRole);
        right_layout->addWidget(buttons);
        root->addWidget(right);

        connect(clip_radio_, &QRadioButton::toggled, this, [this]() {
            retarget_extension();
            refresh_state();
        });
        connect(range_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { refresh_state(); });
        connect(scrub_, &QSlider::valueChanged, this, [this](int) {
            refresh_state();
            preview_timer_.start(30);
        });
        connect(path_edit_, &QLineEdit::textChanged, this, [this]() { refresh_state(); });
        connect(browse, &QToolButton::clicked, this, [this]() { browse_path(); });
        connect(close_, &QPushButton::clicked, this, [this]() { reject(); });
        connect(export_, &QPushButton::clicked, this, [this]() { run_export(); });
    }

    double frame_time() const
    {
        return times_.empty() ? 0.0
            : times_[static_cast<std::size_t>(std::clamp(scrub_->value(), 0, static_cast<int>(times_.size()) - 1))];
    }

    std::vector<double> clip_times() const
    {
        if (range_combo_->currentData().toInt() == 1)
            return frame_export::sample_times(title().loop_start, title().loop_end, fps());
        return frame_export::sample_times(0.0, std::max(title().duration, 1.0 / fps()), fps());
    }

    QString extension() const { return clip_mode() ? QStringLiteral("mlt") : QStringLiteral("kdenlivetitle"); }

    QString chosen_path() const
    {
        QString path = QDir::fromNativeSeparators(path_edit_->text().trimmed());
        if (path.isEmpty())
            return path;
        QFileInfo info(path);
        if (info.suffix().compare(extension(), Qt::CaseInsensitive) != 0)
            path = QDir(info.path()).filePath(info.completeBaseName() + QLatin1Char('.') + extension());
        return path;
    }

    void retarget_extension()
    {
        const QString path = chosen_path();
        if (!path.isEmpty())
            path_edit_->setText(QDir::toNativeSeparators(path));
    }

    QString frames_folder_name() const { return QFileInfo(chosen_path()).completeBaseName() + QStringLiteral("_frames"); }

    QString frame_pattern(int count, int *digits_out = nullptr) const
    {
        const int digits = std::max(4, static_cast<int>(QString::number(std::max(0, count - 1)).size()));
        if (digits_out)
            *digits_out = digits;
        return QStringLiteral("%1_%%2d.png").arg(QFileInfo(chosen_path()).completeBaseName())
            .arg(digits, 2, 10, QLatin1Char('0'));
    }

    void refresh_state()
    {
        const bool clip = clip_mode();
        range_label_->setVisible(clip);
        range_combo_->setVisible(clip);
        duration_label_->setVisible(!clip);
        duration_->setVisible(!clip);
        editable_text_->setVisible(!clip);
        scrub_->setEnabled(!busy_);
        scrub_label_->setText(QStringLiteral("%1  ·  %2 / %3")
            .arg(TimecodeSpinBox::format_seconds(frame_time()))
            .arg(scrub_->value() + 1).arg(times_.size()));
        if (clip) {
            const std::size_t frames = clip_times().size();
            summary_->setText(fxm_tr("OBSTitles.FramesS34At5Fps")
                .arg(frames).arg(frames / fps(), 0, 'f', 2)
                .arg(renderer_->width()).arg(renderer_->height()).arg(fps(), 0, 'g', 5));
        } else {
            const std::size_t items = renderer_->stack().size();
            summary_->setText(fxm_tr("OBSTitles.Frame3OnePerTopLevelLayer")
                .arg(TimecodeSpinBox::format_seconds(frame_time()))
                .arg(items)
                .arg(items == 1 ? QStringLiteral("item") : QStringLiteral("items")));
        }
        const QString path = chosen_path();
        if (path.isEmpty()) {
            files_label_->setText(fxm_tr("OBSTitles.ChooseWhereToSaveTheGraphic"));
        } else if (clip) {
            files_label_->setText(fxm_tr("OBSTitles.NwithTheFramesIn")
                .arg(frame_export::wrappable_path(path),
                     frame_export::wrappable_path(QDir(QFileInfo(path).path()).filePath(frames_folder_name()))));
        } else {
            files_label_->setText(frame_export::wrappable_path(path));
        }
        export_->setEnabled(!busy_ && !path.isEmpty());
    }

    void browse_path()
    {
        const QString filter = clip_mode() ? QStringLiteral("MLT clip (*.mlt)")
                                           : fxm_tr("OBSTitles.KdenliveTitleKdenlivetitle");
        QString start = chosen_path();
        if (start.isEmpty())
            start = default_path();
        const QString chosen = QFileDialog::getSaveFileName(this, kTitle, start, filter);
        if (!chosen.isEmpty()) {
            path_edit_->setText(QDir::toNativeSeparators(chosen));
            confirmed_ = chosen_path();
        }
    }

    QString default_path() const
    {
        QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
        if (folder.isEmpty())
            folder = QDir::homePath();
        return QDir(folder).filePath(safe_file_stem(QString::fromStdString(title().name)) +
                                     QLatin1Char('.') + extension());
    }

    TitleFrameRenderer::KeepGoing keep_going()
    {
        return [this]() {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 8);
            if (previewing_ && abort_preview_)
                return false;
            return !closing_ && !cancel_;
        };
    }

    void render_preview()
    {
        if (busy_ || closing_)
            return;
        if (previewing_) {
            preview_again_ = true;
            return;
        }
        previewing_ = true;
        abort_preview_ = false;
        preview_->set_message(fxm_tr("OBSTitles.Rendering"));
        const QImage image = renderer_->render(frame_time(), keep_going());
        previewing_ = false;
        const bool aborted = abort_preview_;
        abort_preview_ = false;
        if (closing_ || aborted)
            return;
        if (preview_again_) {
            preview_again_ = false;
            preview_timer_.start(0);
        }
        if (image.isNull())
            preview_->set_message(renderer_->last_error());
        else
            preview_->set_image(frame_export::to_straight_alpha(image));
    }

    void set_busy(bool busy)
    {
        busy_ = busy;
        cancel_ = false;
        for (QWidget *widget : std::initializer_list<QWidget *>{clip_radio_, title_radio_, range_combo_, duration_,
                                                                 editable_text_, path_edit_, export_, scrub_})
            widget->setEnabled(!busy);
        close_->setText(busy ? fxm_tr("OBSTitles.Stop") : fxm_tr("OBSTitles.Close"));
        progress_->setVisible(busy);
        if (busy)
            status_->hide();
        else
            refresh_state();
    }

    void report(const QString &text, bool error)
    {
        status_->setStyleSheet(error ? fxm_themed(QStringLiteral("color: @error_text;")) : fxm_themed(QStringLiteral("color: @muted;")));
        status_->setText(text);
        status_->show();
    }

    bool step(int done, int total)
    {
        progress_->setRange(0, std::max(1, total));
        progress_->setValue(done);
        progress_->setFormat(QStringLiteral("%1 / %2").arg(done).arg(total));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 8);
        return !cancel_ && !closing_;
    }

    void run_export()
    {
        if (busy_)
            return;
        if (previewing_) {
            abort_preview_ = true;
            QTimer::singleShot(10, this, [this]() { run_export(); });
            return;
        }
        const QString path = chosen_path();
        if (path.isEmpty()) {
            browse_path();
            return;
        }
        if (QFileInfo::exists(path) && QFileInfo(path) != QFileInfo(confirmed_) &&
            QMessageBox::question(this, kTitle, fxm_tr("OBSTitles.AlreadyExistsReplaceIt")
                                                    .arg(QFileInfo(path).fileName()),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        if (!QDir().mkpath(QFileInfo(path).path())) {
            report(fxm_tr("OBSTitles.TheFolderCouldNotBeCreated2"), true);
            return;
        }
        save_settings();
        set_busy(true);
        QElapsedTimer clock;
        clock.start();
        QString error, done_text;
        const bool ok = clip_mode() ? export_clip(path, &error, &done_text)
                                    : export_title(path, &error, &done_text);
        const bool cancelled = cancel_;
        set_busy(false);
        if (closing_)
            return;
        if (cancelled) {
            report(fxm_tr("OBSTitles.ExportStopped"), false);
            return;
        }
        if (!ok) {
            report(error.isEmpty() ? fxm_tr("OBSTitles.TheExportFailed") : error, true);
            return;
        }
        report(done_text + QStringLiteral(" (%1 s)").arg(clock.elapsed() / 1000.0, 0, 'f', 1), false);
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).path()));
    }

    bool export_clip(const QString &path, QString *error, QString *done_text)
    {
        const std::vector<double> times = clip_times();
        const int count = static_cast<int>(times.size());
        int digits = 4;
        const QString pattern = frame_pattern(count, &digits);
        const QString root = QFileInfo(path).path();
        const QString folder_name = frames_folder_name();
        QDir folder(QDir(root).filePath(folder_name));
        if (!folder.mkpath(QStringLiteral("."))) {
            *error = QStringLiteral("The frames folder could not be created.");
            return false;
        }
        const QString stem = QFileInfo(path).completeBaseName();
        for (int i = 0; i < count; ++i) {
            const QImage image = renderer_->render(times[static_cast<std::size_t>(i)], keep_going());
            if (image.isNull()) {
                if (!cancel_)
                    *error = renderer_->last_error();
                return false;
            }
            const QString file = folder.filePath(QStringLiteral("%1_%2.png").arg(stem)
                .arg(i, digits, 10, QLatin1Char('0')));
            QImageWriter writer(file, "png");
            writer.setQuality(40);
            if (!writer.write(frame_export::to_straight_alpha(image))) {
                *error = QStringLiteral("Could not write %1: %2").arg(QDir::toNativeSeparators(file), writer.errorString());
                return false;
            }
            if (i == 0)
                preview_->set_image(frame_export::to_straight_alpha(image));
            if (!step(i + 1, count))
                return false;
        }
        MltClip clip;
        clip.clip_name = QString::fromStdString(title().name);
        clip.frames_folder = folder_name;
        clip.frame_pattern = pattern;
        clip.frame_count = count;
        clip.fps = fps();
        clip.size = QSize(renderer_->width(), renderer_->height());
        if (!save_text(path, mlt_clip_xml(clip, root), error))
            return false;
        *done_text = QStringLiteral("Exported %1 with %2 frames. Add it to the Kdenlive Project Bin.")
            .arg(QFileInfo(path).fileName()).arg(count);
        return true;
    }

    bool export_title(const QString &path, QString *error, QString *done_text)
    {
        const double time = frame_time();
        const auto &stack = renderer_->stack();
        std::map<std::string, const Layer *> layers;
        for (const auto &layer : title().layers)
            if (layer)
                layers[layer->id] = layer.get();

        /* Text descriptions computed exactly as the .mogrt export lays them out. */
        std::map<QString, QJsonObject> descriptions;
        if (editable_text_->isChecked()) {
            QStringList ignored;
            mogrt::Options options;
            options.template_name = QString::fromStdString(title().name);
            const QJsonObject described = mogrt::describe_title(title(), options, ignored);
            for (const QJsonValue &value : described.value(QStringLiteral("layers")).toArray()) {
                const QJsonObject item = value.toObject();
                if (item.contains(QStringLiteral("text")))
                    descriptions[item.value(QStringLiteral("id")).toString()] = item;
            }
        }

        std::vector<TitleItem> items;
        int editable = 0;
        for (std::size_t i = 0; i < stack.size(); ++i) {
            const QImage image = renderer_->render_layer(i, time, keep_going());
            if (image.isNull()) {
                if (!cancel_)
                    *error = renderer_->last_error();
                return false;
            }
            const QImage straight = frame_export::to_straight_alpha(image);
            const QRect bounds = frame_export::opaque_bounds(straight);
            if (!step(static_cast<int>(i + 1), static_cast<int>(stack.size())))
                return false;
            if (bounds.isEmpty())
                continue;
            const auto layer = layers.find(stack[i].id);
            const auto description = descriptions.find(QString::fromStdString(stack[i].id));
            if (layer != layers.end() && description != descriptions.end() &&
                text_layer_is_editable(*layer->second, time)) {
                TitleItem text = text_item(*layer->second, description->second, bounds, time);
                if (!text.content.trimmed().isEmpty()) {
                    items.push_back(std::move(text));
                    ++editable;
                    continue;
                }
            }
            TitleItem pixmap;
            pixmap.name = stack[i].name;
            pixmap.position = bounds.topLeft();
            pixmap.png = png_of(straight.copy(bounds));
            items.push_back(std::move(pixmap));
        }
        const int frames = std::max(1, static_cast<int>(std::lround(duration_->value() * fps())));
        if (!save_text(path, kdenlive_title_xml(items, QSize(renderer_->width(), renderer_->height()), frames), error))
            return false;
        *done_text = editable > 0
            ? fxm_tr("OBSTitles.ExportedItemsWithEditableText")
                  .arg(QFileInfo(path).fileName()).arg(items.size()).arg(editable)
            : fxm_tr("OBSTitles.ExportedWithItems").arg(QFileInfo(path).fileName()).arg(items.size());
        return true;
    }

    /* Kdenlive positions text by the top-left of its first line box. Place it
     * so the ink lands where the rendered layer's ink is. */
    TitleItem text_item(const Layer &layer, const QJsonObject &description, const QRect &ink, double time) const
    {
        const QJsonObject text = description.value(QStringLiteral("text")).toObject();
        const double local = std::clamp(time - layer.in_time, 0.0, std::max(0.0, layer.out_time - layer.in_time));
        const auto scale = layer.scale.evaluate(local);
        const double factor = std::max(0.01, (std::abs(scale.x) + std::abs(scale.y)) * 0.5);

        TitleItem item;
        item.text = true;
        item.name = QString::fromStdString(layer.name);
        QString content = text.value(QStringLiteral("wrapped")).toString();
        if (content.isEmpty())
            content = text.value(QStringLiteral("content")).toString();
        if (text.value(QStringLiteral("allCaps")).toBool())
            content = content.toUpper();
        item.content = content;
        const double size = text.value(QStringLiteral("size")).toDouble(48.0) * factor;
        item.font = QFont(text.value(QStringLiteral("family")).toString());
        item.font.setPixelSize(std::max(1, static_cast<int>(std::lround(size))));
        item.font.setWeight(static_cast<QFont::Weight>(weight_from_style(
            text.value(QStringLiteral("style")).toString(), text.value(QStringLiteral("bold")).toBool())));
        item.font.setItalic(text.value(QStringLiteral("italic")).toBool() ||
                            text.value(QStringLiteral("style")).toString().contains(QStringLiteral("Italic"), Qt::CaseInsensitive));
        item.color = json_color(text.value(QStringLiteral("color")), text.value(QStringLiteral("alpha")).toDouble(1.0));
        const int justify = text.value(QStringLiteral("justify")).toInt();
        item.alignment = justify == 1 ? int(Qt::AlignHCenter) : justify == 2 ? int(Qt::AlignRight) : int(Qt::AlignLeft);
        item.letter_spacing = text.value(QStringLiteral("tracking")).toDouble() / 1000.0 * size;

        QFont measure = item.font;
        measure.setLetterSpacing(QFont::AbsoluteSpacing, item.letter_spacing);
        const QFontMetricsF metrics(measure);
        const QStringList lines = content.split(QLatin1Char('\n'));
        const double leading = text.value(QStringLiteral("leading")).toDouble(metrics.lineSpacing() / factor) * factor;
        item.line_spacing = lines.size() > 1 ? leading - metrics.lineSpacing() : 0.0;

        double widest = 0.0, ink_left = 1e9;
        for (const QString &line : lines) {
            const double advance = metrics.horizontalAdvance(line);
            widest = std::max(widest, advance);
            const QRectF tight = metrics.tightBoundingRect(line);
            if (!tight.isEmpty())
                ink_left = std::min(ink_left, tight.left());
        }
        const QRectF first = metrics.tightBoundingRect(lines.value(0));
        const double first_ink_top = metrics.ascent() + (first.isEmpty() ? -metrics.ascent() : first.top());
        double x = ink.left() - (ink_left < 1e8 ? ink_left : 0.0);
        if (justify == 1)
            x = ink.center().x() - widest * 0.5;
        else if (justify == 2)
            x = ink.right() + 1 - widest;
        item.position = QPointF(x, ink.top() - first_ink_top);

        if (description.contains(QStringLiteral("stroke"))) {
            const QJsonObject stroke = description.value(QStringLiteral("stroke")).toObject();
            item.outline = stroke.value(QStringLiteral("width")).toDouble() * factor;
            item.outline_color = json_color(stroke.value(QStringLiteral("color")), 1.0);
        }
        if (description.contains(QStringLiteral("shadow"))) {
            const QJsonObject shadow = description.value(QStringLiteral("shadow")).toObject();
            const QColor color = json_color(shadow.value(QStringLiteral("color")),
                                            shadow.value(QStringLiteral("opacity")).toDouble(0.5));
            const double angle = shadow.value(QStringLiteral("angle")).toDouble(135.0) * (3.14159265358979323846 / 180.0);
            const double distance = shadow.value(QStringLiteral("distance")).toDouble(4.0) * factor;
            item.shadow = QStringLiteral("1;%1;%2;%3;%4")
                .arg(color.name(QColor::HexArgb))
                .arg(qRound(shadow.value(QStringLiteral("softness")).toDouble(3.0) * factor))
                .arg(qRound(std::cos(angle) * distance))
                .arg(qRound(std::sin(angle) * distance));
        }
        return item;
    }

    void load_settings()
    {
        QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("KdenliveExport"));
        if (settings.value(QStringLiteral("titleClip"), false).toBool())
            title_radio_->setChecked(true);
        editable_text_->setChecked(settings.value(QStringLiteral("editableText"), true).toBool());
        const QString folder = settings.value(QStringLiteral("folder")).toString();
        QString path = default_path();
        if (!folder.isEmpty() && QDir(folder).exists())
            path = QDir(folder).filePath(QFileInfo(path).fileName());
        path_edit_->setText(QDir::toNativeSeparators(path));
    }

    void save_settings() const
    {
        QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("KdenliveExport"));
        settings.setValue(QStringLiteral("titleClip"), !clip_mode());
        settings.setValue(QStringLiteral("editableText"), editable_text_->isChecked());
        settings.setValue(QStringLiteral("folder"), QFileInfo(chosen_path()).path());
    }

    std::unique_ptr<TitleFrameRenderer> renderer_;
    std::vector<double> times_;
    frame_export::ExportPreviewView *preview_ = nullptr;
    QSlider *scrub_ = nullptr;
    QLabel *scrub_label_ = nullptr;
    QRadioButton *clip_radio_ = nullptr;
    QRadioButton *title_radio_ = nullptr;
    QLabel *range_label_ = nullptr;
    QComboBox *range_combo_ = nullptr;
    QLabel *duration_label_ = nullptr;
    QDoubleSpinBox *duration_ = nullptr;
    QCheckBox *editable_text_ = nullptr;
    QLabel *summary_ = nullptr;
    QLineEdit *path_edit_ = nullptr;
    QLabel *files_label_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *close_ = nullptr;
    QPushButton *export_ = nullptr;
    QTimer preview_timer_;
    QString confirmed_;
    bool busy_ = false;
    bool cancel_ = false;
    bool closing_ = false;
    bool previewing_ = false;
    bool preview_again_ = false;
    bool abort_preview_ = false;
};

} // namespace

void run_export_dialog(QWidget *parent, const Title &title, double current_time)
{
    KdenliveExportDialog dialog(parent, title, current_time);
    dialog.exec();
}

} // namespace fxm::kdenlive
