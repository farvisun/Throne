#pragma once

#include <QDialog>
#include <QHash>

#include "include/global/DevToolProxy.hpp"

class QCheckBox;
class QMenu;

// Fills menu with one submenu per endpoint (or the shells directly for a single one): each shell copies the lines that
// set the proxy variables; the last entries copy the lines that clear them.
void FillTerminalProxyMenu(QMenu *menu, const QList<ProxyEndpoints::Endpoint> &endpoints);
class QComboBox;
class QLabel;
class QPushButton;

// Tools > Developer tools proxy: points git, npm, pip and Docker at a Throne port, and undoes it.
class DialogDevProxy : public QDialog {
    Q_OBJECT

public:
    explicit DialogDevProxy(QWidget *parent = nullptr);

private:
    struct Row {
        QCheckBox *check = nullptr;
        QLabel *status = nullptr;
        DevToolProxy::Status last;
    };

    void refresh();
    void run(bool apply);
    void setBusy(bool busy, const QString &message = {});
    void showStatus(DevToolProxy::Tool tool, const DevToolProxy::Status &status);

    QComboBox *target = nullptr;
    QLabel *message = nullptr;
    QPushButton *applyButton = nullptr;
    QPushButton *undoButton = nullptr;
    QHash<DevToolProxy::Tool, Row> rows;
    QList<ProxyEndpoints::Endpoint> endpoints;
    bool busy = false;
};
