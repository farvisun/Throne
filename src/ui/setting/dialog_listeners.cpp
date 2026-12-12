#include "include/ui/setting/dialog_listeners.h"

#include "include/ui/setting/dialog_dev_proxy.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "include/configs/common/Outbound.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ListenersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/services/ListenerService.h"
#include "include/ui/setting/ThemeManager.hpp"

namespace {
    enum Column { ColEnabled, ColName, ColAddress, ColTarget, ColAuth, ColCount };

    QString targetName(int profileID) {
        if (profileID < 0) return {};
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
        if (profile == nullptr || profile->outbound == nullptr) return {};
        return profile->outbound->DisplayTypeAndName();
    }

    // The first port above the main mixed inbound that no listener or Throne inbound takes.
    int suggestPort() {
        const auto &settings = *Configs::dataManager->settingsRepo;
        QSet<int> used{settings.inbound_socks_port, settings.core_dns_in_port};
        for (const auto &listener : Configs::dataManager->listenersRepo->GetAllListeners()) used << listener->port;
        int port = std::max(settings.inbound_socks_port, 1024) + 1;
        while (used.contains(port) && port < 65535) port++;
        return port;
    }
} // namespace

// ------------------------------------------------------------------ list

DialogListeners::DialogListeners(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Listeners"));
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(820, 460);

    auto *layout = new QVBoxLayout(this);

    auto *intro = new QLabel(tr("Each listener is a local SOCKS and HTTP proxy port of its own. Routing rules still apply to "
                                "its traffic; what they would send to the proxy, and everything they leave unmatched, goes "
                                "through the listener's profile instead of the started one. Listeners run while Throne is connected."),
                             this);
    intro->setWordWrap(true);
    // Secondary text: the table below is what the dialog is about.
    auto introPalette = intro->palette();
    introPalette.setColor(QPalette::WindowText, themeManager()->tokens.muted);
    intro->setPalette(introPalette);
    layout->addWidget(intro);
    layout->addSpacing(4);

    stack = new QStackedWidget(this);

    auto *empty = new QWidget(stack);
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->addStretch();
    auto *emptyTitle = new QLabel(tr("No listeners yet"), empty);
    auto titleFont = emptyTitle->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.2);
    emptyTitle->setFont(titleFont);
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyText = new QLabel(tr("Add one to open another proxy port, for example 8899, that goes through a profile you pick."), empty);
    emptyText->setAlignment(Qt::AlignCenter);
    emptyText->setWordWrap(true);
    auto *emptyAdd = new QPushButton(tr("Add listener"), empty);
    connect(emptyAdd, &QPushButton::clicked, this, &DialogListeners::add);
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyText);
    emptyLayout->addWidget(emptyAdd, 0, Qt::AlignCenter);
    emptyLayout->addStretch();
    stack->addWidget(empty);

    table = new QTableWidget(0, ColCount, stack);
    table->setHorizontalHeaderLabels({tr("On"), tr("Name"), tr("Address"), tr("Goes through"), tr("Login")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 12);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->horizontalHeader()->setSectionResizeMode(ColEnabled, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(ColAddress, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(ColTarget, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(ColAuth, QHeaderView::ResizeToContents);
    stack->addWidget(table);
    // The list with its actions in a column beside it, as in the system's own list editors.
    auto *content = new QHBoxLayout();
    content->addWidget(stack, 1);
    layout->addLayout(content, 1);

    connect(table, &QTableWidget::itemSelectionChanged, this, &DialogListeners::updateButtons);
    connect(table, &QTableWidget::cellDoubleClicked, this, [this](int, int column) {
        if (column != ColEnabled) edit(selected());
    });
    connect(table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (filling || item->column() != ColEnabled) return;
        const int row = item->row();
        if (row < 0 || row >= listeners.size()) return;
        setEnabled(listeners[row], item->checkState() == Qt::Checked);
    });

    auto *buttons = new QVBoxLayout();
    auto *addButton = new QPushButton(tr("Add"), this);
    editButton = new QPushButton(tr("Edit"), this);
    duplicateButton = new QPushButton(tr("Duplicate"), this);
    deleteButton = new QPushButton(tr("Delete"), this);
    copyButton = new QPushButton(tr("Copy proxy URL"), this);
    upButton = new QPushButton(tr("Move up"), this);
    downButton = new QPushButton(tr("Move down"), this);
    for (auto *button : {addButton, editButton, duplicateButton, deleteButton}) buttons->addWidget(button);
    buttons->addSpacing(12);
    buttons->addWidget(copyButton);
    buttons->addStretch();
    buttons->addWidget(upButton);
    buttons->addWidget(downButton);
    content->addLayout(buttons);

    auto *copyMenu = new QMenu(copyButton);
    copyMenu->addAction(tr("SOCKS5 URL"), this, [this] {
        if (const auto listener = selected()) QApplication::clipboard()->setText(listener->ProxyUrl(QStringLiteral("socks5")));
    });
    copyMenu->addAction(tr("HTTP URL"), this, [this] {
        if (const auto listener = selected()) QApplication::clipboard()->setText(listener->ProxyUrl(QStringLiteral("http")));
    });
    copyMenu->addSeparator();
    auto *terminalMenu = copyMenu->addMenu(tr("For a terminal"));
    connect(terminalMenu, &QMenu::aboutToShow, this, [this, terminalMenu] {
        QList<ProxyEndpoints::Endpoint> chosen;
        if (const auto listener = selected()) chosen << ProxyEndpoints::FromListener(*listener);
        FillTerminalProxyMenu(terminalMenu, chosen);
    });
    copyButton->setMenu(copyMenu);

    connect(addButton, &QPushButton::clicked, this, &DialogListeners::add);
    connect(editButton, &QPushButton::clicked, this, [this] { edit(selected()); });
    connect(duplicateButton, &QPushButton::clicked, this, &DialogListeners::duplicate);
    connect(deleteButton, &QPushButton::clicked, this, &DialogListeners::remove);
    connect(upButton, &QPushButton::clicked, this, [this] { move(-1); });
    connect(downButton, &QPushButton::clicked, this, [this] { move(1); });

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    startOnlyButton = close->addButton(tr("Start listeners only"), QDialogButtonBox::ActionRole);
    startOnlyButton->setToolTip(tr("Runs the listeners without connecting a proxy profile: everything else, the main port "
                                   "included, goes out directly through the \"%1\" profile.")
                                    .arg(QString::fromLatin1(Engine::ListenerService::kListenersOnlyProfileName)));
    connect(startOnlyButton, &QPushButton::clicked, this, &DialogListeners::startListenersOnly);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(close);
    if (auto *engine = Engine::host()) connect(engine, &Engine::EngineControl::connectionStateChanged, this, &DialogListeners::updateButtons);

    connect(Engine::EngineEvents::instance(), &Engine::EngineEvents::listenersChanged, this, &DialogListeners::reload);
    connect(Engine::EngineEvents::instance(), &Engine::EngineEvents::profilesRemoved, this, &DialogListeners::reload);
    reload();
}

void DialogListeners::reload() {
    const auto keep = selected();
    listeners = Configs::dataManager->listenersRepo->GetAllListeners();
    filling = true;
    table->setRowCount(static_cast<int>(listeners.size()));
    int selectRow = -1;
    for (int row = 0; row < listeners.size(); row++) {
        const auto &listener = listeners[row];
        auto *enabled = new QTableWidgetItem();
        enabled->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        enabled->setCheckState(listener->enabled ? Qt::Checked : Qt::Unchecked);
        table->setItem(row, ColEnabled, enabled);
        table->setItem(row, ColName, new QTableWidgetItem(listener->DisplayName()));
        table->setItem(row, ColAddress, new QTableWidgetItem(QStringLiteral("%1:%2").arg(listener->listen).arg(listener->port)));
        const auto target = targetName(listener->targetID);
        auto *targetItem = new QTableWidgetItem(target.isEmpty() ? tr("Missing profile, pick another") : target);
        if (target.isEmpty()) targetItem->setForeground(palette().color(QPalette::PlaceholderText));
        table->setItem(row, ColTarget, targetItem);
        auto *auth = new QTableWidgetItem(listener->HasAuth() ? listener->username : QStringLiteral("\u2014"));
        if (!listener->HasAuth()) {
            auth->setForeground(themeManager()->tokens.muted);
            auth->setToolTip(tr("No login: anyone who can reach the port can use it."));
        }
        table->setItem(row, ColAuth, auth);
        if (keep != nullptr && keep->id == listener->id) selectRow = row;
    }
    filling = false;
    stack->setCurrentIndex(listeners.isEmpty() ? 0 : 1);
    if (selectRow >= 0) table->selectRow(selectRow);
    updateButtons();
}

std::shared_ptr<Configs::Listener> DialogListeners::selected() const {
    if (table == nullptr) return nullptr;
    const auto rows = table->selectionModel()->selectedRows();
    if (rows.isEmpty()) return nullptr;
    const int row = rows.first().row();
    return row >= 0 && row < listeners.size() ? listeners[row] : nullptr;
}

void DialogListeners::updateButtons() {
    const auto current = selected();
    const int row = current != nullptr ? static_cast<int>(listeners.indexOf(current)) : -1;
    for (auto *button : {editButton, duplicateButton, deleteButton, copyButton}) button->setEnabled(current != nullptr);
    auto *engine = Engine::host();
    const bool idle = engine != nullptr && engine->connectionState() == Engine::ConnectionState::Idle;
    bool anyEnabled = false;
    for (const auto &listener : listeners) anyEnabled = anyEnabled || listener->enabled;
    if (startOnlyButton != nullptr) startOnlyButton->setEnabled(idle && anyEnabled);
    upButton->setEnabled(row > 0);
    downButton->setEnabled(row >= 0 && row < listeners.size() - 1);
}

void DialogListeners::startListenersOnly() {
    if (const auto error = Engine::ListenerService::StartListenersOnly()) QMessageBox::warning(this, tr("Listeners"), error->message);
}

void DialogListeners::add() {
    auto listener = std::make_shared<Configs::Listener>();
    listener->port = suggestPort();
    edit(listener);
}

void DialogListeners::edit(const std::shared_ptr<Configs::Listener> &listener) {
    if (listener == nullptr) return;
    // The editor works on a copy, so Cancel leaves the stored one untouched.
    DialogEditListener editor(this, std::make_shared<Configs::Listener>(*listener));
    editor.exec();
}

void DialogListeners::duplicate() {
    const auto current = selected();
    if (current == nullptr) return;
    auto copy = std::make_shared<Configs::Listener>(*current);
    copy->id = -1;
    copy->name = current->name.isEmpty() ? QString() : tr("%1 (copy)").arg(current->name);
    copy->port = suggestPort();
    edit(copy);
}

void DialogListeners::remove() {
    const auto current = selected();
    if (current == nullptr) return;
    const auto answer = QMessageBox::question(this, tr("Delete listener"), tr("Delete listener \"%1\"?").arg(current->DisplayName()));
    if (answer != QMessageBox::Yes) return;
    if (const auto error = Engine::ListenerService::Delete(current->id)) QMessageBox::warning(this, tr("Listeners"), error->message);
}

void DialogListeners::move(int delta) {
    const auto current = selected();
    if (current == nullptr) return;
    const int from = static_cast<int>(listeners.indexOf(current));
    const int to = from + delta;
    if (from < 0 || to < 0 || to >= listeners.size()) return;
    QList<int> ids;
    for (const auto &listener : listeners) ids << listener->id;
    ids.move(from, to);
    Engine::ListenerService::Reorder(ids);
}

void DialogListeners::setEnabled(const std::shared_ptr<Configs::Listener> &listener, bool enabled) {
    auto changed = std::make_shared<Configs::Listener>(*listener);
    changed->enabled = enabled;
    // Turning one off never fails; turning one on is checked like a save.
    if (const auto error = Engine::ListenerService::Save(changed)) {
        QMessageBox::warning(this, tr("Listeners"), error->message);
        reload();
    }
}

// ------------------------------------------------------------------ editor

DialogEditListener::DialogEditListener(QWidget *parent, const std::shared_ptr<Configs::Listener> &listener)
    : QDialog(parent), listener(listener) {
    setWindowTitle(listener->id < 0 ? tr("Add listener") : tr("Edit listener"));
    setMinimumWidth(440);

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout();

    nameEdit = new QLineEdit(listener->name, this);
    nameEdit->setPlaceholderText(tr("Optional, for example Work"));
    form->addRow(tr("Name"), nameEdit);

    enabledCheck = new QCheckBox(tr("Enabled"), this);
    enabledCheck->setChecked(listener->enabled);
    form->addRow(QString(), enabledCheck);

    listenCombo = new QComboBox(this);
    listenCombo->setEditable(true);
    listenCombo->addItem(tr("This device only (127.0.0.1)"), QStringLiteral("127.0.0.1"));
    listenCombo->addItem(tr("Local network too (0.0.0.0)"), QStringLiteral("0.0.0.0"));
    if (const int index = listenCombo->findData(listener->listen); index >= 0) {
        listenCombo->setCurrentIndex(index);
    } else {
        listenCombo->setEditText(listener->listen);
    }
    form->addRow(tr("Listen on"), listenCombo);

    portSpin = new QSpinBox(this);
    portSpin->setRange(1, 65535);
    portSpin->setValue(listener->port > 0 ? listener->port : 1);
    form->addRow(tr("Port"), portSpin);

    targetCombo = new QComboBox(this);
    targetCombo->setEditable(true);
    targetCombo->setInsertPolicy(QComboBox::NoInsert);
    targetCombo->setMinimumContentsLength(28);
    fillTargets();
    form->addRow(tr("Goes through"), targetCombo);

    userEdit = new QLineEdit(listener->username, this);
    userEdit->setPlaceholderText(tr("Optional"));
    form->addRow(tr("Username"), userEdit);
    passEdit = new QLineEdit(listener->password, this);
    passEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    passEdit->setPlaceholderText(tr("Optional"));
    form->addRow(tr("Password"), passEdit);

    layout->addLayout(form);

    problemLabel = new QLabel(this);
    problemLabel->setWordWrap(true);
    auto problemPalette = problemLabel->palette();
    problemPalette.setColor(QPalette::WindowText, QColor(0xd9, 0x48, 0x3b));
    problemLabel->setPalette(problemPalette);
    layout->addWidget(problemLabel);

    auto *hint = new QLabel(tr("Clients use it as a SOCKS4/5 or HTTP proxy; HTTPS sites work through HTTP CONNECT."), this);
    hint->setWordWrap(true);
    hint->setForegroundRole(QPalette::PlaceholderText);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    okButton = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &DialogEditListener::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(listenCombo, &QComboBox::currentTextChanged, this, &DialogEditListener::validate);
    connect(portSpin, &QSpinBox::valueChanged, this, &DialogEditListener::validate);
    connect(targetCombo, &QComboBox::currentIndexChanged, this, &DialogEditListener::validate);
    connect(targetCombo, &QComboBox::editTextChanged, this, &DialogEditListener::validate);
    connect(userEdit, &QLineEdit::textChanged, this, &DialogEditListener::validate);
    connect(passEdit, &QLineEdit::textChanged, this, &DialogEditListener::validate);
    validate();
}

void DialogEditListener::fillTargets() {
    targetCombo->clear();
    QStringList names;
    for (const int gid : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr) continue;
        for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
            if (profile == nullptr || profile->outbound == nullptr) continue;
            const auto label = QStringLiteral("%1 › %2").arg(group->name, profile->outbound->DisplayTypeAndName());
            targetCombo->addItem(label, profile->id);
            names << label;
        }
    }
    auto *completer = new QCompleter(names, targetCombo);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    targetCombo->setCompleter(completer);
    const int index = targetCombo->findData(listener->targetID);
    targetCombo->setCurrentIndex(index);
    if (index < 0) targetCombo->setEditText({});
    targetCombo->lineEdit()->setPlaceholderText(tr("Type to search profiles"));
}

Configs::Listener DialogEditListener::draft() const {
    Configs::Listener result = *listener;
    result.name = nameEdit->text().trimmed();
    result.enabled = enabledCheck->isChecked();
    const int listenIndex = listenCombo->findText(listenCombo->currentText());
    result.listen = listenIndex >= 0 ? listenCombo->itemData(listenIndex).toString() : listenCombo->currentText().trimmed();
    result.port = portSpin->value();
    result.username = userEdit->text();
    result.password = passEdit->text();
    // Only a pick that matches an item counts, not half-typed search text.
    const int targetIndex = targetCombo->findText(targetCombo->currentText());
    result.targetID = targetIndex >= 0 ? targetCombo->itemData(targetIndex).toInt() : -1;
    return result;
}

void DialogEditListener::validate() {
    const auto problem = Engine::ListenerService::Problem(draft());
    problemLabel->setText(problem);
    problemLabel->setVisible(!problem.isEmpty());
    okButton->setEnabled(problem.isEmpty());
}

void DialogEditListener::accept() {
    *listener = draft();
    if (const auto error = Engine::ListenerService::Save(listener)) {
        problemLabel->setText(error->message);
        problemLabel->setVisible(true);
        return;
    }
    QDialog::accept();
}
