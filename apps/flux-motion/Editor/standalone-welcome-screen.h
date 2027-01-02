#pragma once

#include <QMainWindow>
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QResizeEvent;
class QStackedWidget;

namespace fxm::editor {

struct WelcomeProject {
    QString id;
    QString name;
    QString detail;
    QString full_path;
    QDateTime last_opened;
    QByteArray thumbnail_png_base64;
};

/* What the program opens with, as Flux Vision's: the projects that were open
 * last and the ways to another. It is a child of the standalone shell and
 * covers its workspace. */
class StandaloneWelcomeScreen final : public QWidget {
public:
    explicit StandaloneWelcomeScreen(QWidget *parent = nullptr);

    void setProjects(std::vector<WelcomeProject> projects);
    void setCreateProjectHandler(std::function<void()> handler);
    void setOpenProjectHandler(std::function<void(const QString &)> handler);
    void setSettingsHandler(std::function<void()> handler);

    static void recordProjectOpened(const QString &project_path,
                                    const QString &project_name = {},
                                    const QByteArray &thumbnail_png_base64 = {});

private:
    void rebuildProjectList();
    void openProject(const QListWidgetItem *item);

    std::vector<WelcomeProject> projects_;
    std::function<void()> create_project_handler_;
    std::function<void(const QString &)> open_project_handler_;
    std::function<void()> settings_handler_;
    bool opening_ = false;

    QLabel *empty_label_ = nullptr;
    QLineEdit *search_edit_ = nullptr;
    QListWidget *project_list_ = nullptr;
};

class StandaloneApplicationWindow final : public QMainWindow {
public:
    explicit StandaloneApplicationWindow(QWidget *parent = nullptr);

    void showHome(QWidget *home);
    void showEditor(QWidget *editor, const QString &project_name);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void layoutWelcomePopup();
    void restoreWindowPlacement();
    void saveWindowPlacement() const;

    QStackedWidget *pages_ = nullptr;
    QWidget *home_backdrop_ = nullptr;
    QWidget *home_ = nullptr;
    QWidget *editor_ = nullptr;
};

} // namespace fxm::editor
