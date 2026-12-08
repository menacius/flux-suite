#include "image-export-dialog.h"
#include "title-localization.h"

#include "export-preview-view.h"
#include "image-export-writers.h"
#include "timecode-spinbox.h"
#include "title-assets.h"
#include "title-frame-renderer.h"

#include <QApplication>
#include <QBuffer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHash>
#include <QImageReader>
#include <QImageWriter>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QDialogButtonBox>

#include <algorithm>
#include <cmath>
#include <deque>
#include <memory>
#include "fxm-theme-style.h"

namespace fxm::image_export {
namespace {

using frame_export::TitleFrameRenderer;
using image_writers::AnimationFormat;
using image_writers::LayeredFormat;

const QString kTitle = fxm_tr("OBSTitles.ExportImage2");

enum class Kind { Still, Animated, Layered };
enum class Compression { None, Level, Toggle };

struct FormatInfo {
    QString label;
    QString extension;
    Kind kind = Kind::Still;
    QByteArray qt_format;
    bool alpha = true;
    bool quality = false;
    bool lossless = false;
    Compression compression = Compression::None;
    AnimationFormat animation = AnimationFormat::Gif;
    LayeredFormat layered = LayeredFormat::Psd;
    QString note;
};

std::vector<FormatInfo> available_formats()
{
    const QList<QByteArray> writers = QImageWriter::supportedImageFormats();
    auto has = [&writers](const char *name) { return writers.contains(QByteArray(name)); };
    std::vector<FormatInfo> formats;
    auto still = [&](QString label, QString extension, QByteArray qt, bool alpha, bool quality,
                     Compression compression, QString note, bool lossless = false) {
        FormatInfo info;
        info.label = std::move(label);
        info.extension = std::move(extension);
        info.qt_format = std::move(qt);
        info.alpha = alpha;
        info.quality = quality;
        info.lossless = lossless;
        info.compression = compression;
        info.note = std::move(note);
        formats.push_back(info);
    };
    still(QStringLiteral("PNG"), QStringLiteral("png"), "png", true, false, Compression::Level,
          fxm_tr("OBSTitles.LosslessWithTransparencyTheUsualChoiceFor"));
    if (has("jpg") || has("jpeg"))
        still(QStringLiteral("JPEG"), QStringLiteral("jpg"), has("jpg") ? "jpg" : "jpeg", false, true,
              Compression::None, fxm_tr("OBSTitles.SmallLossyFilesWithoutTransparency"));
    if (has("webp"))
        still(QStringLiteral("WebP"), QStringLiteral("webp"), "webp", true, true, Compression::None,
              fxm_tr("OBSTitles.LossyOrLosslessWithTransparencySmallerThan"), true);
    if (has("avif"))
        still(QStringLiteral("AVIF"), QStringLiteral("avif"), "avif", true, true, Compression::None,
              fxm_tr("OBSTitles.ModernVerySmallLossyFilesWithTransparency"));
    if (has("jxl"))
        still(QStringLiteral("JPEG XL"), QStringLiteral("jxl"), "jxl", true, true, Compression::None,
              fxm_tr("OBSTitles.ModernLossyOrLosslessFilesWithTransparency"));
    if (has("heic") || has("heif"))
        still(QStringLiteral("HEIF"), QStringLiteral("heic"), has("heic") ? "heic" : "heif", true, true,
              Compression::None, fxm_tr("OBSTitles.LossyFilesUsedByPhonesAndApple"));
    if (has("tiff"))
        still(QStringLiteral("TIFF"), QStringLiteral("tif"), "tiff", true, false, Compression::Toggle,
              fxm_tr("OBSTitles.LosslessWithTransparencyForPrintAndArchiving"));
    if (has("tga"))
        still(QStringLiteral("TGA"), QStringLiteral("tga"), "tga", true, false, Compression::None,
              fxm_tr("OBSTitles.UncompressedWithTransparencyForOlderVideoTools"));
    if (has("bmp"))
        still(QStringLiteral("BMP"), QStringLiteral("bmp"), "bmp", false, false, Compression::None,
              fxm_tr("OBSTitles.UncompressedWithoutTransparency"));

    auto animated = [&](QString label, QString extension, AnimationFormat format, bool quality,
                        bool lossless, Compression compression, QString note) {
        FormatInfo info;
        info.label = std::move(label);
        info.extension = std::move(extension);
        info.kind = Kind::Animated;
        info.animation = format;
        info.quality = quality;
        info.lossless = lossless;
        info.compression = compression;
        info.note = std::move(note);
        formats.push_back(info);
    };
    animated(QStringLiteral("GIF (animated)"), QStringLiteral("gif"), AnimationFormat::Gif, false, false,
             Compression::None,
             QStringLiteral("Plays everywhere. Up to 256 colours and on/off transparency."));
    animated(QStringLiteral("PNG (animated, APNG)"), QStringLiteral("png"), AnimationFormat::Apng, false,
             false, Compression::Level,
             fxm_tr("OBSTitles.FullColourAndSmoothTransparencyPlaysIn"));
    if (image_writers::animated_webp_available())
        animated(fxm_tr("OBSTitles.WebPAnimated"), QStringLiteral("webp"), AnimationFormat::WebP, true,
                 true, Compression::None,
                 fxm_tr("OBSTitles.FullColourAndTransparencyInMuchSmaller"));

    auto layered = [&](QString label, QString extension, LayeredFormat format, QString note) {
        FormatInfo info;
        info.label = std::move(label);
        info.extension = std::move(extension);
        info.kind = Kind::Layered;
        info.layered = format;
        info.compression = Compression::Toggle;
        info.note = std::move(note);
        formats.push_back(info);
    };
    layered(fxm_tr("OBSTitles.PhotoshopPSDLayered"), QStringLiteral("psd"), LayeredFormat::Psd,
            QStringLiteral("Each top-level layer becomes a Photoshop layer. Opens in Photoshop, "
                           "GIMP, Krita, Affinity and Photopea."));
    layered(QStringLiteral("GIMP (XCF, layered)"), QStringLiteral("xcf"), LayeredFormat::Xcf,
            fxm_tr("OBSTitles.EachTopLevelLayerBecomesAGIMP"));
    layered(fxm_tr("OBSTitles.OpenRasterORALayered"), QStringLiteral("ora"), LayeredFormat::OpenRaster,
            fxm_tr("OBSTitles.OpenLayeredFormatForKritaGIMPAnd"));
    return formats;
}

QString human_size(double bytes)
{
    if (bytes < 1024.0)
        return QStringLiteral("%1 B").arg(qRound(bytes));
    if (bytes < 1024.0 * 1024.0)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', bytes < 10240.0 ? 1 : 0);
    if (bytes < 1024.0 * 1024.0 * 1024.0)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QString safe_file_stem(QString name)
{
    static const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    for (QChar &ch : name)
        if (forbidden.contains(ch) || ch.unicode() < 32)
            ch = QLatin1Char('_');
    name = name.trimmed();
    while (name.endsWith(QLatin1Char('.')))
        name.chop(1);
    return name.isEmpty() ? fxm_tr("OBSTitles.DockName") : name.left(120);
}

/* A section heading in the settings column. */
QLabel *section_label(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text.toUpper(), parent);
    QFont font = label->font();
    font.setPointSizeF(std::max(7.0, font.pointSizeF() - 1.0));
    font.setWeight(QFont::DemiBold);
    font.setLetterSpacing(QFont::PercentageSpacing, 108);
    label->setFont(font);
    label->setStyleSheet(fxm_themed(QStringLiteral("color: @muted; padding-top: 10px;")));
    return label;
}

QLabel *hint_label(QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setWordWrap(true);
    label->setStyleSheet(fxm_themed(QStringLiteral("color: @muted;")));
    return label;
}

class ImageExportDialog final : public QDialog {
public:
    ImageExportDialog(QWidget *parent, const Title &title, double current_time)
        : QDialog(parent), renderer_(std::make_unique<TitleFrameRenderer>(title)),
          formats_(available_formats()), current_time_(current_time)
    {
        fxm_apply_brand_icon(this);
        setWindowTitle(kTitle);
        setMinimumSize(980, 620);
        resize(1180, 720);
        build_ui();
        load_settings();
        refresh_state();
        preview_timer_.setSingleShot(true);
        preview_timer_.setInterval(140);
        connect(&preview_timer_, &QTimer::timeout, this, [this]() { render_preview(); });
        schedule_preview(0);
    }

    ~ImageExportDialog() override { closing_ = true; }

protected:
    void reject() override
    {
        if (busy_) {
            cancel_requested_ = true;
            return;
        }
        closing_ = true;
        QDialog::reject();
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (busy_) {
            cancel_requested_ = true;
            event->ignore();
            return;
        }
        closing_ = true;
        QDialog::closeEvent(event);
    }

private:
    /* ── Layout ─────────────────────────────────────────────────────────── */

    void build_ui()
    {
        auto *root = new QHBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);

        /* Preview column: the frame, a scrubber and what the file will be. */
        auto *preview_column = new QWidget(this);
        auto *preview_layout = new QVBoxLayout(preview_column);
        preview_layout->setContentsMargins(14, 14, 10, 12);
        preview_layout->setSpacing(8);
        preview_ = new frame_export::ExportPreviewView(preview_column);
        preview_layout->addWidget(preview_, 1);

        auto *scrub_row = new QHBoxLayout;
        scrub_row->setSpacing(8);
        scrub_slider_ = new QSlider(Qt::Horizontal, preview_column);
        scrub_slider_->setToolTip(fxm_tr("OBSTitles.FrameShownInThePreviewTooltip"));
        scrub_label_ = new QLabel(preview_column);
        scrub_label_->setProperty("fxmRole", QStringLiteral("timecode"));
        scrub_label_->setMinimumWidth(170);
        scrub_label_->setAlignment(Qt::AlignCenter);
        scrub_row->addWidget(scrub_slider_, 1);
        scrub_row->addWidget(scrub_label_);
        preview_layout->addLayout(scrub_row);

        auto *preview_footer = new QHBoxLayout;
        encoded_preview_ = new QCheckBox(fxm_tr("OBSTitles.ShowEncodedResult"), preview_column);
        encoded_preview_->setToolTip(QStringLiteral(
            "Preview the frame after compression, so quality and colour settings can be judged "
            "before exporting."));
        estimate_label_ = new QLabel(preview_column);
        estimate_label_->setStyleSheet(fxm_themed(QStringLiteral("color: @muted;")));
        estimate_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        preview_footer->addWidget(encoded_preview_);
        preview_footer->addStretch(1);
        preview_footer->addWidget(estimate_label_);
        preview_layout->addLayout(preview_footer);
        root->addWidget(preview_column, 1);

        auto *divider = new QFrame(this);
        divider->setFixedWidth(1);
        divider->setStyleSheet(fxm_themed(QStringLiteral("background: @border;")));
        root->addWidget(divider);

        /* Settings column. */
        auto *settings_column = new QWidget(this);
        settings_column->setFixedWidth(392);
        auto *settings_layout = new QVBoxLayout(settings_column);
        settings_layout->setContentsMargins(0, 0, 0, 0);
        settings_layout->setSpacing(0);
        auto *scroll = new QScrollArea(settings_column);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *panel = new QWidget(scroll);
        auto *panel_layout = new QVBoxLayout(panel);
        panel_layout->setContentsMargins(16, 8, 16, 12);
        panel_layout->setSpacing(6);
        scroll->setWidget(panel);
        settings_layout->addWidget(scroll, 1);

        build_what_section(panel, panel_layout);
        build_format_section(panel, panel_layout);
        build_image_section(panel, panel_layout);
        build_output_section(panel, panel_layout);
        panel_layout->addStretch(1);

        /* Footer: progress and the two actions. */
        auto *footer = new QWidget(settings_column);
        footer->setProperty("fxmBar", QStringLiteral("bottom"));
        auto *footer_layout = new QVBoxLayout(footer);
        footer_layout->setContentsMargins(16, 10, 16, 12);
        footer_layout->setSpacing(8);
        progress_ = new QProgressBar(footer);
        progress_->setTextVisible(true);
        progress_->hide();
        status_ = hint_label(footer);
        status_->hide();
        footer_layout->addWidget(progress_);
        footer_layout->addWidget(status_);
        auto *buttons = new QDialogButtonBox(footer);
        export_button_ = buttons->addButton(fxm_tr("OBSTitles.Export"), QDialogButtonBox::AcceptRole);
        export_button_->setIcon(fxm_icon("export.svg"));
        export_button_->setDefault(true);
        export_button_->setMinimumWidth(110);
        close_button_ = buttons->addButton(fxm_tr("OBSTitles.Close"), QDialogButtonBox::RejectRole);
        footer_layout->addWidget(buttons);
        settings_layout->addWidget(footer);
        root->addWidget(settings_column);

        connect(close_button_, &QPushButton::clicked, this, [this]() { reject(); });
        connect(export_button_, &QPushButton::clicked, this, [this]() { run_export(); });
        connect(scrub_slider_, &QSlider::valueChanged, this, [this](int) {
            update_scrub_label();
            if (!syncing_) {
                if (frame_mode() && frame_time_) {
                    syncing_ = true;
                    frame_time_->setValue(scrub_time());
                    syncing_ = false;
                }
                schedule_preview(30);
            }
        });
        connect(encoded_preview_, &QCheckBox::toggled, this, [this]() { schedule_preview(0); });
    }

    void build_what_section(QWidget *panel, QVBoxLayout *layout)
    {
        layout->addWidget(section_label(fxm_tr("OBSTitles.Export"), panel));
        auto *segment = new QHBoxLayout;
        segment->setSpacing(0);
        frame_button_ = new QPushButton(fxm_tr("OBSTitles.CurrentFrame"), panel);
        animation_button_ = new QPushButton(fxm_tr("OBSTitles.Animation"), panel);
        for (QPushButton *button : {frame_button_, animation_button_}) {
            button->setCheckable(true);
            button->setMinimumHeight(28);
            segment->addWidget(button, 1);
        }
        frame_button_->setStyleSheet(QStringLiteral(
            "QPushButton { border-top-right-radius: 0; border-bottom-right-radius: 0; }"));
        animation_button_->setStyleSheet(QStringLiteral(
            "QPushButton { border-top-left-radius: 0; border-bottom-left-radius: 0; border-left: none; }"));
        auto *group = new QButtonGroup(panel);
        group->setExclusive(true);
        group->addButton(frame_button_);
        group->addButton(animation_button_);
        frame_button_->setChecked(true);
        layout->addLayout(segment);

        auto *form = new QFormLayout;
        form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(6);
        frame_time_ = new TimecodeSpinBox(panel);
        frame_time_->setRange(0.0, std::max(0.0, title().duration));
        frame_time_->setValue(std::clamp(current_time_, 0.0, std::max(0.0, title().duration)));
        frame_time_label_ = new QLabel(fxm_tr("OBSTitles.Frame"), panel);
        form->addRow(frame_time_label_, frame_time_);

        range_combo_ = new QComboBox(panel);
        range_combo_->addItem(fxm_tr("OBSTitles.WholeTitle"), 0);
        if (title().loop_end > title().loop_start + 1e-6)
            range_combo_->addItem(fxm_tr("OBSTitles.LoopRegion"), 1);
        range_combo_->addItem(fxm_tr("OBSTitles.CustomRange"), 2);
        range_label_ = new QLabel(fxm_tr("OBSTitles.Range"), panel);
        form->addRow(range_label_, range_combo_);

        auto *range_row = new QHBoxLayout;
        range_start_ = new TimecodeSpinBox(panel);
        range_end_ = new TimecodeSpinBox(panel);
        for (TimecodeSpinBox *box : {range_start_, range_end_})
            box->setRange(0.0, std::max(0.0, title().duration));
        range_start_->setValue(0.0);
        range_end_->setValue(std::max(0.0, title().duration));
        range_arrow_ = new QLabel(QStringLiteral("→"), panel);
        range_row->addWidget(range_start_, 1);
        range_row->addWidget(range_arrow_);
        range_row->addWidget(range_end_, 1);
        range_times_label_ = new QLabel(fxm_tr("OBSTitles.FromTo"), panel);
        form->addRow(range_times_label_, range_row);

        fps_combo_ = new QComboBox(panel);
        const double project_fps = renderer_->frame_rate();
        fps_combo_->addItem(fxm_tr("OBSTitles.ProjectFps").arg(project_fps, 0, 'g', 5), project_fps);
        for (double fps : {60.0, 50.0, 30.0, 25.0, 24.0, 15.0, 12.0, 10.0})
            if (std::abs(fps - project_fps) > 0.01 && fps < project_fps + 0.01)
                fps_combo_->addItem(fxm_tr("OBSTitles.Fps").arg(fps, 0, 'g', 4), fps);
        fps_label_ = new QLabel(fxm_tr("OBSTitles.FrameRate"), panel);
        form->addRow(fps_label_, fps_combo_);
        layout->addLayout(form);
        range_summary_ = hint_label(panel);
        layout->addWidget(range_summary_);

        connect(frame_button_, &QPushButton::toggled, this, [this]() { mode_changed(); });
        connect(frame_time_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
            if (syncing_)
                return;
            sync_scrubber_to_range();
            schedule_preview(30);
        });
        connect(range_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
            apply_range_preset();
            refresh_state();
            sync_scrubber_to_range();
            schedule_preview(0);
        });
        for (TimecodeSpinBox *box : {range_start_, range_end_})
            connect(box, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) {
                refresh_state();
                sync_scrubber_to_range();
            });
        connect(fps_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
            refresh_state();
            sync_scrubber_to_range();
        });
    }

    void build_format_section(QWidget *panel, QVBoxLayout *layout)
    {
        layout->addWidget(section_label(fxm_tr("OBSTitles.Format"), panel));
        format_combo_ = new QComboBox(panel);
        format_combo_->setMaxVisibleItems(24);
        auto *model = qobject_cast<QStandardItemModel *>(format_combo_->model());
        Kind section = Kind::Still;
        bool first = true;
        for (std::size_t i = 0; i < formats_.size(); ++i) {
            const FormatInfo &info = formats_[i];
            if (first || info.kind != section) {
                section = info.kind;
                first = false;
                const QString heading = section == Kind::Still ? fxm_tr("OBSTitles.StillImages")
                    : section == Kind::Animated ? fxm_tr("OBSTitles.AnimatedImages")
                                                : fxm_tr("OBSTitles.LayeredDocuments");
                format_combo_->addItem(heading, -1);
                if (model) {
                    QStandardItem *item = model->item(format_combo_->count() - 1);
                    item->setFlags(Qt::NoItemFlags);
                    QFont font = item->font();
                    font.setWeight(QFont::DemiBold);
                    item->setFont(font);
                }
            }
            format_combo_->addItem(QStringLiteral("    ") + info.label, static_cast<int>(i));
        }
        layout->addWidget(format_combo_);
        format_note_ = hint_label(panel);
        layout->addWidget(format_note_);

        auto *form = new QFormLayout;
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(6);

        auto *quality_row = new QHBoxLayout;
        quality_slider_ = new QSlider(Qt::Horizontal, panel);
        quality_slider_->setRange(1, 100);
        quality_slider_->setValue(90);
        quality_spin_ = new QSpinBox(panel);
        quality_spin_->setRange(1, 100);
        quality_spin_->setValue(90);
        quality_row->addWidget(quality_slider_, 1);
        quality_row->addWidget(quality_spin_);
        quality_label_ = new QLabel(fxm_tr("OBSTitles.Quality"), panel);
        form->addRow(quality_label_, quality_row);
        lossless_ = new QCheckBox(fxm_tr("OBSTitles.Lossless"), panel);
        form->addRow(QString(), lossless_);
        progressive_ = new QCheckBox(fxm_tr("OBSTitles.ProgressiveLoadsGraduallyOnTheWeb"), panel);
        form->addRow(QString(), progressive_);

        auto *level_row = new QHBoxLayout;
        level_slider_ = new QSlider(Qt::Horizontal, panel);
        level_slider_->setRange(0, 9);
        level_slider_->setValue(6);
        level_value_ = new QLabel(panel);
        level_value_->setMinimumWidth(24);
        level_row->addWidget(level_slider_, 1);
        level_row->addWidget(level_value_);
        level_label_ = new QLabel(fxm_tr("OBSTitles.Compression"), panel);
        level_slider_->setToolTip(QStringLiteral(
            "Higher levels make smaller files and take longer. The image is identical at every level."));
        form->addRow(level_label_, level_row);
        compress_ = new QCheckBox(fxm_tr("OBSTitles.CompressLossless"), panel);
        compress_->setChecked(true);
        form->addRow(QString(), compress_);

        gif_colors_ = new QSpinBox(panel);
        gif_colors_->setRange(2, 256);
        gif_colors_->setValue(256);
        gif_colors_label_ = new QLabel(fxm_tr("OBSTitles.Colours"), panel);
        form->addRow(gif_colors_label_, gif_colors_);
        gif_dither_ = new QCheckBox(fxm_tr("OBSTitles.DitheringSmootherGradients"), panel);
        gif_dither_->setChecked(true);
        form->addRow(QString(), gif_dither_);

        auto *loop_row = new QHBoxLayout;
        loop_forever_ = new QCheckBox(fxm_tr("OBSTitles.Forever"), panel);
        loop_forever_->setChecked(true);
        loop_count_ = new QSpinBox(panel);
        loop_count_->setRange(1, 999);
        loop_count_->setValue(1);
        loop_count_->setSuffix(QStringLiteral(" ×"));
        loop_row->addWidget(loop_forever_);
        loop_row->addWidget(loop_count_);
        loop_row->addStretch(1);
        loop_label_ = new QLabel(fxm_tr("OBSTitles.Repeat"), panel);
        form->addRow(loop_label_, loop_row);

        layers_combo_ = new QComboBox(panel);
        layers_combo_->addItem(fxm_tr("OBSTitles.OneLayerPerTopLevelLayer"), 0);
        layers_combo_->addItem(fxm_tr("OBSTitles.SingleMergedLayer"), 1);
        layers_label_ = new QLabel(fxm_tr("OBSTitles.Layers"), panel);
        form->addRow(layers_label_, layers_combo_);
        frames_combo_ = new QComboBox(panel);
        frames_combo_->addItem(fxm_tr("OBSTitles.EveryFrameAsALayerOneFile"), 0);
        frames_combo_->addItem(fxm_tr("OBSTitles.OneLayeredFilePerFrame"), 1);
        frames_label_ = new QLabel(fxm_tr("OBSTitles.Frames"), panel);
        form->addRow(frames_label_, frames_combo_);
        layout->addLayout(form);
        layer_note_ = hint_label(panel);
        layout->addWidget(layer_note_);

        connect(format_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
            format_changed();
        });
        connect(quality_slider_, &QSlider::valueChanged, quality_spin_, &QSpinBox::setValue);
        connect(quality_spin_, qOverload<int>(&QSpinBox::valueChanged), quality_slider_, &QSlider::setValue);
        connect(quality_spin_, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { schedule_preview(); });
        connect(level_slider_, &QSlider::valueChanged, this, [this](int value) {
            level_value_->setText(QString::number(value));
            schedule_preview();
        });
        for (QCheckBox *box : {lossless_, progressive_, compress_, gif_dither_, loop_forever_})
            connect(box, &QCheckBox::toggled, this, [this]() {
                refresh_state();
                schedule_preview();
            });
        connect(gif_colors_, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { schedule_preview(); });
        for (QComboBox *combo : {layers_combo_, frames_combo_})
            connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
                refresh_state();
                schedule_preview();
            });
    }

    void build_image_section(QWidget *panel, QVBoxLayout *layout)
    {
        layout->addWidget(section_label(fxm_tr("OBSTitles.Image"), panel));
        auto *form = new QFormLayout;
        form->setHorizontalSpacing(12);
        form->setVerticalSpacing(6);
        auto *size_row = new QHBoxLayout;
        scale_ = new QSpinBox(panel);
        scale_->setRange(5, 400);
        scale_->setValue(100);
        scale_->setSuffix(QStringLiteral(" %"));
        scale_->setToolTip(fxm_tr("OBSTitles.OutputSizeRelativeToTheTitleCanvasTooltip"));
        size_label_ = new QLabel(panel);
        size_label_->setStyleSheet(fxm_themed(QStringLiteral("color: @muted;")));
        scale_->setMinimumWidth(110);
        size_row->setSpacing(12);
        size_row->addWidget(scale_);
        size_row->addWidget(size_label_, 1);
        form->addRow(fxm_tr("OBSTitles.Size"), size_row);

        transparent_ = new QCheckBox(fxm_tr("OBSTitles.TransparentBackground"), panel);
        transparent_->setChecked(true);
        form->addRow(QString(), transparent_);
        auto *background_row = new QHBoxLayout;
        background_button_ = new QToolButton(panel);
        background_button_->setFixedSize(42, 22);
        background_button_->setToolTip(fxm_tr("OBSTitles.ChooseTheBackgroundColourTooltip"));
        background_hex_ = new QLabel(panel);
        background_hex_->setStyleSheet(fxm_themed(QStringLiteral("color: @muted;")));
        background_row->setSpacing(10);
        background_row->addWidget(background_button_);
        background_row->addWidget(background_hex_, 1);
        background_label_ = new QLabel(fxm_tr("OBSTitles.Background"), panel);
        form->addRow(background_label_, background_row);

        dpi_ = new QSpinBox(panel);
        dpi_->setRange(36, 1200);
        dpi_->setValue(72);
        dpi_->setSuffix(QStringLiteral(" dpi"));
        dpi_->setToolTip(fxm_tr("OBSTitles.PrintResolutionWrittenIntoTheFilePixelsTooltip"));
        form->addRow(fxm_tr("OBSTitles.Resolution"), dpi_);
        layout->addLayout(form);

        connect(scale_, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) {
            refresh_state();
            schedule_preview();
        });
        connect(transparent_, &QCheckBox::toggled, this, [this]() {
            refresh_state();
            schedule_preview(0);
        });
        connect(background_button_, &QToolButton::clicked, this, [this]() {
            const QColor chosen = QColorDialog::getColor(background_, this, QStringLiteral("Background"));
            if (chosen.isValid()) {
                background_ = chosen;
                refresh_state();
                schedule_preview(0);
            }
        });
    }

    void build_output_section(QWidget *panel, QVBoxLayout *layout)
    {
        layout->addWidget(section_label(fxm_tr("OBSTitles.SaveTo"), panel));
        auto *path_row = new QHBoxLayout;
        path_edit_ = new QLineEdit(panel);
        auto *browse = new QToolButton(panel);
        browse->setText(QStringLiteral("…"));
        browse->setToolTip(fxm_tr("OBSTitles.ChooseTheFileNameAndFolderTooltip"));
        path_row->addWidget(path_edit_, 1);
        path_row->addWidget(browse);
        layout->addLayout(path_row);
        subfolder_ = new QCheckBox(fxm_tr("OBSTitles.PutTheFramesInANewFolder"), panel);
        subfolder_->setChecked(true);
        layout->addWidget(subfolder_);
        files_label_ = hint_label(panel);
        layout->addWidget(files_label_);
        open_folder_ = new QCheckBox(fxm_tr("OBSTitles.ShowInFolderWhenDone"), panel);
        open_folder_->setChecked(true);
        layout->addWidget(open_folder_);

        connect(browse, &QToolButton::clicked, this, [this]() { browse_path(); });
        connect(path_edit_, &QLineEdit::textChanged, this, [this]() { refresh_state(); });
        connect(subfolder_, &QCheckBox::toggled, this, [this]() { refresh_state(); });
    }

    /* ── State ──────────────────────────────────────────────────────────── */

    const Title &title() const { return renderer_->title(); }
    bool frame_mode() const { return frame_button_->isChecked(); }

    const FormatInfo &format() const
    {
        const int index = format_combo_->currentData().toInt();
        return formats_[static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(formats_.size()) - 1))];
    }

    bool sequence() const { return !frame_mode() && format().kind == Kind::Still; }
    bool layered_per_frame() const
    {
        return format().kind == Kind::Layered && !frame_mode() && frames_combo_->currentData().toInt() == 1;
    }
    bool frames_as_layers() const
    {
        return format().kind == Kind::Layered && !frame_mode() && frames_combo_->currentData().toInt() == 0;
    }
    bool many_files() const { return sequence() || layered_per_frame(); }

    bool alpha_available() const { return format().alpha; }
    bool transparent_output() const { return alpha_available() && transparent_->isChecked(); }

    double output_fps() const
    {
        const double fps = fps_combo_->currentData().toDouble();
        return fps > 0.0 ? fps : renderer_->frame_rate();
    }

    QSize output_size() const
    {
        const double scale = scale_->value() / 100.0;
        return QSize(std::max(1, static_cast<int>(std::lround(renderer_->width() * scale))),
                     std::max(1, static_cast<int>(std::lround(renderer_->height() * scale))));
    }

    std::vector<double> export_times() const
    {
        if (frame_mode())
            return {frame_time_->value()};
        return frame_export::sample_times(range_start_->value(), range_end_->value(), output_fps());
    }

    void apply_range_preset()
    {
        const int preset = range_combo_->currentData().toInt();
        const double duration = std::max(0.0, title().duration);
        syncing_ = true;
        if (preset == 0) {
            range_start_->setValue(0.0);
            range_end_->setValue(duration);
        } else if (preset == 1) {
            range_start_->setValue(std::clamp(title().loop_start, 0.0, duration));
            range_end_->setValue(std::clamp(title().loop_end, 0.0, duration));
        }
        syncing_ = false;
    }

    void mode_changed()
    {
        auto *model = qobject_cast<QStandardItemModel *>(format_combo_->model());
        if (model) {
            for (int row = 0; row < format_combo_->count(); ++row) {
                const int index = format_combo_->itemData(row).toInt();
                if (index < 0)
                    continue;
                const bool usable = !(frame_mode() &&
                                      formats_[static_cast<std::size_t>(index)].kind == Kind::Animated);
                model->item(row)->setEnabled(usable);
            }
        }
        if (frame_mode() && format().kind == Kind::Animated)
            select_format_extension(QStringLiteral("png"), Kind::Still);
        else if (!frame_mode() && format().kind == Kind::Still && !mode_switched_once_)
            select_format_extension(QStringLiteral("gif"), Kind::Animated);
        if (!frame_mode())
            mode_switched_once_ = true;
        refresh_state();
        sync_scrubber_to_range();
        schedule_preview(0);
    }

    void select_format_extension(const QString &extension, Kind kind)
    {
        for (int row = 0; row < format_combo_->count(); ++row) {
            const int index = format_combo_->itemData(row).toInt();
            if (index >= 0 && formats_[static_cast<std::size_t>(index)].extension == extension &&
                formats_[static_cast<std::size_t>(index)].kind == kind) {
                format_combo_->setCurrentIndex(row);
                return;
            }
        }
    }

    void format_changed()
    {
        /* Keep the chosen name and folder; only the extension follows. */
        const QString path = path_edit_->text().trimmed();
        if (!path.isEmpty()) {
            QFileInfo info(path);
            path_edit_->setText(QDir::toNativeSeparators(
                QDir(info.path()).filePath(info.completeBaseName() + QLatin1Char('.') + format().extension)));
        }
        refresh_state();
        schedule_preview(0);
    }

    void refresh_state()
    {
        const FormatInfo &info = format();
        const bool animation = !frame_mode();
        frame_time_label_->setVisible(!animation);
        frame_time_->setVisible(!animation);
        for (QWidget *widget : std::initializer_list<QWidget *>{range_label_, range_combo_, range_times_label_, range_arrow_,
                                                                 range_start_, range_end_, fps_label_, fps_combo_,
                                                                 range_summary_})
            widget->setVisible(animation);
        range_start_->setEnabled(range_combo_->currentData().toInt() == 2);
        range_end_->setEnabled(range_combo_->currentData().toInt() == 2);
        if (range_combo_->currentData().toInt() == 2 && range_end_->value() < range_start_->value())
            range_end_->setValue(range_start_->value());

        const std::size_t frames = export_times().size();
        if (animation) {
            range_summary_->setText(fxm_tr("OBSTitles.FramesSAt3Fps")
                .arg(frames)
                .arg(static_cast<double>(frames) / output_fps(), 0, 'f', 2)
                .arg(output_fps(), 0, 'g', 5));
        }

        QString note = info.note;
        if (info.kind == Kind::Still && animation)
            note = fxm_tr("OBSTitles.ExportsANumberedImageForEveryFrame").arg(info.label) + note;
        if (info.kind == Kind::Animated && info.animation == AnimationFormat::Gif && output_fps() > 50.0)
            note += QStringLiteral("\nMany players slow down GIF frames shorter than 20 ms; "
                                   "a frame rate of 50 fps or lower plays at the right speed.");
        format_note_->setText(note);

        const bool lossless_on = info.lossless && lossless_->isChecked();
        quality_label_->setVisible(info.quality);
        quality_slider_->setVisible(info.quality);
        quality_spin_->setVisible(info.quality);
        quality_slider_->setEnabled(!lossless_on);
        quality_spin_->setEnabled(!lossless_on);
        lossless_->setVisible(info.lossless);
        progressive_->setVisible(info.qt_format == "jpg" || info.qt_format == "jpeg");
        level_label_->setVisible(info.compression == Compression::Level);
        level_slider_->setVisible(info.compression == Compression::Level);
        level_value_->setVisible(info.compression == Compression::Level);
        level_value_->setText(QString::number(level_slider_->value()));
        compress_->setVisible(info.compression == Compression::Toggle);
        const bool gif = info.kind == Kind::Animated && info.animation == AnimationFormat::Gif;
        gif_colors_label_->setVisible(gif);
        gif_colors_->setVisible(gif);
        gif_dither_->setVisible(gif);
        const bool animated = info.kind == Kind::Animated;
        loop_label_->setVisible(animated);
        loop_forever_->setVisible(animated);
        loop_count_->setVisible(animated);
        loop_count_->setEnabled(!loop_forever_->isChecked());
        const bool layered = info.kind == Kind::Layered;
        layers_label_->setVisible(layered && !frames_as_layers());
        layers_combo_->setVisible(layered && !frames_as_layers());
        frames_label_->setVisible(layered && animation);
        frames_combo_->setVisible(layered && animation);
        if (layered) {
            if (frames_as_layers())
                layer_note_->setText(QStringLiteral(
                    "Each frame becomes one layer named with its duration, the convention GIMP uses "
                    "to play layers as an animation."));
            else if (layers_combo_->currentData().toInt() == 0)
                layer_note_->setText(QStringLiteral("%1 %2: %3.")
                    .arg(renderer_->stack().size())
                    .arg(renderer_->stack().size() == 1 ? QStringLiteral("layer") : QStringLiteral("layers"))
                    .arg(stack_names()));
            else
                layer_note_->setText(fxm_tr("OBSTitles.TheWholeFrameAsOneLayer"));
        }
        layer_note_->setVisible(layered);

        transparent_->setEnabled(info.alpha);
        if (!info.alpha)
            transparent_->setToolTip(fxm_tr("OBSTitles.CannotStoreTransparencyTooltip").arg(info.label));
        else if (gif)
            transparent_->setToolTip(fxm_tr("OBSTitles.GIFPixelsAreEitherFullyTransparentOrTooltip"));
        else
            transparent_->setToolTip(QString());
        const bool background_used = !transparent_output() || gif;
        background_label_->setVisible(background_used);
        background_button_->setVisible(background_used);
        background_hex_->setVisible(background_used);
        background_label_->setText(gif && transparent_output() ? fxm_tr("OBSTitles.EdgeMatte")
                                                               : QStringLiteral("Background"));
        background_button_->setStyleSheet(fxm_themed(QStringLiteral(
            "QToolButton { background: %1; border: 1px solid @border_strong; border-radius: 4px; }"))
            .arg(background_.name()));
        background_hex_->setText(gif && transparent_output()
            ? fxm_tr("OBSTitles.SoftEdgesAreBlendedOntoThisColour")
            : background_.name().toUpper());

        const QSize size = output_size();
        size_label_->setText(fxm_tr("OBSTitles.Px").arg(size.width()).arg(size.height()));

        subfolder_->setVisible(many_files());
        update_files_label();
        encoded_preview_->setEnabled(info.kind != Kind::Layered &&
                                     !(info.kind == Kind::Still && info.qt_format == "png") &&
                                     info.qt_format != "bmp" && info.qt_format != "tga" &&
                                     info.qt_format != "tiff");
        export_button_->setEnabled(!busy_ && !path_edit_->text().trimmed().isEmpty());
    }

    QString stack_names() const
    {
        QStringList names;
        for (const auto &layer : renderer_->stack())
            names << layer.name;
        if (names.size() > 6)
            return names.mid(names.size() - 6).join(QStringLiteral(", ")) + QStringLiteral(", …");
        return names.join(QStringLiteral(", "));
    }

    /* ── Output paths ───────────────────────────────────────────────────── */

    QString chosen_path() const
    {
        QString path = QDir::fromNativeSeparators(path_edit_->text().trimmed());
        if (path.isEmpty())
            return path;
        QFileInfo info(path);
        if (info.suffix().compare(format().extension, Qt::CaseInsensitive) != 0)
            path = QDir(info.path()).filePath(info.completeBaseName() + QLatin1Char('.') + format().extension);
        return path;
    }

    int sequence_digits(std::size_t frames) const
    {
        return std::max(4, static_cast<int>(QString::number(static_cast<qulonglong>(frames)).size()));
    }

    QString sequence_folder() const
    {
        const QFileInfo info(chosen_path());
        return subfolder_->isChecked() ? QDir(info.path()).filePath(info.completeBaseName()) : info.path();
    }

    QString sequence_file(std::size_t index, std::size_t frames) const
    {
        const QFileInfo info(chosen_path());
        return QDir(sequence_folder()).filePath(QStringLiteral("%1_%2.%3")
            .arg(info.completeBaseName())
            .arg(static_cast<qulonglong>(index + 1), sequence_digits(frames), 10, QLatin1Char('0'))
            .arg(format().extension));
    }

    void update_files_label()
    {
        const QString path = chosen_path();
        if (path.isEmpty()) {
            files_label_->setText(fxm_tr("OBSTitles.ChooseWhereToSaveTheExport"));
            return;
        }
        if (many_files()) {
            const std::size_t frames = export_times().size();
            files_label_->setText(fxm_tr("OBSTitles.Files3Nin4")
                .arg(frames)
                .arg(QFileInfo(sequence_file(0, frames)).fileName(),
                     QFileInfo(sequence_file(frames - 1, frames)).fileName(),
                     frame_export::wrappable_path(sequence_folder())));
        } else {
            files_label_->setText(frame_export::wrappable_path(path));
        }
    }

    void browse_path()
    {
        const FormatInfo &info = format();
        const QString filter = QStringLiteral("%1 (*.%2)").arg(info.label, info.extension);
        QString start = chosen_path();
        if (start.isEmpty())
            start = default_path();
        QFileDialog::Options options;
        if (many_files())
            options |= QFileDialog::DontConfirmOverwrite;
        const QString chosen = QFileDialog::getSaveFileName(this, kTitle, start, filter, nullptr, options);
        if (!chosen.isEmpty()) {
            path_edit_->setText(QDir::toNativeSeparators(chosen));
            /* The save dialog already asked about replacing this file. */
            confirmed_path_ = many_files() ? QString() : chosen_path();
        }
    }

    QString default_path() const
    {
        QString folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        if (folder.isEmpty())
            folder = QDir::homePath();
        return QDir(folder).filePath(safe_file_stem(QString::fromStdString(title().name)) +
                                     QLatin1Char('.') + format().extension);
    }

    /* ── Scrubber ───────────────────────────────────────────────────────── */

    void sync_scrubber_to_range()
    {
        const std::vector<double> times = export_times();
        syncing_ = true;
        if (frame_mode()) {
            /* The scrubber covers the whole title and follows the frame field. */
            const auto all = frame_export::sample_times(0.0, std::max(title().duration, 1.0 / renderer_->frame_rate()),
                                                        renderer_->frame_rate());
            scrub_times_ = all;
            scrub_slider_->setRange(0, static_cast<int>(all.size()) - 1);
            const double t = frame_time_->value();
            const auto it = std::lower_bound(all.begin(), all.end(), t - 1e-6);
            scrub_slider_->setValue(static_cast<int>(std::min<std::ptrdiff_t>(
                it - all.begin(), static_cast<std::ptrdiff_t>(all.size()) - 1)));
        } else {
            const double previous = scrub_times_.empty() ? 0.0 : scrub_time();
            scrub_times_ = times;
            scrub_slider_->setRange(0, static_cast<int>(times.size()) - 1);
            const auto it = std::lower_bound(times.begin(), times.end(), previous - 1e-6);
            scrub_slider_->setValue(static_cast<int>(std::min<std::ptrdiff_t>(
                it - times.begin(), static_cast<std::ptrdiff_t>(times.size()) - 1)));
        }
        syncing_ = false;
        update_scrub_label();
    }

    double scrub_time() const
    {
        if (scrub_times_.empty())
            return frame_time_->value();
        const int index = std::clamp(scrub_slider_->value(), 0, static_cast<int>(scrub_times_.size()) - 1);
        return scrub_times_[static_cast<std::size_t>(index)];
    }

    void update_scrub_label()
    {
        const int index = scrub_slider_->value();
        scrub_label_->setText(QStringLiteral("%1  ·  %2 / %3")
            .arg(TimecodeSpinBox::format_seconds(scrub_time()))
            .arg(index + 1)
            .arg(std::max<std::size_t>(1, scrub_times_.size())));
    }

    /* ── Rendering ──────────────────────────────────────────────────────── */

    TitleFrameRenderer::KeepGoing keep_going()
    {
        return [this]() {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 8);
            if (rendering_preview_ && abort_preview_)
                return false;
            return !closing_ && !cancel_requested_;
        };
    }

    QImage cached_full_frame(double time)
    {
        const qint64 key = static_cast<qint64>(std::llround(time * 1000000.0));
        const auto found = frame_cache_.constFind(key);
        if (found != frame_cache_.constEnd())
            return found.value();
        QImage image = renderer_->render(time, keep_going());
        if (image.isNull())
            return image;
        frame_cache_.insert(key, image);
        frame_cache_order_.push_back(key);
        while (frame_cache_order_.size() > 24) {
            frame_cache_.remove(frame_cache_order_.front());
            frame_cache_order_.pop_front();
        }
        return image;
    }

    /* The rendered frame turned into the pixels that are written: scaled,
     * straight alpha, flattened onto the background where required. */
    QImage finish_pixels(const QImage &rendered, bool keep_alpha) const
    {
        QImage image = rendered;
        const QSize size = output_size();
        if (image.size() != size)
            image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (!keep_alpha)
            image = frame_export::flatten_over(image, background_);
        image = frame_export::to_straight_alpha(image);
        const int dots = static_cast<int>(std::lround(dpi_->value() / 0.0254));
        image.setDotsPerMeterX(dots);
        image.setDotsPerMeterY(dots);
        return image;
    }

    image_writers::AnimationOptions animation_options(std::size_t frames) const
    {
        image_writers::AnimationOptions options;
        options.fps = output_fps();
        options.loop_count = loop_forever_->isChecked() ? 0 : loop_count_->value();
        options.transparency = transparent_output();
        options.matte = background_;
        options.quality = format().compression == Compression::Level
            ? png_quality() : quality_spin_->value();
        options.lossless = format().lossless && lossless_->isChecked();
        options.gif_colors = gif_colors_->value();
        options.gif_dither = gif_dither_->isChecked();
        options.frame_count = static_cast<int>(frames);
        return options;
    }

    /* Qt's PNG writer maps quality 100 → level 0 and quality 0 → level 9. */
    int png_quality() const
    {
        return 100 - (level_slider_->value() * 91 + 8) / 9;
    }

    bool encode_still(const QImage &image, QIODevice *device, QString *error) const
    {
        const FormatInfo &info = format();
        QImageWriter writer(device, info.qt_format);
        if (info.compression == Compression::Level)
            writer.setQuality(png_quality());
        else if (info.quality)
            writer.setQuality(info.lossless && lossless_->isChecked() ? 100 : quality_spin_->value());
        if (info.compression == Compression::Toggle)
            writer.setCompression(compress_->isChecked() ? 1 : 0);
        if (info.qt_format == "jpg" || info.qt_format == "jpeg") {
            writer.setOptimizedWrite(true);
            writer.setProgressiveScanWrite(progressive_->isChecked());
        }
        if (!writer.write(image)) {
            if (error)
                *error = writer.errorString();
            return false;
        }
        return true;
    }

    void schedule_preview(int delay = -1)
    {
        if (busy_)
            return;
        preview_timer_.start(delay < 0 ? preview_timer_.interval() : delay);
    }

    void render_preview()
    {
        if (closing_ || busy_)
            return;
        if (rendering_preview_) {
            preview_pending_ = true;
            return;
        }
        rendering_preview_ = true;
        abort_preview_ = false;
        const double time = scrub_time();
        if (!frame_cache_.contains(static_cast<qint64>(std::llround(time * 1000000.0))))
            preview_->set_message(fxm_tr("OBSTitles.Rendering"));
        const QImage rendered = cached_full_frame(time);
        rendering_preview_ = false;
        const bool aborted = abort_preview_;
        abort_preview_ = false;
        if (closing_ || aborted)
            return;
        if (preview_pending_) {
            preview_pending_ = false;
            schedule_preview(0);
            if (rendered.isNull())
                return;
        }
        if (rendered.isNull()) {
            preview_->set_message(renderer_->last_error().isEmpty()
                ? fxm_tr("OBSTitles.TheFrameCouldNotBeRendered") : renderer_->last_error());
            return;
        }
        show_preview_of(rendered);
    }

    void show_preview_of(const QImage &rendered)
    {
        const FormatInfo &info = format();
        const bool keep_alpha = transparent_output();
        QImage pixels = finish_pixels(rendered, keep_alpha);
        const std::size_t frames = export_times().size();
        QString estimate;
        QImage shown = pixels;
        if (info.kind == Kind::Still) {
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            if (encode_still(pixels, &buffer, nullptr)) {
                if (encoded_preview_->isChecked() && encoded_preview_->isEnabled()) {
                    const QImage decoded = QImage::fromData(bytes);
                    if (!decoded.isNull())
                        shown = decoded;
                }
                estimate = frames > 1
                    ? QStringLiteral("≈ %1 per frame · ≈ %2 in total")
                          .arg(human_size(bytes.size()), human_size(double(bytes.size()) * double(frames)))
                    : QStringLiteral("≈ %1").arg(human_size(bytes.size()));
            }
        } else if (info.kind == Kind::Animated) {
            QByteArray bytes;
            if (info.animation == AnimationFormat::Gif) {
                bytes = image_writers::encode_gif_frame(pixels, animation_options(frames));
                if (encoded_preview_->isChecked()) {
                    const QImage decoded = QImage::fromData(bytes, "gif");
                    if (!decoded.isNull())
                        shown = decoded;
                }
            } else {
                QBuffer buffer(&bytes);
                buffer.open(QIODevice::WriteOnly);
                QImageWriter writer(&buffer, info.animation == AnimationFormat::WebP ? "webp" : "png");
                writer.setQuality(info.animation == AnimationFormat::WebP
                    ? (lossless_->isChecked() ? 100 : quality_spin_->value()) : png_quality());
                writer.write(pixels);
                if (encoded_preview_->isChecked() && info.animation == AnimationFormat::WebP) {
                    const QImage decoded = QImage::fromData(bytes);
                    if (!decoded.isNull())
                        shown = decoded;
                }
            }
            /* Animated formats compress frame differences poorly or not at all;
             * a per-frame estimate is honest enough to warn about big files. */
            estimate = QStringLiteral("≈ %1 for %2 frames").arg(
                human_size(double(bytes.size()) * double(frames)), QString::number(frames));
        } else {
            estimate = QStringLiteral("%1 × %2 px · %3")
                .arg(pixels.width()).arg(pixels.height())
                .arg(frames_as_layers() ? QStringLiteral("%1 frame layers").arg(frames)
                     : layers_combo_->currentData().toInt() == 0
                         ? QString::fromLatin1(renderer_->stack().size() == 1 ? "%1 layer" : "%1 layers")
                               .arg(renderer_->stack().size())
                         : QStringLiteral("1 layer"));
        }
        if (!keep_alpha && shown.hasAlphaChannel())
            shown = shown.convertToFormat(QImage::Format_RGB32);
        preview_->set_image(shown);
        estimate_label_->setText(estimate);
    }

    /* ── Export ─────────────────────────────────────────────────────────── */

    void set_busy(bool busy)
    {
        busy_ = busy;
        cancel_requested_ = false;
        for (QWidget *widget : findChildren<QWidget *>()) {
            if (widget == progress_ || widget == status_ || widget == close_button_ ||
                widget == preview_ || widget->isWindow())
                continue;
            if (qobject_cast<QAbstractButton *>(widget) || qobject_cast<QComboBox *>(widget) ||
                qobject_cast<QAbstractSpinBox *>(widget) || qobject_cast<QLineEdit *>(widget) ||
                qobject_cast<QSlider *>(widget))
                widget->setEnabled(!busy);
        }
        close_button_->setText(busy ? fxm_tr("OBSTitles.Stop") : fxm_tr("OBSTitles.Close"));
        progress_->setVisible(busy);
        if (busy)
            status_->hide();
        if (!busy)
            refresh_state();
    }

    void report(const QString &text, bool error)
    {
        status_->setStyleSheet(error ? fxm_themed(QStringLiteral("color: @error_text;")) : fxm_themed(QStringLiteral("color: @muted;")));
        status_->setText(text);
        status_->show();
    }

    bool confirm_overwrite(const std::vector<QString> &paths)
    {
        if (paths.size() == 1 && !confirmed_path_.isEmpty() &&
            QFileInfo(paths.front()) == QFileInfo(confirmed_path_))
            return true;
        int existing = 0;
        for (const QString &path : paths)
            if (QFileInfo::exists(path))
                ++existing;
        if (existing == 0)
            return true;
        const QString text = paths.size() == 1
            ? QStringLiteral("%1 already exists. Replace it?").arg(QFileInfo(paths.front()).fileName())
            : QStringLiteral("%1 of the %2 files already exist. Replace them?").arg(existing).arg(paths.size());
        return QMessageBox::question(this, kTitle, text, QMessageBox::Yes | QMessageBox::Cancel,
                                     QMessageBox::Cancel) == QMessageBox::Yes;
    }

    void run_export()
    {
        if (busy_)
            return;
        if (rendering_preview_) {
            /* Never nest an export inside a preview render of the same
             * renderer: stop the preview and start once it has unwound. */
            abort_preview_ = true;
            QTimer::singleShot(10, this, [this]() { run_export(); });
            return;
        }
        const QString path = chosen_path();
        if (path.isEmpty()) {
            browse_path();
            return;
        }
        const std::vector<double> times = export_times();
        if (times.empty())
            return;
        const FormatInfo info = format();

        std::vector<QString> targets;
        if (many_files()) {
            for (std::size_t i = 0; i < times.size(); ++i)
                targets.push_back(sequence_file(i, times.size()));
        } else {
            targets.push_back(path);
        }
        if (!confirm_overwrite(targets))
            return;
        const QString folder = many_files() ? sequence_folder() : QFileInfo(path).path();
        if (!QDir().mkpath(folder)) {
            report(fxm_tr("OBSTitles.TheFolderCouldNotBeCreated").arg(QDir::toNativeSeparators(folder)), true);
            return;
        }
        save_settings();

        set_busy(true);
        progress_->setRange(0, static_cast<int>(times.size()));
        progress_->setValue(0);
        QElapsedTimer clock;
        clock.start();
        QString error;
        bool ok = true;
        switch (info.kind) {
        case Kind::Still: ok = export_stills(times, targets, &error); break;
        case Kind::Animated: ok = export_animation(times, path, &error); break;
        case Kind::Layered: ok = export_layered(times, targets, &error); break;
        }
        const bool cancelled = cancel_requested_;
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
        report(fxm_tr("OBSTitles.ExportedInS")
                   .arg(targets.size() == 1 ? QFileInfo(targets.front()).fileName()
                                            : QStringLiteral("%1 files").arg(targets.size()))
                   .arg(clock.elapsed() / 1000.0, 0, 'f', 1),
               false);
        if (open_folder_->isChecked())
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }

    bool advance(int done, std::size_t total, const QElapsedTimer &clock)
    {
        progress_->setValue(done);
        const double elapsed = clock.elapsed() / 1000.0;
        const double remaining = done > 0 ? elapsed / done * (static_cast<double>(total) - done) : 0.0;
        progress_->setFormat(total > 1
            ? QStringLiteral("%1 / %2 frames · %3 s left").arg(done).arg(total).arg(qRound(remaining))
            : fxm_tr("OBSTitles.Writing"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 8);
        return !cancel_requested_ && !closing_;
    }

    QImage render_or_fail(double time, QString *error)
    {
        QImage image = renderer_->render(time, keep_going());
        if (image.isNull() && error && !cancel_requested_)
            *error = renderer_->last_error();
        return image;
    }

    bool export_stills(const std::vector<double> &times, const std::vector<QString> &targets, QString *error)
    {
        QElapsedTimer clock;
        clock.start();
        const bool keep_alpha = transparent_output();
        for (std::size_t i = 0; i < times.size(); ++i) {
            const QImage rendered = render_or_fail(times[i], error);
            if (rendered.isNull())
                return false;
            const QImage pixels = finish_pixels(rendered, keep_alpha);
            QFile file(targets[i]);
            if (!file.open(QIODevice::WriteOnly)) {
                *error = QStringLiteral("Could not write %1: %2").arg(targets[i], file.errorString());
                return false;
            }
            if (!encode_still(pixels, &file, error)) {
                file.close();
                file.remove();
                return false;
            }
            file.close();
            if (!advance(static_cast<int>(i + 1), times.size(), clock))
                return false;
            if (i == 0 || i + 1 == times.size())
                preview_->set_image(keep_alpha ? pixels : pixels.convertToFormat(QImage::Format_RGB32));
        }
        return true;
    }

    bool export_animation(const std::vector<double> &times, const QString &path, QString *error)
    {
        auto writer = image_writers::make_animation_writer(format().animation);
        if (!writer) {
            *error = QStringLiteral("This animation format is not available in this build.");
            return false;
        }
        const image_writers::AnimationOptions options = animation_options(times.size());
        if (!writer->begin(path, output_size(), options)) {
            *error = writer->error();
            return false;
        }
        QElapsedTimer clock;
        clock.start();
        /* GIF needs straight alpha for its 1-bit transparency and matte;
         * opaque output is flattened onto the background first. */
        const bool keep_alpha = transparent_output();
        for (std::size_t i = 0; i < times.size(); ++i) {
            const QImage rendered = render_or_fail(times[i], error);
            if (rendered.isNull()) {
                writer.reset();
                QFile::remove(path);
                return false;
            }
            const QImage pixels = finish_pixels(rendered, keep_alpha);
            if (!writer->add_frame(pixels)) {
                *error = writer->error();
                writer.reset();
                QFile::remove(path);
                return false;
            }
            if (!advance(static_cast<int>(i + 1), times.size(), clock)) {
                writer.reset();
                QFile::remove(path);
                return false;
            }
        }
        progress_->setFormat(fxm_tr("OBSTitles.Finishing"));
        QCoreApplication::processEvents();
        if (!writer->finish()) {
            *error = writer->error();
            return false;
        }
        return true;
    }

    image_writers::DocumentLayer document_layer(const QString &name, const QImage &pixels) const
    {
        image_writers::DocumentLayer layer;
        layer.name = name;
        const QRect bounds = frame_export::opaque_bounds(pixels);
        if (!bounds.isEmpty()) {
            layer.image = pixels.copy(bounds);
            layer.offset = bounds.topLeft();
        }
        return layer;
    }

    bool export_layered(const std::vector<double> &times, const std::vector<QString> &targets, QString *error)
    {
        const FormatInfo &info = format();
        const bool keep_alpha = transparent_output();
        const bool separate = layers_combo_->currentData().toInt() == 0;
        QElapsedTimer clock;
        clock.start();

        auto base_document = [&]() {
            image_writers::LayeredDocument document;
            document.size = output_size();
            document.dpi = dpi_->value();
            document.compress = compress_->isChecked();
            if (!keep_alpha) {
                image_writers::DocumentLayer background;
                background.name = QStringLiteral("Background");
                background.image = QImage(document.size, QImage::Format_ARGB32);
                QColor opaque = background_;
                opaque.setAlpha(255);
                background.image.fill(opaque);
                document.layers.push_back(background);
            }
            return document;
        };

        if (frames_as_layers()) {
            image_writers::LayeredDocument document = base_document();
            const double fps = output_fps();
            QImage last;
            for (std::size_t i = 0; i < times.size(); ++i) {
                const QImage rendered = render_or_fail(times[i], error);
                if (rendered.isNull())
                    return false;
                const QImage pixels = finish_pixels(rendered, true);
                const int ms = static_cast<int>(std::lround((i + 1) * 1000.0 / fps) -
                                                std::lround(i * 1000.0 / fps));
                document.layers.push_back(document_layer(
                    fxm_tr("OBSTitles.FrameMsReplace").arg(i + 1).arg(ms), pixels));
                last = pixels;
                if (!advance(static_cast<int>(i + 1), times.size(), clock))
                    return false;
            }
            document.composite = keep_alpha ? last : frame_export::to_straight_alpha(
                frame_export::flatten_over(last, background_));
            progress_->setFormat(fxm_tr("OBSTitles.Writing"));
            QCoreApplication::processEvents();
            return image_writers::write_layered(info.layered, targets.front(), document, error);
        }

        for (std::size_t i = 0; i < times.size(); ++i) {
            image_writers::LayeredDocument document = base_document();
            const QImage rendered = render_or_fail(times[i], error);
            if (rendered.isNull())
                return false;
            const QImage composite = finish_pixels(rendered, true);
            if (separate && !renderer_->stack().empty()) {
                for (std::size_t layer = 0; layer < renderer_->stack().size(); ++layer) {
                    const QImage layer_image = renderer_->render_layer(layer, times[i], keep_going());
                    if (layer_image.isNull()) {
                        if (!cancel_requested_)
                            *error = renderer_->last_error();
                        return false;
                    }
                    image_writers::DocumentLayer entry = document_layer(
                        renderer_->stack()[layer].name, finish_pixels(layer_image, true));
                    if (!entry.image.isNull())
                        document.layers.push_back(std::move(entry));
                }
            } else {
                document.layers.push_back(document_layer(QString::fromStdString(title().name), composite));
            }
            document.composite = keep_alpha ? composite : frame_export::to_straight_alpha(
                frame_export::flatten_over(composite, background_));
            if (!image_writers::write_layered(info.layered, targets[i], document, error))
                return false;
            if (!advance(static_cast<int>(i + 1), times.size(), clock))
                return false;
        }
        return true;
    }

    /* ── Settings ───────────────────────────────────────────────────────── */

    void load_settings()
    {
        QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("ImageExport"));
        const QString extension = settings.value(QStringLiteral("format"), QStringLiteral("png")).toString();
        const int kind = settings.value(QStringLiteral("kind"), 0).toInt();
        const bool animation = settings.value(QStringLiteral("animation"), false).toBool();
        quality_spin_->setValue(settings.value(QStringLiteral("quality"), 90).toInt());
        lossless_->setChecked(settings.value(QStringLiteral("lossless"), false).toBool());
        progressive_->setChecked(settings.value(QStringLiteral("progressive"), false).toBool());
        level_slider_->setValue(settings.value(QStringLiteral("pngLevel"), 6).toInt());
        compress_->setChecked(settings.value(QStringLiteral("compress"), true).toBool());
        gif_colors_->setValue(settings.value(QStringLiteral("gifColors"), 256).toInt());
        gif_dither_->setChecked(settings.value(QStringLiteral("gifDither"), true).toBool());
        loop_forever_->setChecked(settings.value(QStringLiteral("loopForever"), true).toBool());
        loop_count_->setValue(settings.value(QStringLiteral("loopCount"), 1).toInt());
        layers_combo_->setCurrentIndex(settings.value(QStringLiteral("layers"), 0).toInt() == 1 ? 1 : 0);
        frames_combo_->setCurrentIndex(settings.value(QStringLiteral("frames"), 0).toInt() == 1 ? 1 : 0);
        scale_->setValue(settings.value(QStringLiteral("scale"), 100).toInt());
        transparent_->setChecked(settings.value(QStringLiteral("transparent"), true).toBool());
        background_ = QColor(settings.value(QStringLiteral("background"), QStringLiteral("#000000")).toString());
        if (!background_.isValid())
            background_ = Qt::black;
        dpi_->setValue(settings.value(QStringLiteral("dpi"), 72).toInt());
        subfolder_->setChecked(settings.value(QStringLiteral("subfolder"), true).toBool());
        open_folder_->setChecked(settings.value(QStringLiteral("openFolder"), true).toBool());
        encoded_preview_->setChecked(settings.value(QStringLiteral("encodedPreview"), true).toBool());

        mode_switched_once_ = true;
        if (animation)
            animation_button_->setChecked(true);
        mode_changed();
        select_format_extension(extension, static_cast<Kind>(std::clamp(kind, 0, 2)));
        if (format_combo_->currentData().toInt() < 0)
            select_format_extension(QStringLiteral("png"), Kind::Still);

        const QString folder = settings.value(QStringLiteral("folder")).toString();
        QString path = default_path();
        if (!folder.isEmpty() && QDir(folder).exists())
            path = QDir(folder).filePath(QFileInfo(path).fileName());
        path_edit_->setText(QDir::toNativeSeparators(path));
        sync_scrubber_to_range();
    }

    void save_settings() const
    {
        QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("ImageExport"));
        settings.setValue(QStringLiteral("format"), format().extension);
        settings.setValue(QStringLiteral("kind"), static_cast<int>(format().kind));
        settings.setValue(QStringLiteral("animation"), !frame_mode());
        settings.setValue(QStringLiteral("quality"), quality_spin_->value());
        settings.setValue(QStringLiteral("lossless"), lossless_->isChecked());
        settings.setValue(QStringLiteral("progressive"), progressive_->isChecked());
        settings.setValue(QStringLiteral("pngLevel"), level_slider_->value());
        settings.setValue(QStringLiteral("compress"), compress_->isChecked());
        settings.setValue(QStringLiteral("gifColors"), gif_colors_->value());
        settings.setValue(QStringLiteral("gifDither"), gif_dither_->isChecked());
        settings.setValue(QStringLiteral("loopForever"), loop_forever_->isChecked());
        settings.setValue(QStringLiteral("loopCount"), loop_count_->value());
        settings.setValue(QStringLiteral("layers"), layers_combo_->currentData().toInt());
        settings.setValue(QStringLiteral("frames"), frames_combo_->currentData().toInt());
        settings.setValue(QStringLiteral("scale"), scale_->value());
        settings.setValue(QStringLiteral("transparent"), transparent_->isChecked());
        settings.setValue(QStringLiteral("background"), background_.name());
        settings.setValue(QStringLiteral("dpi"), dpi_->value());
        settings.setValue(QStringLiteral("subfolder"), subfolder_->isChecked());
        settings.setValue(QStringLiteral("openFolder"), open_folder_->isChecked());
        settings.setValue(QStringLiteral("encodedPreview"), encoded_preview_->isChecked());
        settings.setValue(QStringLiteral("folder"), QFileInfo(chosen_path()).path());
    }

    std::unique_ptr<TitleFrameRenderer> renderer_;
    std::vector<FormatInfo> formats_;
    double current_time_ = 0.0;

    frame_export::ExportPreviewView *preview_ = nullptr;
    QSlider *scrub_slider_ = nullptr;
    QLabel *scrub_label_ = nullptr;
    QCheckBox *encoded_preview_ = nullptr;
    QLabel *estimate_label_ = nullptr;

    QPushButton *frame_button_ = nullptr;
    QPushButton *animation_button_ = nullptr;
    QLabel *frame_time_label_ = nullptr;
    TimecodeSpinBox *frame_time_ = nullptr;
    QLabel *range_label_ = nullptr;
    QComboBox *range_combo_ = nullptr;
    QLabel *range_times_label_ = nullptr;
    QLabel *range_arrow_ = nullptr;
    TimecodeSpinBox *range_start_ = nullptr;
    TimecodeSpinBox *range_end_ = nullptr;
    QLabel *fps_label_ = nullptr;
    QComboBox *fps_combo_ = nullptr;
    QLabel *range_summary_ = nullptr;

    QComboBox *format_combo_ = nullptr;
    QLabel *format_note_ = nullptr;
    QLabel *quality_label_ = nullptr;
    QSlider *quality_slider_ = nullptr;
    QSpinBox *quality_spin_ = nullptr;
    QCheckBox *lossless_ = nullptr;
    QCheckBox *progressive_ = nullptr;
    QLabel *level_label_ = nullptr;
    QSlider *level_slider_ = nullptr;
    QLabel *level_value_ = nullptr;
    QCheckBox *compress_ = nullptr;
    QLabel *gif_colors_label_ = nullptr;
    QSpinBox *gif_colors_ = nullptr;
    QCheckBox *gif_dither_ = nullptr;
    QLabel *loop_label_ = nullptr;
    QCheckBox *loop_forever_ = nullptr;
    QSpinBox *loop_count_ = nullptr;
    QLabel *layers_label_ = nullptr;
    QComboBox *layers_combo_ = nullptr;
    QLabel *frames_label_ = nullptr;
    QComboBox *frames_combo_ = nullptr;
    QLabel *layer_note_ = nullptr;

    QSpinBox *scale_ = nullptr;
    QLabel *size_label_ = nullptr;
    QCheckBox *transparent_ = nullptr;
    QLabel *background_label_ = nullptr;
    QToolButton *background_button_ = nullptr;
    QLabel *background_hex_ = nullptr;
    QColor background_ = Qt::black;
    QSpinBox *dpi_ = nullptr;

    QLineEdit *path_edit_ = nullptr;
    QCheckBox *subfolder_ = nullptr;
    QLabel *files_label_ = nullptr;
    QCheckBox *open_folder_ = nullptr;

    QProgressBar *progress_ = nullptr;
    QLabel *status_ = nullptr;
    QPushButton *close_button_ = nullptr;
    QPushButton *export_button_ = nullptr;

    QTimer preview_timer_;
    QHash<qint64, QImage> frame_cache_;
    std::deque<qint64> frame_cache_order_;
    std::vector<double> scrub_times_;
    bool syncing_ = false;
    bool busy_ = false;
    bool cancel_requested_ = false;
    bool closing_ = false;
    bool rendering_preview_ = false;
    bool preview_pending_ = false;
    bool mode_switched_once_ = false;
    bool abort_preview_ = false;
    QString confirmed_path_;
};

} // namespace

void run_export_dialog(QWidget *parent, const Title &title, double current_time)
{
    ImageExportDialog dialog(parent, title, current_time);
    dialog.exec();
}

} // namespace fxm::image_export
