#pragma once

#include "external-data.h"
#include "title-data.h"

#include <QDialog>
#include <QString>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;
class QWidget;

/* The everyday window for external data: drop a file or paste an address, see
 * what arrives and link it to the layers of a title. Everything else a source
 * can do stays in ExternalDataSettingsDialog, reachable as "Advanced".
 * Changes are previewed live and kept only when saved. No Q_OBJECT. */
class DataSourcesDialog final : public QDialog {
public:
    explicit DataSourcesDialog(std::shared_ptr<Title> title, QWidget *parent = nullptr);
    ~DataSourcesDialog() override;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void build_ui();
    void load_state();
    void add_from_input(const QString &input);
    void add_source(ExternalDataSourceDefinition source);
    void add_manual_table();
    void remove_current_source();
    void select_source(int row);
    void store_source_form();
    void rebuild_source_list();
    void refresh_runtime(bool force);
    void refresh_preview();
    void refresh_preview(const ExternalDataSourceView &view);
    void rebuild_fields();
    void rebuild_bindings();
    void set_layer_binding(const std::string &layer_id, const std::string &field_path);
    void use_selected_row();
    void synchronize_preview();
    void open_advanced();
    bool commit();
    ExternalDataSourceDefinition *current_source();

    std::shared_ptr<Title> title_;
    std::vector<ExternalDataSourceDefinition> sources_;
    /* The binding of each bindable layer's main property, as edited here. */
    std::map<std::string, std::optional<ExternalPropertyBinding>> bindings_;
    std::set<std::string> edited_layers_;
    std::set<std::string> removed_sources_;
    int current_ = -1;
    bool loading_ = false;
    uint64_t seen_revision_ = 0;
    std::string seen_shape_;
    QString size_note_;

    QLineEdit *input_ = nullptr;
    QListWidget *source_list_ = nullptr;
    QWidget *details_ = nullptr;
    QLabel *empty_ = nullptr;
    QLineEdit *name_ = nullptr;
    QLabel *location_ = nullptr;
    QLabel *state_ = nullptr;
    QComboBox *update_ = nullptr;
    QLabel *interval_label_ = nullptr;
    QSpinBox *interval_ = nullptr;
    QLabel *table_label_ = nullptr;
    QComboBox *table_ = nullptr;
    QTableWidget *preview_ = nullptr;
    QPushButton *use_row_ = nullptr;
    QLineEdit *field_filter_ = nullptr;
    QListWidget *fields_ = nullptr;
    QTableWidget *layers_ = nullptr;
    QTimer *timer_ = nullptr;
};
