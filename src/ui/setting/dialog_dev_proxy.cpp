#include "include/ui/setting/dialog_dev_proxy.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCoreApplication>
#include <QMenu>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include "include/global/Utils.hpp"
#include "include/ui/setting/ThemeManager.hpp"

namespace {
    QLabel *mutedLabel(const QString &text, QWidget *parent) {
        auto *label = new QLabel(text, parent);
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        auto palette = label->palette();
        palette.setColor(QPalette::WindowText, themeManager()->tokens.muted);
        label->setPalette(palette);
        return label;
    }
} // namespace

void FillTerminalProxyMenu(QMenu *menu, const QList<ProxyEndpoints::Endpoint> &endpoints) {
    using ProxyEndpoints::Shell;
    menu->clear();
    const QList<Shell> shells = {Shell::Posix, Shell::Fish, Shell::PowerShell, Shell::Cmd};
    const auto addShells = [&shells](QMenu *into, const ProxyEndpoints::Endpoint &endpoint) {
        for (const auto shell : shells) {
            into->addAction(ProxyEndpoints::ShellName(shell), into,
                            [endpoint, shell] { QApplication::clipboard()->setText(ProxyEndpoints::SetSnippet(endpoint, shell)); });
        }
    };
    if (endpoints.isEmpty()) {
        menu->addAction(QCoreApplication::translate("DialogDevProxy", "No port: the main port is off and no listener is enabled"))->setEnabled(false);
    } else if (endpoints.size() == 1) {
        addShells(menu, endpoints.first());
    } else {
        for (const auto &endpoint : endpoints) {
            addShells(menu->addMenu(QStringLiteral("%1  (%2:%3)").arg(endpoint.label, endpoint.host).arg(endpoint.port)), endpoint);
        }
    }
    menu->addSeparator();
    auto *unset = menu->addMenu(QCoreApplication::translate("DialogDevProxy", "Clear proxy variables"));
    for (const auto shell : shells) {
        unset->addAction(ProxyEndpoints::ShellName(shell), unset, [shell] { QApplication::clipboard()->setText(ProxyEndpoints::UnsetSnippet(shell)); });
    }
}

DialogDevProxy::DialogDevProxy(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Developer tools proxy"));
    setAttribute(Qt::WA_DeleteOnClose);

    auto *layout = new QVBoxLayout(this);
    layout->setSpacing(10);
    layout->addWidget(mutedLabel(tr("Point developer tools at a Throne port. The settings they had are saved first, so Undo "
                                    "puts them back."),
                                 this));

    auto *targetRow = new QHBoxLayout;
    auto *targetLabel = new QLabel(tr("Proxy"), this);
    target = new QComboBox(this);
    targetLabel->setBuddy(target);
    endpoints = ProxyEndpoints::Available();
    for (const auto &endpoint : std::as_const(endpoints)) {
        target->addItem(QStringLiteral("%1  (%2:%3)").arg(endpoint.label, endpoint.host).arg(endpoint.port));
    }
    if (endpoints.isEmpty()) target->addItem(tr("No port: the main port is off and no listener is enabled"));
    targetRow->addWidget(targetLabel);
    targetRow->addWidget(target, 1);
    layout->addLayout(targetRow);

    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(2);
    int line = 0;
    for (const auto tool : DevToolProxy::AllTools()) {
        Row row;
        row.check = new QCheckBox(DevToolProxy::ToolName(tool), this);
        row.status = new QLabel(tr("Checking…"), this);
        row.status->setTextFormat(Qt::PlainText);
        grid->addWidget(row.check, line, 0);
        grid->addWidget(row.status, line, 1);
        auto *note = mutedLabel(DevToolProxy::ToolNote(tool), this);
        grid->addWidget(note, line + 1, 0, 1, 2);
        grid->setRowMinimumHeight(line + 2, 6);
        line += 3;
        rows.insert(tool, row);
    }
    grid->setColumnStretch(1, 1);
    layout->addLayout(grid);

    message = mutedLabel(QString(), this);
    layout->addWidget(message);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    applyButton = buttons->addButton(tr("Apply"), QDialogButtonBox::ActionRole);
    undoButton = buttons->addButton(tr("Undo"), QDialogButtonBox::ActionRole);
    applyButton->setToolTip(tr("Point the checked tools at the selected port."));
    undoButton->setToolTip(tr("Put back what the checked tools had before Apply."));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(applyButton, &QPushButton::clicked, this, [this] { run(true); });
    connect(undoButton, &QPushButton::clicked, this, [this] { run(false); });
    connect(target, &QComboBox::currentIndexChanged, this, [this] {
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) showStatus(it.key(), it->last);
    });

    resize(560, sizeHint().height());
    refresh();
}

void DialogDevProxy::setBusy(bool on, const QString &text) {
    busy = on;
    applyButton->setEnabled(!on && !endpoints.isEmpty());
    undoButton->setEnabled(!on);
    target->setEnabled(!on);
    for (auto &row : rows) row.check->setEnabled(!on && row.last.available);
    if (!text.isNull()) message->setText(text);
}

void DialogDevProxy::refresh() {
    setBusy(true);
    QPointer<DialogDevProxy> self(this);
    runOnNewThread([self] {
        QHash<DevToolProxy::Tool, DevToolProxy::Status> found;
        for (const auto tool : DevToolProxy::AllTools()) found.insert(tool, DevToolProxy::Probe(tool));
        runOnUiThread([self, found] {
            if (self == nullptr) return;
            for (auto it = found.cbegin(); it != found.cend(); ++it) self->showStatus(it.key(), it.value());
            self->setBusy(false);
        });
    });
}

void DialogDevProxy::showStatus(DevToolProxy::Tool tool, const DevToolProxy::Status &status) {
    auto &row = rows[tool];
    row.last = status;
    const auto &tokens = themeManager()->tokens;
    QString text;
    QColor colour = tokens.muted;
    if (!status.available) {
        text = tr("Not found");
        row.check->setChecked(false);
    } else if (status.proxy.isEmpty()) {
        text = tr("No proxy");
    } else {
        QString via;
        for (const auto &endpoint : std::as_const(endpoints)) {
            if (DevToolProxy::ProxyFor(tool, endpoint) == status.proxy) via = endpoint.label;
        }
        if (!via.isEmpty()) {
            text = tr("Throne · %1").arg(via);
            colour = tokens.success;
        } else {
            text = tr("Other proxy: %1").arg(DevToolProxy::MaskCredentials(status.proxy));
            colour = tokens.warning;
        }
    }
    if (status.backedUp) text += tr(" · Undo restores the earlier setting");
    row.status->setText(text);
    auto palette = row.status->palette();
    palette.setColor(QPalette::WindowText, colour);
    row.status->setPalette(palette);
    row.check->setEnabled(status.available && !busy);
}

void DialogDevProxy::run(bool apply) {
    QList<DevToolProxy::Tool> tools;
    for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
        if (it->check->isChecked() && it->last.available) tools << it.key();
    }
    if (tools.isEmpty()) {
        message->setText(tr("Check the tools to change first."));
        return;
    }
    const int index = target->currentIndex();
    if (apply && (index < 0 || index >= endpoints.size())) return;
    const auto endpoint = apply ? endpoints.at(index) : ProxyEndpoints::Endpoint{};
    setBusy(true, apply ? tr("Applying…") : tr("Restoring…"));
    QPointer<DialogDevProxy> self(this);
    runOnNewThread([self, tools, apply, endpoint] {
        QStringList problems;
        for (const auto tool : tools) {
            QString error;
            const bool ok = apply ? DevToolProxy::Apply(tool, endpoint, &error) : DevToolProxy::Undo(tool, &error);
            if (!ok) problems << QStringLiteral("%1: %2").arg(DevToolProxy::ToolName(tool), error);
        }
        runOnUiThread([self, problems, apply] {
            if (self == nullptr) return;
            self->message->setText(problems.isEmpty() ? (apply ? tr("Done. New terminals and builds use the proxy.") : tr("Restored."))
                                                      : problems.join(u'\n'));
            self->refresh();
        });
    });
}
