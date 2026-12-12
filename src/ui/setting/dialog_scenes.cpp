#include "include/ui/setting/dialog_scenes.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ListenersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ScenesRepo.h"
#include "include/engine/services/SceneService.h"
#include "include/ui/setting/ThemeManager.hpp"

namespace {
    enum Column { ColName, ColSummary, ColCount };

    void setMuted(QLabel *label) {
        auto palette = label->palette();
        palette.setColor(QPalette::WindowText, themeManager()->tokens.muted);
        label->setPalette(palette);
    }

    void fillToggle(QComboBox *combo, Configs::Scene::Toggle value) {
        combo->addItem(QCoreApplication::translate("DialogEditScene", "Leave as it is"), static_cast<int>(Configs::Scene::Toggle::Keep));
        combo->addItem(QCoreApplication::translate("DialogEditScene", "On"), static_cast<int>(Configs::Scene::Toggle::On));
        combo->addItem(QCoreApplication::translate("DialogEditScene", "Off"), static_cast<int>(Configs::Scene::Toggle::Off));
        combo->setCurrentIndex(std::max(0, combo->findData(static_cast<int>(value))));
    }

    Configs::Scene::Toggle toggleOf(const QComboBox *combo) {
        return static_cast<Configs::Scene::Toggle>(combo->currentData().toInt());
    }
} // namespace

// ------------------------------------------------------------------ list

DialogScenes::DialogScenes(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Scenes"));
    resize(780, 420);

    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("A scene switches several things in one step: the profile that runs, the routing profile, Tun, "
                                "the system proxy and which listeners are on. Apply one here, from the Scenes menu or the tray, "
                                "or give it a hotkey."),
                             this);
    intro->setWordWrap(true);
    setMuted(intro);
    layout->addWidget(intro);
    layout->addSpacing(4);

    stack = new QStackedWidget(this);
    auto *empty = new QWidget(stack);
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->addStretch();
    auto *emptyTitle = new QLabel(tr("No scenes yet"), empty);
    auto titleFont = emptyTitle->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.2);
    emptyTitle->setFont(titleFont);
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyText = new QLabel(tr("Set things up the way you want them, for example at the office, then save that as a scene."), empty);
    emptyText->setAlignment(Qt::AlignCenter);
    emptyText->setWordWrap(true);
    auto *emptyCapture = new QPushButton(tr("Save current setup"), empty);
    connect(emptyCapture, &QPushButton::clicked, this, [this] { add(Engine::SceneService::Capture()); });
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyText);
    emptyLayout->addWidget(emptyCapture, 0, Qt::AlignCenter);
    emptyLayout->addStretch();
    stack->addWidget(empty);

    table = new QTableWidget(0, ColCount, stack);
    table->setHorizontalHeaderLabels({tr("Name"), tr("What it does")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 12);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->horizontalHeader()->setSectionResizeMode(ColName, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(ColSummary, QHeaderView::Stretch);
    stack->addWidget(table);

    auto *content = new QHBoxLayout();
    content->addWidget(stack, 1);
    auto *buttons = new QVBoxLayout();
    applyButton = new QPushButton(tr("Apply"), this);
    applyButton->setDefault(true);
    auto *addButton = new QPushButton(tr("Add"), this);
    auto *captureButton = new QPushButton(tr("Save current setup"), this);
    captureButton->setToolTip(tr("A new scene with the running profile, routing profile, Tun, system proxy and listeners as they are now."));
    editButton = new QPushButton(tr("Edit"), this);
    duplicateButton = new QPushButton(tr("Duplicate"), this);
    deleteButton = new QPushButton(tr("Delete"), this);
    upButton = new QPushButton(tr("Move up"), this);
    downButton = new QPushButton(tr("Move down"), this);
    buttons->addWidget(applyButton);
    buttons->addSpacing(12);
    for (auto *button : {addButton, captureButton, editButton, duplicateButton, deleteButton}) buttons->addWidget(button);
    buttons->addSpacing(12);
    buttons->addWidget(upButton);
    buttons->addWidget(downButton);
    buttons->addStretch();
    content->addLayout(buttons);
    layout->addLayout(content, 1);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(close);

    connect(table, &QTableWidget::currentCellChanged, this, &DialogScenes::updateButtons);
    connect(table, &QTableWidget::cellDoubleClicked, this, [this] { edit(selected()); });
    connect(applyButton, &QPushButton::clicked, this, &DialogScenes::apply);
    connect(addButton, &QPushButton::clicked, this, [this] { add(Configs::Scene{}); });
    connect(captureButton, &QPushButton::clicked, this, [this] { add(Engine::SceneService::Capture()); });
    connect(editButton, &QPushButton::clicked, this, [this] { edit(selected()); });
    connect(duplicateButton, &QPushButton::clicked, this, &DialogScenes::duplicate);
    connect(deleteButton, &QPushButton::clicked, this, &DialogScenes::remove);
    connect(upButton, &QPushButton::clicked, this, [this] { move(-1); });
    connect(downButton, &QPushButton::clicked, this, [this] { move(1); });

    reload();
}

void DialogScenes::reload() {
    const auto keep = selected();
    const int keepId = keep != nullptr ? keep->id : -1;
    scenes = Configs::dataManager->scenesRepo->GetAllScenes();
    const int active = Configs::dataManager->settingsRepo->active_scene_id;
    table->setRowCount(static_cast<int>(scenes.size()));
    // The kept selection, else the scene applied last, else the first.
    int selectRow = scenes.isEmpty() ? -1 : 0;
    int activeRow = -1;
    for (int row = 0; row < scenes.size(); ++row) {
        const auto &scene = scenes[row];
        auto *name = new QTableWidgetItem(scene->id == active ? tr("%1 (applied last)").arg(scene->name) : scene->name);
        auto font = name->font();
        font.setBold(scene->id == active);
        name->setFont(font);
        table->setItem(row, ColName, name);
        const auto problem = Engine::SceneService::Problem(*scene);
        auto *summary = new QTableWidgetItem(problem.isEmpty() ? Engine::SceneService::Summary(*scene) : problem);
        summary->setToolTip(summary->text());
        if (!problem.isEmpty()) summary->setForeground(themeManager()->tokens.warning);
        table->setItem(row, ColSummary, summary);
        if (scene->id == active) activeRow = row;
        if (scene->id == keepId) selectRow = row;
    }
    if (keepId < 0 && activeRow >= 0) selectRow = activeRow;
    stack->setCurrentIndex(scenes.isEmpty() ? 0 : 1);
    if (selectRow >= 0) table->setCurrentCell(selectRow, ColName);
    updateButtons();
}

std::shared_ptr<Configs::Scene> DialogScenes::selected() const {
    const int row = table->currentRow();
    return row >= 0 && row < scenes.size() ? scenes[row] : nullptr;
}

void DialogScenes::updateButtons() {
    const auto current = selected();
    for (auto *button : {applyButton, editButton, duplicateButton, deleteButton}) button->setEnabled(current != nullptr);
    const int row = table->currentRow();
    upButton->setEnabled(current != nullptr && row > 0);
    downButton->setEnabled(current != nullptr && row < scenes.size() - 1);
}

void DialogScenes::add(const Configs::Scene &start) {
    auto scene = std::make_shared<Configs::Scene>(start);
    scene->id = -1;
    edit(scene);
}

void DialogScenes::edit(const std::shared_ptr<Configs::Scene> &scene) {
    if (scene == nullptr) return;
    // The editor works on a copy, so Cancel leaves the stored one untouched.
    auto copy = std::make_shared<Configs::Scene>(*scene);
    DialogEditScene editor(this, copy);
    if (editor.exec() != QDialog::Accepted) return;
    reload();
    for (int row = 0; row < scenes.size(); ++row) {
        if (scenes[row]->id == copy->id) table->setCurrentCell(row, ColName);
    }
    emit scenesChanged();
}

void DialogScenes::duplicate() {
    const auto current = selected();
    if (current == nullptr) return;
    auto copy = *current;
    copy.name = tr("%1 (copy)").arg(current->name);
    add(copy);
}

void DialogScenes::remove() {
    const auto current = selected();
    if (current == nullptr) return;
    if (QMessageBox::question(this, tr("Delete scene"), tr("Delete the scene \"%1\"?").arg(current->name)) != QMessageBox::Yes) return;
    Engine::SceneService::Delete(current->id);
    reload();
    emit scenesChanged();
}

void DialogScenes::move(int delta) {
    const int row = table->currentRow();
    const int to = row + delta;
    if (row < 0 || to < 0 || to >= scenes.size()) return;
    QList<int> ids;
    for (const auto &scene : std::as_const(scenes)) ids << scene->id;
    ids.swapItemsAt(row, to);
    Engine::SceneService::Reorder(ids);
    reload();
    table->setCurrentCell(to, ColName);
    emit scenesChanged();
}

void DialogScenes::apply() {
    const auto current = selected();
    if (current == nullptr) return;
    if (const auto error = Engine::SceneService::Apply(current->id)) {
        QMessageBox::warning(this, tr("Scene not applied"), error->message);
        return;
    }
    reload();
    emit scenesChanged();
}

// ------------------------------------------------------------------ editor

DialogEditScene::DialogEditScene(QWidget *parent, const std::shared_ptr<Configs::Scene> &scene) : QDialog(parent), scene(scene) {
    setWindowTitle(scene->id < 0 ? tr("New scene") : tr("Edit scene"));
    setMinimumWidth(500);

    auto *layout = new QVBoxLayout(this);
    form = new QFormLayout();

    nameEdit = new QLineEdit(scene->name, this);
    nameEdit->setPlaceholderText(tr("For example Office or Home"));
    form->addRow(tr("Name"), nameEdit);

    actionCombo = new QComboBox(this);
    actionCombo->addItem(tr("Leave as it is"), static_cast<int>(Configs::Scene::ProfileAction::Keep));
    actionCombo->addItem(tr("Start a profile"), static_cast<int>(Configs::Scene::ProfileAction::Start));
    actionCombo->addItem(tr("Listeners only"), static_cast<int>(Configs::Scene::ProfileAction::ListenersOnly));
    actionCombo->addItem(tr("Disconnect"), static_cast<int>(Configs::Scene::ProfileAction::Disconnect));
    actionCombo->setItemData(2, tr("Only the listeners' traffic goes through a proxy; everything else leaves directly."), Qt::ToolTipRole);
    actionCombo->setCurrentIndex(std::max(0, actionCombo->findData(static_cast<int>(scene->profileAction))));
    form->addRow(tr("Connection"), actionCombo);

    profileCombo = new QComboBox(this);
    profileCombo->setEditable(true);
    profileCombo->setInsertPolicy(QComboBox::NoInsert);
    profileCombo->setMinimumContentsLength(28);
    QStringList names;
    for (const int gid : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr) continue;
        for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
            if (profile == nullptr || profile->outbound == nullptr) continue;
            const auto label = QStringLiteral("%1 › %2").arg(group->name, profile->outbound->DisplayTypeAndName());
            profileCombo->addItem(label, profile->id);
            names << label;
        }
    }
    auto *completer = new QCompleter(names, profileCombo);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    profileCombo->setCompleter(completer);
    const int profileIndex = profileCombo->findData(scene->profileId);
    profileCombo->setCurrentIndex(profileIndex);
    if (profileIndex < 0) profileCombo->setEditText({});
    profileCombo->lineEdit()->setPlaceholderText(tr("Type to search profiles"));
    form->addRow(tr("Profile"), profileCombo);

    routeCombo = new QComboBox(this);
    routeCombo->addItem(tr("Leave as it is"), -1);
    for (const auto &route : Configs::dataManager->routesRepo->GetAllRouteProfiles()) routeCombo->addItem(route->name, route->id);
    routeCombo->setCurrentIndex(std::max(0, routeCombo->findData(scene->routeId)));
    form->addRow(tr("Routing profile"), routeCombo);

    tunCombo = new QComboBox(this);
    fillToggle(tunCombo, scene->tun);
    form->addRow(tr("Tun"), tunCombo);
    proxyCombo = new QComboBox(this);
    fillToggle(proxyCombo, scene->systemProxy);
    form->addRow(tr("System proxy"), proxyCombo);

    listenersCheck = new QCheckBox(tr("Set which listeners are on"), this);
    listenersCheck->setChecked(scene->setListeners);
    form->addRow(tr("Listeners"), listenersCheck);
    listenersList = new QListWidget(this);
    listenersList->setMaximumHeight(listenersList->fontMetrics().height() * 7);
    for (const auto &listener : Configs::dataManager->listenersRepo->GetAllListeners()) {
        auto *item = new QListWidgetItem(QStringLiteral("%1  (%2:%3)").arg(listener->DisplayName(), listener->ClientHost()).arg(listener->port), listenersList);
        item->setData(Qt::UserRole, listener->id);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(scene->listenerIds.contains(listener->id) ? Qt::Checked : Qt::Unchecked);
    }
    if (listenersList->count() == 0) {
        auto *item = new QListWidgetItem(tr("No listeners yet: add them under Preferences › Listeners."), listenersList);
        item->setFlags(Qt::NoItemFlags);
    }
    form->addRow(QString(), listenersList);
    layout->addLayout(form);

    summaryLabel = new QLabel(this);
    summaryLabel->setWordWrap(true);
    setMuted(summaryLabel);
    layout->addWidget(summaryLabel);
    problemLabel = new QLabel(this);
    problemLabel->setWordWrap(true);
    auto problemPalette = problemLabel->palette();
    problemPalette.setColor(QPalette::WindowText, themeManager()->tokens.warning);
    problemLabel->setPalette(problemPalette);
    layout->addWidget(problemLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    okButton = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &DialogEditScene::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(nameEdit, &QLineEdit::textChanged, this, &DialogEditScene::validate);
    for (auto *combo : {actionCombo, routeCombo, tunCombo, proxyCombo}) connect(combo, &QComboBox::currentIndexChanged, this, &DialogEditScene::validate);
    connect(profileCombo, &QComboBox::currentIndexChanged, this, &DialogEditScene::validate);
    connect(profileCombo, &QComboBox::editTextChanged, this, &DialogEditScene::validate);
    connect(listenersCheck, &QCheckBox::toggled, this, &DialogEditScene::validate);
    connect(listenersList, &QListWidget::itemChanged, this, &DialogEditScene::validate);
    validate();
}

Configs::Scene DialogEditScene::draft() const {
    Configs::Scene result = *scene;
    result.name = nameEdit->text().trimmed();
    result.profileAction = static_cast<Configs::Scene::ProfileAction>(actionCombo->currentData().toInt());
    // Only a pick that matches an item counts, not half-typed search text.
    const int profileIndex = profileCombo->findText(profileCombo->currentText());
    result.profileId = result.profileAction == Configs::Scene::ProfileAction::Start && profileIndex >= 0
                           ? profileCombo->itemData(profileIndex).toInt()
                           : -1;
    result.routeId = routeCombo->currentData().toInt();
    result.tun = toggleOf(tunCombo);
    result.systemProxy = toggleOf(proxyCombo);
    result.setListeners = listenersCheck->isChecked();
    result.listenerIds.clear();
    if (result.setListeners) {
        for (int i = 0; i < listenersList->count(); ++i) {
            const auto *item = listenersList->item(i);
            if (item->checkState() == Qt::Checked) result.listenerIds << item->data(Qt::UserRole).toInt();
        }
    }
    return result;
}

void DialogEditScene::validate() {
    const auto current = draft();
    form->setRowVisible(profileCombo, current.profileAction == Configs::Scene::ProfileAction::Start);
    listenersList->setEnabled(current.setListeners);
    QString problem;
    if (current.name.isEmpty()) problem = tr("Give the scene a name.");
    else if (current.profileAction == Configs::Scene::ProfileAction::Start && current.profileId < 0) problem = tr("Pick the profile it starts.");
    else problem = Engine::SceneService::Problem(current);
    summaryLabel->setText(problem.isEmpty() ? Engine::SceneService::Summary(current) : QString());
    summaryLabel->setVisible(problem.isEmpty());
    problemLabel->setText(problem);
    problemLabel->setVisible(!problem.isEmpty());
    okButton->setEnabled(problem.isEmpty());
}

void DialogEditScene::accept() {
    *scene = draft();
    if (const auto error = Engine::SceneService::Save(scene)) {
        problemLabel->setText(error->message);
        problemLabel->setVisible(true);
        return;
    }
    QDialog::accept();
}
