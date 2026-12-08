#include "variables-dialog.h"

#include <QApplication>
#include <QPainter>
#include <QStyleFactory>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>

static void require(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

/* Optional arguments render the dialog to an image: <png> <icon directory>. */
static void screenshot(QApplication &app, const QString &path, const QString &icons)
{
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette palette;
    const QColor window(30, 31, 36), base(23, 24, 28), button(48, 50, 58), text(236, 236, 240);
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, QColor(28, 29, 34));
    palette.setColor(QPalette::Button, button);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                      QPalette::HighlightedText})
        palette.setColor(role, text);
    palette.setColor(QPalette::Highlight, QColor(40, 76, 184));
    palette.setColor(QPalette::PlaceholderText, QColor(145, 147, 158));
    palette.setColor(QPalette::Mid, QColor(100, 102, 112));
    app.setPalette(palette);

    VariablesDialog dialog(
        {{"GUEST", "Maria Papadopoulou"},
         {"SHOW", "Evening News"},
         {"Τίτλος", "Βραδινό δελτίο"},
         {"CHANNEL", "OmniaTV", fxm::variables::Scope::Global},
         {"GUEST", "Guest name", fxm::variables::Scope::Global},
         {"WEBSITE", "software.omniatv.com", fxm::variables::Scope::Global}},
        QStringLiteral("Evening News"), [&](const char *file) {
            QSvgRenderer renderer(icons + QLatin1Char('/') + QString::fromLatin1(file));
            QPixmap pixmap(32, 32);
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            renderer.render(&painter);
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(pixmap.rect(), text);
            painter.end();
            return QIcon(pixmap);
        });
    dialog.show();
    dialog.table()->selectRow(1);
    QApplication::processEvents();
    require(dialog.grab().save(path), "Screenshot");
}

int main(int argc, char **argv)
{
    using namespace fxm::variables;
    using Link = fxm::variables::Link;
    using OnAir = fxm::variables::OnAir;
    QApplication app(argc, argv);
    Store &store = Store::instance();

    // A collection variable overrides a global one with the same name.
    store.set_all({{"HOST", "Global host", Scope::Global}, {"host", "Local host"}});
    require(store.expand("{!HOST!}") == "Local host", "Collection variables override globals");
    require(store.all().size() == 2 && store.effective().size() == 1, "Both scopes are kept");

    // Every collection has its own file; globals are untouched by a switch.
    QTemporaryDir dir;
    require(dir.isValid(), "Temporary directory");
    const QString first = dir.filePath(QStringLiteral("v/first.json"));
    const QString second = dir.filePath(QStringLiteral("v/second.json"));
    load_collection(first);
    require(store.expand("{!HOST!}") == "Global host", "A new collection starts empty");
    store.set_table(Scope::Collection, {{"GUEST", "Nikos"}});
    require(save_collection(), "The collection file is saved");
    load_collection(second);
    require(!store.lookup("GUEST", nullptr), "Variables do not leak into another collection");
    require(store.lookup("HOST", nullptr), "Globals stay available");
    load_collection(first);
    require(store.expand("{!GUEST!}") == "Nikos", "Switching back restores the variables");

    // A damaged file is never silently destroyed.
    QFile damaged(second);
    require(damaged.open(QIODevice::WriteOnly) && damaged.write("{broken") > 0, "Damage a file");
    damaged.close();
    load_collection(second);
    require(!store.lookup("GUEST", nullptr), "A damaged collection does not inherit variables");
    store.set_table(Scope::Collection, {{"NEW", "1"}});
    require(save_collection(), "A damaged file can be replaced");
    require(!QDir(dir.filePath(QStringLiteral("v")))
                 .entryList({QStringLiteral("second.json.damaged-*")}).isEmpty(),
            "after it is backed up");

    // Export and import round trip.
    VariablesDialog dialog({{"GUEST", "Nikos & Maria"},
                            {"CHANNEL", "OmniaTV", Scope::Global},
                            {"Τίτλος", "Βραδινό δελτίο"},
                            {"GUEST", "Fallback guest", Scope::Global}},
                           QStringLiteral("Evening News"));
    std::vector<Variable> exported;
    require(parse_document(dialog.export_data(VariablesDialog::Filter::All),
                           Scope::Collection, &exported) && exported.size() == 4,
            "All variables are exported");
    require(exported[1].scope == Scope::Global && exported[2].name == "Τίτλος",
            "Scope and Greek names survive export");
    require(parse_document(dialog.export_data(VariablesDialog::Filter::Collection),
                           Scope::Collection, &exported) && exported.size() == 2,
            "One scope can be exported");
    require(!parse_document("{\"titles\":[]}", Scope::Collection, &exported),
            "Foreign JSON is rejected");
    require(parse_document("[{\"name\":\"A\",\"value\":\"b\"},{\"name\":\"{\"}]",
                           Scope::Global, &exported) &&
                exported.size() == 1 && exported[0].scope == Scope::Global,
            "A bare array is accepted and bad names are skipped");

    // Links and on-air behaviour survive editing and export.
    Link link;
    link.source_id = "scores";
    link.field_path = "points";
    link.row_variable = "GUEST";
    link.table_path = "$rows";
    link.key_column = "team";
    dialog.set_link(0, link);
    dialog.set_default_on_air(OnAir::Recue);
    require(dialog.default_on_air() == OnAir::Recue && dialog.variables()[0].link == link,
            "A link is kept");
    require(parse_document(dialog.export_data(VariablesDialog::Filter::All),
                           Scope::Collection, &exported) &&
                exported.size() == 4 && exported[0].link == link,
            "A link survives export");
    Variable immediate{"NOW", "x"};
    immediate.on_air = OnAir::Immediate;
    require(parse_document(to_document({immediate}), Scope::Collection, &exported) &&
                exported[0].on_air == OnAir::Immediate,
            "On-air behaviour survives export");
    dialog.set_link(0, Link());

    auto result = dialog.import_variables({{"guest", "Imported"}, {"EXTRA", "x"}}, false);
    require(result.added == 1 && result.kept == 1, "Existing values can be kept");
    result = dialog.import_variables({{"guest", "Imported"}}, true);
    require(result.replaced == 1 && dialog.variables()[0].value == "Imported",
            "Existing values can be replaced");

    // Filtering, editing and validation.
    dialog.set_filter(VariablesDialog::Filter::Global);
    require(dialog.table()->rowCount() == 2, "The scope filter applies");
    dialog.set_filter(VariablesDialog::Filter::All);
    dialog.set_search(QStringLiteral("omnia"));
    require(dialog.table()->rowCount() == 1, "Search matches values");
    dialog.table()->item(0, VariablesDialog::NameColumn)->setText(QStringLiteral("bad{name"));
    require(!dialog.can_save(), "An invalid name blocks saving");
    dialog.table()->item(0, VariablesDialog::NameColumn)->setText(QStringLiteral("CHANNEL"));
    require(dialog.can_save(), "Fixing it allows saving");
    dialog.set_search(QString());
    dialog.table()->selectRow(0);
    dialog.duplicate_selected();
    require(dialog.variables().back().name == "GUEST 2" && dialog.can_save(),
            "Duplicates get a free name");
    dialog.remove_selected();
    require(dialog.variables().size() == 5, "Selected rows are removed");
    dialog.table()->selectRow(1);
    dialog.set_selected_scope(Scope::Collection);
    require(dialog.variables()[1].scope == Scope::Collection, "The scope can be changed");
    dialog.set_selected_scope(Scope::Global);
    dialog.table()->selectRow(0);
    dialog.set_selected_scope(Scope::Global);
    require(!dialog.can_save(), "Two globals with one name block saving");

    if (argc > 2)
        screenshot(app, QString::fromLocal8Bit(argv[1]), QString::fromLocal8Bit(argv[2]));
    return 0;
}
