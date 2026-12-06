#pragma once

#include "layer-model.h"
#include "title-rich-text.h"

#include <QWidget>
#include <QJsonObject>
#include <QJsonArray>
#include <QPixmap>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

class QLineEdit;
class QComboBox;
class QListWidget;
class QSlider;
class QToolButton;
class QTimer;
class QShowEvent;

namespace obsfxm {

enum class StylePresetKind {
    Text,
    Gradient,
    Object,
};

struct StylePreset {
    QString id;
    QString name;
    QString category;
    StylePresetKind kind = StylePresetKind::Text;
    QJsonObject payload;
};

class StylePresetLibrary {
public:
    StylePresetLibrary();

    bool load();
    bool save() const;
    bool importFromFile(const QString &path, QString *error = nullptr);
    bool exportToFile(const QString &path, StylePresetKind kind, QString *error = nullptr) const;

    QList<StylePreset> presets(StylePresetKind kind) const;
    bool findById(const QString &id, StylePreset *out = nullptr) const;
    QString displayNameForId(const QString &id) const;
    QStringList categories(StylePresetKind kind) const;
    void upsert(const StylePreset &preset);
    bool remove(const QString &id);

    static StylePreset makeTextPreset(const Layer &layer, const QString &name, const QString &category);
    static StylePreset makeGradientPreset(const Layer &layer, const QString &name, const QString &category);
    static StylePreset makeGradientPreset(const RichTextFill &fill,
                                          const std::vector<GradientStop> &extra_stops,
                                          const QString &name,
                                          const QString &category);
    /* Fill, stroke, material and geometry options and the effect stack of a
     * visual layer. The thumbnail is a sample wearing the style: a circle for a
     * 2D layer, a tilted disc for a 3D one. */
    static StylePreset makeObjectPreset(const Layer &layer, double local_time,
                                        const QString &name, const QString &category);
    static bool applyObjectPreset(const StylePreset &preset, Layer &layer);
    static bool supportsObjectStyle(const Layer &layer);
    static bool applyTextPreset(const StylePreset &preset, Layer &layer);
    static bool applyGradientPreset(const StylePreset &preset, Layer &layer);
    static bool gradientPresetToFill(const StylePreset &preset,
                                     RichTextFill &fill,
                                     std::vector<GradientStop> *extra_stops = nullptr);
    static bool isBuiltIn(const StylePreset &preset);
    static QString gradientDescription(const StylePreset &preset);

    /* Every editor surface owns its own lightweight library instance, but all
     * of them observe the same on-disk collection. Subscribers are notified
     * immediately after a mutation, so the Styles dock and every open
     * fill/stroke popup stay in sync without maintaining duplicate preset
     * models. The QObject context automatically invalidates the callback when
     * the receiving widget is destroyed. */
    static void subscribe(QObject *context, std::function<void()> callback);

    /* Inline application support: these convert a saved preset to the rich-text
     * character format used by the on-canvas editor. The returned mask uses the
     * canonical RichTextCharFormatMask values, so the Styles dock and the
     * editor/core cannot silently drift to different bit layouts. */
    static bool textPresetToCharFormat(const StylePreset &preset, RichTextCharFormat &format);
    static bool textPresetToParagraphFormat(const StylePreset &preset, RichTextParagraphFormat &format);
    static uint32_t textPresetParagraphMask();
    static bool gradientPresetToCharFormat(const StylePreset &preset, RichTextCharFormat &format);
    static uint32_t textPresetCharMask();
    static uint32_t gradientPresetCharMask();
    static QPixmap thumbnail(const StylePreset &preset, const QSize &size,
                             qreal device_pixel_ratio = 1.0);

private:
    QString storagePath() const;
    void ensureDefaults();
    static void notifyChanged();
    QList<StylePreset> presets_;
};

class StylePresetPanel : public QWidget {
    Q_OBJECT
public:
    explicit StylePresetPanel(StylePresetKind kind, QWidget *parent = nullptr);

    void setCreatePresetCallback(std::function<StylePreset(const QString &, const QString &)> callback);
    void setApplyPresetCallback(std::function<void(const StylePreset &)> callback);
    /* Asked before the user is prompted for a name. */
    void setCanCreatePresetCallback(std::function<bool()> callback);
    void reload();

protected:
    void showEvent(QShowEvent *event) override;

private slots:
    void refreshList();
    void addCurrentAsPreset();
    void applySelectedPreset();
    void editSelectedPreset();
    void cloneSelectedPreset();
    void deleteSelectedPreset();
    void importPresets();
    void exportPresets();

private:
    void scheduleObjectSamples();
    void renderNextObjectSample();
    StylePreset *selectedPreset();
    const StylePreset *selectedPreset() const;
    void rebuildCategoryFilter();

    StylePresetKind kind_;
    StylePresetLibrary library_;
    QLineEdit *search_ = nullptr;
    QComboBox *category_filter_ = nullptr;
    QListWidget *list_ = nullptr;
    QSlider *thumbnail_size_ = nullptr;
    QToolButton *add_button_ = nullptr;
    QToolButton *apply_button_ = nullptr;
    QToolButton *edit_button_ = nullptr;
    QToolButton *clone_button_ = nullptr;
    QToolButton *delete_button_ = nullptr;
    QToolButton *import_button_ = nullptr;
    QToolButton *export_button_ = nullptr;
    std::function<StylePreset(const QString &, const QString &)> create_callback_;
    std::function<void(const StylePreset &)> apply_callback_;
    std::function<bool()> can_create_callback_;
    QTimer *sample_timer_ = nullptr;
};

} // namespace obsfxm
