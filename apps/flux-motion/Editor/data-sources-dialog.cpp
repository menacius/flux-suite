#include "data-sources-dialog.h"
#include "title-localization.h"

#include "external-data-library.h"
#include "external-data-log.h"
#include "external-data-provider.h"
#include "external-data-settings-dialog.h"
#include "external-data.h"
#include "external-source-detect.h"
#include "layer-model.h"
#include "title-assets.h"
#include "title-variables.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {

constexpr int kPreviewRows = static_cast<int>(kExternalDataListedRows);
constexpr int kPreviewColumns = 40;

/* State, error and counts only. */
ExternalDataSourceView source_status(const std::string &source_id)
{
    ExternalDataViewRequest request;
    request.max_fields = 0;
    return ExternalDataManager::instance().source_view(source_id, request);
}

QString current_value_text(const std::string &source_id, const std::string &field_path,
                           int length)
{
    ExternalDataFieldState field;
    if (!ExternalDataManager::instance().find_field(source_id, field_path, &field) ||
        !field.has_current_value)
        return {};
    return QString::fromStdString(external_data_value_to_string(field.current_value))
        .left(length);
}

/* Says what a large source holds beyond what the window lists. */
QString size_note(const ExternalDataSourceView &view)
{
    QString note;
    if (view.total_fields > view.state.fields.size())
        note += QStringLiteral(" \u00b7 %1 values (search the field list to reach any)")
                    .arg(static_cast<qulonglong>(view.total_fields));
    std::size_t rows = 0;
    for (const auto &table : view.table_rows)
        rows = std::max(rows, table.second);
    if (rows > kExternalDataListedRows)
        note += QStringLiteral(" \u00b7 first %1 of %2 rows shown")
                    .arg(static_cast<qulonglong>(kExternalDataListedRows))
                    .arg(static_cast<qulonglong>(rows));
    return note;
}

QString text_of(const std::string &value)
{
    return QString::fromStdString(value);
}

QString source_name(const ExternalDataSourceDefinition &source)
{
    return text_of(source.name.empty() ? source.id : source.name);
}

QString type_name(ExternalDataProviderType type)
{
    switch (type) {
    case ExternalDataProviderType::JsonFile: return fxm_tr("OBSTitles.JSONFile");
    case ExternalDataProviderType::CsvFile: return fxm_tr("OBSTitles.CSVFile");
    case ExternalDataProviderType::HttpJson: return fxm_tr("OBSTitles.WebAddress");
    case ExternalDataProviderType::WebSocket: return fxm_tr("OBSTitles.LiveConnection");
    case ExternalDataProviderType::LocalTextFile: return fxm_tr("OBSTitles.TextFile");
    case ExternalDataProviderType::ManualTable: return fxm_tr("OBSTitles.TypedValues2");
    default: return fxm_tr("OBSTitles.NotConfigured");
    }
}

QString state_name(ExternalDataConnectionState state)
{
    switch (state) {
    case ExternalDataConnectionState::Connected: return fxm_tr("OBSTitles.Connected");
    case ExternalDataConnectionState::Updating: return fxm_tr("OBSTitles.Updating");
    case ExternalDataConnectionState::Connecting: return fxm_tr("OBSTitles.Connecting");
    case ExternalDataConnectionState::Error: return fxm_tr("OBSTitles.Error");
    case ExternalDataConnectionState::Stale: return fxm_tr("OBSTitles.OutOfDate");
    default: return fxm_tr("OBSTitles.NotConnected");
    }
}

bool bindable(const Layer &layer)
{
    return layer.type == LayerType::Text || layer.type == LayerType::Clock ||
           layer.type == LayerType::Ticker || layer.type == LayerType::Image;
}

std::string main_property(const Layer &layer)
{
    return layer.type == LayerType::Image ? ExternalPropertyPaths::ImagePath
                                          : ExternalPropertyPaths::TextContent;
}

struct Preset {
    QString label;
    ExternalDataFormatterConfig config;
};

const std::vector<Preset> &presets()
{
    static const std::vector<Preset> list = [] {
        std::vector<Preset> result;
        auto add = [&result](const QString &label,
                             const std::function<void(ExternalDataFormatterConfig &)> &set) {
            Preset preset{label, {}};
            set(preset.config);
            result.push_back(std::move(preset));
        };
        auto number = [](ExternalDataFormatterConfig &config, int decimals, bool grouping) {
            config.number_format_enabled = true;
            config.decimal_places = decimals;
            config.thousands_separator = grouping;
        };
        add(fxm_tr("OBSTitles.AsReceived"), [](ExternalDataFormatterConfig &) {});
        add("UPPERCASE", [](ExternalDataFormatterConfig &c) {
            c.text_case = ExternalDataTextCase::Uppercase;
        });
        add("lowercase", [](ExternalDataFormatterConfig &c) {
            c.text_case = ExternalDataTextCase::Lowercase;
        });
        add(fxm_tr("OBSTitles.TitleCase"), [](ExternalDataFormatterConfig &c) {
            c.text_case = ExternalDataTextCase::TitleCase;
        });
        add(fxm_tr("OBSTitles.Number12"), [number](ExternalDataFormatterConfig &c) { number(c, 0, false); });
        add(fxm_tr("OBSTitles.Number123"), [number](ExternalDataFormatterConfig &c) { number(c, 1, false); });
        add(fxm_tr("OBSTitles.Number1234"), [number](ExternalDataFormatterConfig &c) { number(c, 2, false); });
        add(fxm_tr("OBSTitles.Number12345"), [number](ExternalDataFormatterConfig &c) { number(c, 0, true); });
        add(fxm_tr("OBSTitles.Time2130"), [](ExternalDataFormatterConfig &c) { c.date_time_format = "%H:%M"; });
        add(fxm_tr("OBSTitles.Date31122026"), [](ExternalDataFormatterConfig &c) {
            c.date_time_format = "%d/%m/%Y";
        });
        return result;
    }();
    return list;
}

bool same_format(const ExternalDataFormatterConfig &a, const ExternalDataFormatterConfig &b)
{
    return a.prefix == b.prefix && a.suffix == b.suffix &&
           a.number_format_enabled == b.number_format_enabled &&
           (!a.number_format_enabled || (a.decimal_places == b.decimal_places &&
                                         a.thousands_separator == b.thousands_separator)) &&
           a.text_case == b.text_case && a.date_time_format == b.date_time_format &&
           a.conditional_replacements.empty() && b.conditional_replacements.empty() &&
           a.empty_value_mode == b.empty_value_mode &&
           a.empty_replacement == b.empty_replacement;
}

int preset_of(const ExternalPropertyBinding &binding)
{
    if (!binding.formatter.empty())
        return -1;
    for (size_t i = 0; i < presets().size(); ++i) {
        if (same_format(binding.formatter_config, presets()[i].config))
            return static_cast<int>(i);
    }
    return -1;
}

/* A layer table that accepts a field dragged from the field list. */
class BindingTable final : public QTableWidget {
public:
    BindingTable(QListWidget *fields, QWidget *parent)
        : QTableWidget(0, 4, parent), fields_(fields)
    {
        setAcceptDrops(true);
    }
    std::function<void(int row, const std::string &field)> dropped;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override { accept_field(event); }
    void dragMoveEvent(QDragMoveEvent *event) override
    {
        accept_field(event);
        if (event->isAccepted() && rowAt(event->position().toPoint().y()) >= 0)
            selectRow(rowAt(event->position().toPoint().y()));
    }
    void dropEvent(QDropEvent *event) override
    {
        const int row = rowAt(event->position().toPoint().y());
        const QListWidgetItem *item = fields_->currentItem();
        if (event->source() != fields_ || row < 0 || !item || !dropped)
            return event->ignore();
        event->setDropAction(Qt::CopyAction);
        event->accept();
        dropped(row, item->data(Qt::UserRole).toString().toStdString());
    }

private:
    void accept_field(QDropEvent *event)
    {
        if (event->source() != fields_)
            return event->ignore();
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    QListWidget *fields_;
};

QByteArray file_head(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(64 * 1024) : QByteArray();
}

} // namespace

DataSourcesDialog::DataSourcesDialog(std::shared_ptr<Title> title, QWidget *parent)
    : QDialog(parent), title_(std::move(title))
{
    fxm_apply_brand_icon(this);
    setWindowTitle(fxm_tr("OBSTitles.ChartData"));
    setAcceptDrops(true);
    resize(1080, 720);
    build_ui();
    load_state();
    timer_ = new QTimer(this);
    timer_->setInterval(400);
    connect(timer_, &QTimer::timeout, this, [this]() { refresh_runtime(false); });
    timer_->start();
}

DataSourcesDialog::~DataSourcesDialog()
{
    /* Previewing configures providers before Save; put the stored set back. */
    ExternalDataProviderService::instance().synchronize(
        fxm::data_library::Library::instance().sources());
}

void DataSourcesDialog::build_ui()
{
    auto *layout = new QVBoxLayout(this);

    auto *add_row = new QHBoxLayout();
    input_ = new QLineEdit(this);
    input_->setPlaceholderText(fxm_tr("OBSTitles.PasteAWebAddressOrFilePath"));
    input_->setClearButtonEnabled(true);
    input_->setAcceptDrops(false);
    add_row->addWidget(input_, 1);
    auto *add = new QPushButton(fxm_tr("OBSTitles.Add"), this);
    auto *browse = new QPushButton(fxm_tr("OBSTitles.ChooseFile"), this);
    auto *manual = new QPushButton(fxm_tr("OBSTitles.TypedValues"), this);
    manual->setToolTip(fxm_tr("OBSTitles.ASourceWhoseValuesYouTypeByTooltip"));
    for (QPushButton *button : {add, browse, manual}) {
        button->setAutoDefault(false);
        add_row->addWidget(button);
    }
    layout->addLayout(add_row);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    source_list_ = new QListWidget(splitter);
    source_list_->setMinimumWidth(190);
    auto *right = new QWidget(splitter);
    auto *right_layout = new QVBoxLayout(right);
    right_layout->setContentsMargins(0, 0, 0, 0);
    empty_ = new QLabel(fxm_tr("OBSTitles.SourcesAreSharedByEveryTitleOf"), right);
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    right_layout->addWidget(empty_, 1);
    details_ = new QWidget(right);
    right_layout->addWidget(details_, 1);
    splitter->addWidget(source_list_);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({220, 860});
    layout->addWidget(splitter, 1);

    auto *details = new QVBoxLayout(details_);
    details->setContentsMargins(8, 0, 0, 0);
    auto *header = new QHBoxLayout();
    name_ = new QLineEdit(details_);
    name_->setPlaceholderText(fxm_tr("OBSTitles.SourceNamePlaceholder"));
    header->addWidget(name_, 1);
    auto *refresh = new QPushButton(fxm_tr("OBSTitles.Refresh"), details_);
    auto *remove = new QPushButton(fxm_tr("OBSTitles.Remove"), details_);
    refresh->setAutoDefault(false);
    remove->setAutoDefault(false);
    header->addWidget(refresh);
    header->addWidget(remove);
    details->addLayout(header);
    location_ = new QLabel(details_);
    location_->setWordWrap(true);
    location_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(location_);
    state_ = new QLabel(details_);
    state_->setWordWrap(true);
    details->addWidget(state_);

    auto *options = new QHBoxLayout();
    options->addWidget(new QLabel(fxm_tr("OBSTitles.Update"), details_));
    update_ = new QComboBox(details_);
    update_->addItem(fxm_tr("OBSTitles.Automatically"),
                     static_cast<int>(ExternalDataRefreshMode::RefreshContinuously));
    update_->addItem(fxm_tr("OBSTitles.WhenATitleIsCued"),
                     static_cast<int>(ExternalDataRefreshMode::RefreshOnCue));
    update_->addItem(fxm_tr("OBSTitles.OnlyWhenIPressRefresh"),
                     static_cast<int>(ExternalDataRefreshMode::RefreshManually));
    options->addWidget(update_);
    interval_label_ = new QLabel(QStringLiteral("every"), details_);
    interval_ = new QSpinBox(details_);
    interval_->setRange(1, 86400);
    interval_->setSuffix(QStringLiteral(" s"));
    options->addWidget(interval_label_);
    options->addWidget(interval_);
    options->addStretch(1);
    table_label_ = new QLabel(fxm_tr("OBSTitles.ChartTable"), details_);
    options->addWidget(table_label_);
    table_ = new QComboBox(details_);
    table_->setMinimumWidth(160);
    options->addWidget(table_);
    use_row_ = new QPushButton(fxm_tr("OBSTitles.ShowTheSelectedRow"), details_);
    use_row_->setAutoDefault(false);
    use_row_->setToolTip(fxm_tr("OBSTitles.LinkedLayersReadTheValuesOfThisTooltip"));
    options->addWidget(use_row_);
    details->addLayout(options);

    auto *vertical = new QSplitter(Qt::Vertical, details_);
    preview_ = new QTableWidget(vertical);
    preview_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    preview_->setSelectionBehavior(QAbstractItemView::SelectRows);
    preview_->setSelectionMode(QAbstractItemView::SingleSelection);
    preview_->setAlternatingRowColors(true);
    auto *binding = new QWidget(vertical);
    auto *binding_layout = new QVBoxLayout(binding);
    binding_layout->setContentsMargins(0, 6, 0, 0);
    binding_layout->addWidget(new QLabel(fxm_tr("OBSTitles.LinkToThisTitleDragAField"),
        binding));
    auto *binding_row = new QSplitter(Qt::Horizontal, binding);
    auto *field_pane = new QWidget(binding_row);
    auto *field_layout = new QVBoxLayout(field_pane);
    field_layout->setContentsMargins(0, 0, 0, 0);
    field_filter_ = new QLineEdit(field_pane);
    field_filter_->setPlaceholderText(fxm_tr("OBSTitles.FindAFieldPlaceholder"));
    field_filter_->setClearButtonEnabled(true);
    field_layout->addWidget(field_filter_);
    fields_ = new QListWidget(field_pane);
    field_layout->addWidget(fields_, 1);
    connect(field_filter_, &QLineEdit::textChanged, this, [this]() { rebuild_fields(); });
    fields_->setDragEnabled(true);
    fields_->setDragDropMode(QAbstractItemView::DragOnly);
    auto *layers = new BindingTable(fields_, binding_row);
    layers->dropped = [this](int row, const std::string &field) {
        if (const QTableWidgetItem *item = layers_->item(row, 0))
            set_layer_binding(item->data(Qt::UserRole).toString().toStdString(), field);
    };
    layers_ = layers;
    layers_->setHorizontalHeaderLabels({fxm_tr("OBSTitles.Layer"), fxm_tr("OBSTitles.ChartData"),
                                        QStringLiteral("Format"), fxm_tr("OBSTitles.ShowsNow")});
    layers_->verticalHeader()->setVisible(false);
    layers_->verticalHeader()->setDefaultSectionSize(34);
    layers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layers_->setSelectionBehavior(QAbstractItemView::SelectRows);
    layers_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    layers_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    layers_->setColumnWidth(0, 150);
    layers_->setColumnWidth(2, 150);
    binding_row->addWidget(field_pane);
    binding_row->addWidget(layers_);
    binding_row->setStretchFactor(1, 1);
    binding_row->setSizes({220, 640});
    binding_layout->addWidget(binding_row, 1);
    vertical->addWidget(preview_);
    vertical->addWidget(binding);
    vertical->setSizes({300, 300});
    details->addWidget(vertical, 1);

    auto *footer = new QHBoxLayout();
    auto *advanced = new QPushButton(fxm_tr("OBSTitles.Advanced2"), this);
    advanced->setAutoDefault(false);
    advanced->setToolTip(fxm_tr("OBSTitles.SavesYourChangesThenOpensEverySource"));
    footer->addWidget(advanced);
    footer->addStretch(1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    for (QAbstractButton *button : box->buttons()) {
        if (auto *push = qobject_cast<QPushButton *>(button))
            push->setAutoDefault(false);
    }
    footer->addWidget(box);
    layout->addLayout(footer);

    connect(box, &QDialogButtonBox::accepted, this, [this]() {
        if (commit())
            accept();
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(add, &QPushButton::clicked, this, [this]() { add_from_input(input_->text()); });
    connect(input_, &QLineEdit::returnPressed, this,
            [this]() { add_from_input(input_->text()); });
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, fxm_tr("OBSTitles.AddDataFile"), QString(),
            fxm_tr("OBSTitles.DataFilesCsvTsvJsonTxtAll"));
        if (!path.isEmpty())
            add_from_input(path);
    });
    connect(manual, &QPushButton::clicked, this, [this]() { add_manual_table(); });
    connect(source_list_, &QListWidget::currentRowChanged, this,
            [this](int row) { select_source(row); });
    connect(name_, &QLineEdit::editingFinished, this, [this]() {
        store_source_form();
        rebuild_source_list();
    });
    connect(update_, qOverload<int>(&QComboBox::activated), this, [this](int) {
        store_source_form();
        select_source(current_);
        synchronize_preview();
    });
    connect(interval_, &QSpinBox::editingFinished, this, [this]() {
        store_source_form();
        synchronize_preview();
    });
    connect(refresh, &QPushButton::clicked, this, [this]() {
        if (const auto *source = current_source()) {
            synchronize_preview();
            ExternalDataProviderService::instance().refresh_source(source->id);
        }
    });
    connect(remove, &QPushButton::clicked, this, [this]() { remove_current_source(); });
    connect(table_, qOverload<int>(&QComboBox::activated), this,
            [this](int) { refresh_preview(); });
    connect(use_row_, &QPushButton::clicked, this, [this]() { use_selected_row(); });
    connect(advanced, &QPushButton::clicked, this, [this]() { open_advanced(); });
}

void DataSourcesDialog::load_state()
{
    const std::string selected = current_source() ? current_source()->id : std::string();
    sources_ = fxm::data_library::Library::instance().sources();
    bindings_.clear();
    edited_layers_.clear();
    removed_sources_.clear();
    if (title_) {
        for (const auto &layer : title_->layers) {
            if (!layer || !bindable(*layer))
                continue;
            const auto *binding = external_binding_for_property(*layer, main_property(*layer));
            bindings_[layer->id] = binding
                ? std::optional<ExternalPropertyBinding>(*binding) : std::nullopt;
        }
    }
    current_ = -1;
    int row = sources_.empty() ? -1 : 0;
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (sources_[i].id == selected)
            row = static_cast<int>(i);
    }
    current_ = row;
    synchronize_preview();
    rebuild_source_list();
    select_source(row);
}

ExternalDataSourceDefinition *DataSourcesDialog::current_source()
{
    return current_ >= 0 && current_ < static_cast<int>(sources_.size())
        ? &sources_[static_cast<size_t>(current_)] : nullptr;
}

void DataSourcesDialog::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls() || event->mimeData()->hasText())
        event->acceptProposedAction();
}

void DataSourcesDialog::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls())
            add_from_input(url.isLocalFile() ? url.toLocalFile() : url.toString());
        event->acceptProposedAction();
    } else if (event->mimeData()->hasText()) {
        add_from_input(event->mimeData()->text());
        event->acceptProposedAction();
    }
}

void DataSourcesDialog::add_from_input(const QString &input)
{
    QString text = QString::fromStdString(
        fxm::external_data::trimmed_location(input.toStdString()));
    if (text.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive))
        text = QUrl(text).toLocalFile();
    const bool network = fxm::external_data::is_network_location(text.toStdString());
    if (!network && !text.isEmpty() && !QFileInfo(text).isFile()) {
        QMessageBox::warning(this, windowTitle(),
                             QStringLiteral("There is no file at \"%1\". Web addresses start "
                                            "with http://, https://, ws:// or wss://.").arg(text));
        return;
    }
    const auto detected = fxm::external_data::detect_source(
        text.toStdString(), network ? std::string() : file_head(text).toStdString());
    if (!detected.error.empty()) {
        QMessageBox::warning(this, windowTitle(), text_of(detected.error));
        return;
    }
    input_->clear();
    /* The same place is not added twice. */
    for (size_t i = 0; i < sources_.size(); ++i) {
        if (sources_[i].provider.type == detected.type &&
            sources_[i].provider.location == detected.location) {
            source_list_->setCurrentRow(static_cast<int>(i));
            return;
        }
    }
    ExternalDataSourceDefinition source;
    source.name = detected.name;
    source.provider.type = detected.type;
    source.provider.location = detected.location;
    if (detected.type == ExternalDataProviderType::HttpJson)
        source.provider.polling_interval_ms = 5000;
    add_source(std::move(source));
}

void DataSourcesDialog::add_source(ExternalDataSourceDefinition source)
{
    source.id = TitleDataStore::make_uuid();
    sources_.push_back(std::move(source));
    synchronize_preview();
    current_ = -1;
    rebuild_source_list();
    source_list_->setCurrentRow(static_cast<int>(sources_.size()) - 1);
    select_source(static_cast<int>(sources_.size()) - 1);
}

void DataSourcesDialog::add_manual_table()
{
    ExternalDataSourceDefinition source;
    source.name = "Typed values";
    source.provider.type = ExternalDataProviderType::ManualTable;
    ExternalDataFieldDefinition field;
    field.path = "value";
    field.name = "value";
    source.fields.push_back(field);
    source.provider.manual_values["value"] = ExternalDataValue::string("Value");
    add_source(std::move(source));
    QMessageBox::information(this, windowTitle(), QStringLiteral(
        "Added with one field named \"value\". Use Advanced to add fields and type "
        "their values."));
}

void DataSourcesDialog::remove_current_source()
{
    const auto *source = current_source();
    if (!source)
        return;
    const std::string id = source->id;
    int titles = 0;
    for (const auto &other : TitleDataStore::instance().titles()) {
        if (other && other != title_ &&
            fxm::data_library::referenced_source_ids(*other).count(id))
            ++titles;
    }
    int variables = 0;
    for (const auto &variable : fxm::variables::Store::instance().all()) {
        if (variable.link.source_id == id)
            ++variables;
    }
    QString warning = fxm_tr("OBSTitles.RemoveTheSource").arg(source_name(*source));
    if (titles || variables)
        warning += QStringLiteral("\n\nOther titles using it: %1\nVariables using it: %2")
                       .arg(titles).arg(variables);
    if (QMessageBox::question(this, windowTitle(), warning) != QMessageBox::Yes)
        return;
    removed_sources_.insert(id);
    for (auto &entry : bindings_) {
        if (entry.second && entry.second->source_id == id) {
            entry.second.reset();
            edited_layers_.insert(entry.first);
        }
    }
    sources_.erase(sources_.begin() + current_);
    current_ = -1;
    synchronize_preview();
    rebuild_source_list();
    const int next = sources_.empty() ? -1 : 0;
    source_list_->setCurrentRow(next);
    select_source(next);
}

void DataSourcesDialog::rebuild_source_list()
{
    const QSignalBlocker blocker(source_list_);
    source_list_->clear();
    for (const auto &source : sources_) {
        const auto state = source_status(source.id).state;
        source_list_->addItem(source_name(source) + QStringLiteral("\n") +
                              type_name(source.provider.type) + QStringLiteral(" · ") +
                              state_name(state.connection_state));
    }
    source_list_->setCurrentRow(current_);
}

void DataSourcesDialog::select_source(int row)
{
    current_ = row;
    const auto *source = current_source();
    details_->setVisible(source != nullptr);
    empty_->setVisible(source == nullptr);
    if (!source)
        return;
    loading_ = true;
    name_->setText(text_of(source->name));
    location_->setText(type_name(source->provider.type) +
                       (source->provider.location.empty()
                            ? QString()
                            : QStringLiteral(": ") + text_of(
                                  ExternalDataLog::sanitize(source->provider.location, 400))));
    update_->setCurrentIndex(update_->findData(
        static_cast<int>(source->provider.refresh_mode)));
    const bool timed = source->provider.type == ExternalDataProviderType::HttpJson &&
        source->provider.refresh_mode == ExternalDataRefreshMode::RefreshContinuously;
    interval_label_->setVisible(timed);
    interval_->setVisible(timed);
    interval_->setValue(std::max(1, source->provider.polling_interval_ms / 1000));
    table_->clear();
    loading_ = false;
    refresh_runtime(true);
}

void DataSourcesDialog::store_source_form()
{
    auto *source = current_source();
    if (!source || loading_)
        return;
    source->name = name_->text().trimmed().toStdString();
    source->provider.refresh_mode =
        static_cast<ExternalDataRefreshMode>(update_->currentData().toInt());
    /* Intervals the field above cannot show (Advanced) are left alone. */
    if (source->provider.type == ExternalDataProviderType::HttpJson &&
        interval_->value() != std::max(1, source->provider.polling_interval_ms / 1000))
        source->provider.polling_interval_ms = interval_->value() * 1000;
    if (source->provider.type == ExternalDataProviderType::HttpJson &&
        source->provider.refresh_mode == ExternalDataRefreshMode::RefreshContinuously &&
        source->provider.polling_interval_ms <= 0)
        source->provider.polling_interval_ms = interval_->value() * 1000;
}

void DataSourcesDialog::synchronize_preview()
{
    for (const auto &source : sources_)
        ExternalDataManager::instance().register_source(source);
    ExternalDataProviderService::instance().synchronize(sources_);
}

/* Rebuilds only what changed, so selections and open lists survive updates. */
void DataSourcesDialog::refresh_runtime(bool force)
{
    const auto *source = current_source();
    if (!source)
        return;
    const uint64_t revision = ExternalDataManager::instance().revision();
    const bool unchanged = !force && revision == seen_revision_;
    ExternalDataViewRequest request;
    request.max_table_rows = kExternalDataListedRows;
    if (unchanged)
        request.max_fields = 0;
    const ExternalDataSourceView view =
        ExternalDataManager::instance().source_view(source->id, request);
    const ExternalDataSourceState &state = view.state;
    QString status = state_name(state.connection_state);
    if (!state.error_message.empty())
        status += QStringLiteral(": ") + text_of(state.error_message);
    if (!unchanged)
        size_note_ = size_note(view);
    state_->setText(status + size_note_);
    if (QListWidgetItem *item = source_list_->item(current_))
        item->setText(source_name(*source) + QStringLiteral("\n") +
                      type_name(source->provider.type) + QStringLiteral(" · ") +
                      state_name(state.connection_state));
    if (unchanged)
        return;
    seen_revision_ = revision;

    std::string tables;
    for (const auto &table : state.tables)
        tables += table.first + '\n';
    {
        const QString selected = table_->currentData().toString();
        const QSignalBlocker blocker(table_);
        table_->clear();
        for (const auto &table : state.tables)
            table_->addItem(text_of(table.first), text_of(table.first));
        table_->setCurrentIndex(std::max(0, table_->findData(selected)));
        table_->setVisible(table_->count() > 1);
        table_label_->setVisible(table_->count() > 1);
    }
    refresh_preview(view);

    std::string shape = source->id + '\n' + tables;
    for (const auto &field : state.fields)
        shape += field.first + '\n';
    if (force || shape != seen_shape_) {
        seen_shape_ = shape;
        rebuild_fields();
        rebuild_bindings();
    } else {
        rebuild_fields();
        for (int row = 0; row < layers_->rowCount(); ++row) {
            const auto id = layers_->item(row, 0)->data(Qt::UserRole).toString().toStdString();
            const auto &binding = bindings_[id];
            if (binding)
                layers_->item(row, 3)->setText(text_of(format_external_data_value(
                    ExternalDataManager::instance().resolve_value(*binding, {}),
                    binding->formatter_config, binding->formatter)));
        }
    }
}

void DataSourcesDialog::refresh_preview()
{
    const auto *source = current_source();
    if (!source)
        return;
    ExternalDataViewRequest request;
    request.max_table_rows = kExternalDataListedRows;
    refresh_preview(ExternalDataManager::instance().source_view(source->id, request));
}

void DataSourcesDialog::refresh_preview(const ExternalDataSourceView &view)
{
    const auto *source = current_source();
    if (!source)
        return;
    const ExternalDataSourceState &state = view.state;
    const auto found = state.tables.find(table_->currentData().toString().toStdString());
    const int selected = preview_->currentRow();
    const bool csv = source->provider.type == ExternalDataProviderType::CsvFile;
    use_row_->setVisible(csv);
    preview_->clear();
    if (found != state.tables.end()) {
        const ExternalDataTableSnapshot &table = found->second;
        const int columns = std::min(static_cast<int>(table.columns.size()), kPreviewColumns);
        const int rows = std::min(static_cast<int>(table.rows.size()), kPreviewRows);
        preview_->setColumnCount(columns);
        preview_->setRowCount(rows);
        for (int column = 0; column < columns; ++column)
            preview_->setHorizontalHeaderItem(
                column, new QTableWidgetItem(text_of(table.columns[column])));
        for (int row = 0; row < rows; ++row) {
            for (int column = 0; column < columns; ++column) {
                const auto value = table.rows[row].values.find(table.columns[column]);
                auto *item = new QTableWidgetItem(
                    value == table.rows[row].values.end()
                        ? QString()
                        : text_of(external_data_value_to_string(value->second)).left(300));
                if (csv && row == source->provider.csv_row_index) {
                    QFont font = preview_->font();
                    font.setBold(true);
                    item->setFont(font);
                }
                preview_->setItem(row, column, item);
            }
        }
    } else {
        preview_->setColumnCount(2);
        preview_->setHorizontalHeaderLabels({fxm_tr("OBSTitles.Field"), fxm_tr("OBSTitles.ChartValue")});
        preview_->setRowCount(0);
        for (const auto &field : state.fields) {
            if (preview_->rowCount() >= kPreviewRows)
                break;
            const int row = preview_->rowCount();
            preview_->insertRow(row);
            preview_->setItem(row, 0, new QTableWidgetItem(text_of(field.first)));
            preview_->setItem(row, 1, new QTableWidgetItem(
                field.second.has_current_value
                    ? text_of(external_data_value_to_string(field.second.current_value)).left(300)
                    : QString()));
        }
    }
    preview_->horizontalHeader()->setStretchLastSection(true);
    if (selected >= 0 && selected < preview_->rowCount())
        preview_->selectRow(selected);
}

void DataSourcesDialog::use_selected_row()
{
    auto *source = current_source();
    if (!source || preview_->currentRow() < 0)
        return;
    source->provider.csv_row_index = preview_->currentRow();
    synchronize_preview();
    refresh_runtime(true);
}

void DataSourcesDialog::rebuild_fields()
{
    const auto *source = current_source();
    if (!source)
        return;
    const QString selected = fields_->currentItem()
        ? fields_->currentItem()->data(Qt::UserRole).toString() : QString();
    const auto available = primary_external_data_fields(
        *source, field_filter_->text().trimmed().toStdString());
    /* Updating items in place keeps a drag in progress valid. */
    bool same = fields_->count() == static_cast<int>(available.size());
    for (int i = 0; same && i < fields_->count(); ++i)
        same = fields_->item(i)->data(Qt::UserRole).toString() ==
               text_of(available[static_cast<size_t>(i)].path);
    if (!same)
        fields_->clear();
    for (size_t i = 0; i < available.size(); ++i) {
        const QString path = text_of(available[i].path);
        QString label = path;
        const QString current = current_value_text(source->id, available[i].path, 60);
        if (!current.isEmpty())
            label += QStringLiteral("\n") + current;
        QListWidgetItem *item = same ? fields_->item(static_cast<int>(i)) : nullptr;
        if (!item)
            item = new QListWidgetItem(fields_);
        item->setText(label);
        item->setData(Qt::UserRole, path);
        if (!same && path == selected)
            fields_->setCurrentItem(item);
    }
}

void DataSourcesDialog::rebuild_bindings()
{
    const auto *source = current_source();
    layers_->setRowCount(0);
    if (!source || !title_)
        return;
    const auto available = primary_external_data_fields(*source);
    for (const auto &layer : title_->layers) {
        if (!layer || !bindable(*layer))
            continue;
        const std::string layer_id = layer->id;
        const auto &binding = bindings_[layer_id];
        const int row = layers_->rowCount();
        layers_->insertRow(row);
        auto *name = new QTableWidgetItem(text_of(layer->name));
        name->setData(Qt::UserRole, text_of(layer_id));
        layers_->setItem(row, 0, name);

        auto *data = new QComboBox(layers_);
        data->addItem(fxm_tr("OBSTitles.NotLinked"), QString());
        for (const auto &field : available)
            data->addItem(text_of(field.path), text_of(field.path));
        int index = 0;
        if (binding && binding->source_id == source->id) {
            index = data->findData(text_of(binding->field_path));
            if (index < 0) {
                data->addItem(text_of(binding->field_path), text_of(binding->field_path));
                index = data->count() - 1;
            }
        } else if (binding) {
            QString other = text_of(binding->source_id);
            for (const auto &candidate : sources_) {
                if (candidate.id == binding->source_id)
                    other = source_name(candidate);
            }
            data->addItem(QStringLiteral("%1 · %2").arg(other, text_of(binding->field_path)),
                          QVariant());
            index = data->count() - 1;
        }
        data->setCurrentIndex(index);
        connect(data, qOverload<int>(&QComboBox::activated), this,
                [this, data, layer_id](int) {
            if (!data->currentData().isValid())
                return; /* The link to another source stays as it is. */
            set_layer_binding(layer_id, data->currentData().toString().toStdString());
        });
        layers_->setCellWidget(row, 1, data);

        auto *format = new QComboBox(layers_);
        for (const Preset &preset : presets())
            format->addItem(preset.label);
        const int preset = binding ? preset_of(*binding) : 0;
        if (preset < 0)
            format->addItem(fxm_tr("OBSTitles.CustomSeeAdvanced"));
        format->setCurrentIndex(preset < 0 ? format->count() - 1 : preset);
        format->setEnabled(binding.has_value());
        connect(format, qOverload<int>(&QComboBox::activated), this,
                [this, layer_id](int choice) {
            auto &target = bindings_[layer_id];
            if (!target || choice < 0 || choice >= static_cast<int>(presets().size()))
                return;
            target->formatter.clear();
            target->formatter_config = presets()[static_cast<size_t>(choice)].config;
            edited_layers_.insert(layer_id);
            QMetaObject::invokeMethod(this, [this]() { rebuild_bindings(); },
                                      Qt::QueuedConnection);
        });
        layers_->setCellWidget(row, 2, format);

        auto *shows = new QTableWidgetItem();
        if (binding)
            shows->setText(text_of(format_external_data_value(
                ExternalDataManager::instance().resolve_value(*binding, {}),
                binding->formatter_config, binding->formatter)));
        layers_->setItem(row, 3, shows);
    }
}

void DataSourcesDialog::set_layer_binding(const std::string &layer_id,
                                          const std::string &field_path)
{
    const auto *source = current_source();
    if (!source || !title_)
        return;
    auto &binding = bindings_[layer_id];
    if (field_path.empty()) {
        binding.reset();
    } else {
        ExternalPropertyBinding next = binding ? *binding : ExternalPropertyBinding();
        next.enabled = true;
        next.source_id = source->id;
        next.field_path = field_path;
        for (const auto &layer : title_->layers) {
            if (layer && layer->id == layer_id)
                next.property_path = main_property(*layer);
        }
        /* A fallback typed for another field may not fit this one. */
        if (binding && (binding->source_id != next.source_id ||
                        binding->field_path != next.field_path)) {
            next.has_fallback_value = false;
            next.fallback_value = {};
        }
        binding = std::move(next);
    }
    edited_layers_.insert(layer_id);
    /* The widget that asked for this is replaced by the rebuild. */
    QMetaObject::invokeMethod(this, [this]() { rebuild_bindings(); }, Qt::QueuedConnection);
}

bool DataSourcesDialog::commit()
{
    store_source_form();
    if (!title_)
        return false;
    for (const auto &entry : bindings_) {
        if (!entry.second || !edited_layers_.count(entry.first))
            continue;
        for (auto &source : sources_) {
            if (source.id == entry.second->source_id)
                pin_external_data_field(source, entry.second->field_path);
        }
    }
    for (const std::string &id : removed_sources_) {
        std::vector<std::string> mappings;
        for (const auto &mapping : title_->live_text_table_bindings) {
            if (mapping.source_id == id)
                mappings.push_back(mapping.id);
        }
        for (const std::string &mapping : mappings)
            remove_live_text_table_binding(*title_, mapping);
    }
    for (auto &layer : title_->layers) {
        if (!layer)
            continue;
        auto &list = layer->external_bindings;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [this](const ExternalPropertyBinding &binding) {
                                      return removed_sources_.count(binding.source_id) > 0;
                                  }),
                   list.end());
        if (!edited_layers_.count(layer->id))
            continue;
        remove_external_binding(*layer, main_property(*layer));
        const auto &binding = bindings_[layer->id];
        if (binding)
            set_external_binding(*layer, *binding);
    }
    fxm::data_library::Library::instance().replace(sources_);
    title_->external_data_sources = sources_;
    title_->external_data_enabled = fxm::data_library::title_uses_data_sources(*title_);
    TitleDataStore::instance().save();
    TitleDataStore::instance().notify_change();
    edited_layers_.clear();
    removed_sources_.clear();
    return true;
}

void DataSourcesDialog::open_advanced()
{
    if (!commit())
        return;
    ExternalDataSettingsDialog advanced(title_, this);
    advanced.exec();
    load_state();
}
