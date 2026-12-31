#pragma once

/* A web page inside the interface (a browser dock: chat, a control page),
 * drawn by the WebView2 runtime in a window of its own that is a child of the
 * window the item is in and follows the item's place in it. Being a window, it
 * is over whatever the interface draws there: `covered` puts it away while a
 * menu or a dialog is in front. */

#include <QQuickItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>

class WebDockItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString url READ url WRITE setUrl NOTIFY urlChanged)
    /* Sign-ins are kept by profile: each account has its own; empty is the
     * one the browser docks share. */
    Q_PROPERTY(QString profile READ profile WRITE setProfile NOTIFY urlChanged)
    /* "dark" or "light": what the page is asked to look like; "" leaves it
     * to the page. */
    Q_PROPERTY(QString colorScheme READ colorScheme WRITE setColorScheme NOTIFY urlChanged)
    Q_PROPERTY(bool covered READ covered WRITE setCovered NOTIFY coveredChanged)
    /* A sign-in's answer: the page at this address is not opened, arrived()
     * gives its whole address instead. "" for none. */
    Q_PROPERTY(QString stopAt READ stopAt WRITE setStopAt NOTIFY urlChanged)
    /* Why there is no page; "" while there is one. */
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    explicit WebDockItem(QQuickItem *parent = nullptr);
    ~WebDockItem() override;

    QString url() const { return m_url; }
    void setUrl(const QString &url);
    QString profile() const { return m_profile; }
    void setProfile(const QString &profile);
    QString colorScheme() const { return m_scheme; }
    void setColorScheme(const QString &scheme);
    bool covered() const { return m_covered; }
    void setCovered(bool covered);
    QString stopAt() const { return m_stopAt; }
    void setStopAt(const QString &address);
    QString problem() const { return m_problem; }

    Q_INVOKABLE void reload();

signals:
    void urlChanged();
    void coveredChanged();
    void problemChanged();
    void arrived(const QString &address);

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct View;
    void follow();
    void open();
    void navigate();
    void watchAddress();
    void applyScheme(); /* then navigates */
    void setProblem(const QString &problem);

    QString m_url, m_problem, m_profile, m_scheme, m_stopAt;
    bool m_covered = false;
    std::shared_ptr<View> m_view; /* outlives the item while it is being made */
    QTimer m_timer;
};
