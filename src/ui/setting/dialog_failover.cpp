#include "include/ui/setting/dialog_failover.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include "include/database/DatabaseManager.h"
#include "include/database/FailoverRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineHost.h"
#include "include/engine/failover/FailoverController.h"
#include "include/ui/setting/ThemeManager.hpp"

namespace {
    QString profileLabel(int id) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr || profile->outbound == nullptr) return QCoreApplication::translate("DialogFailover", "(deleted profile)");
        const auto group = Configs::dataManager->groupsRepo->GetGroup(profile->gid);
        return group != nullptr ? QStringLiteral("%1 › %2").arg(group->name, profile->outbound->DisplayTypeAndName())
                                : profile->outbound->DisplayTypeAndName();
    }

    // Every profile a backup can be, as "group › name"; an auto selector already fails over on its own.
    void fillProfiles(QComboBox *combo) {
        combo->setEditable(true);
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->setMinimumContentsLength(28);
        QStringList names;
        for (const int gid : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
            if (group == nullptr) continue;
            for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
                if (profile == nullptr || profile->outbound == nullptr || profile->type == QLatin1String("autoselector") ||
                    profile->outbound->IsExtraCore())
                    continue;
                const auto label = QStringLiteral("%1 › %2").arg(group->name, profile->outbound->DisplayTypeAndName());
                combo->addItem(label, profile->id);
                names << label;
            }
        }
        auto *completer = new QCompleter(names, combo);
        completer->setCaseSensitivity(Qt::CaseInsensitive);
        completer->setFilterMode(Qt::MatchContains);
        completer->setCompletionMode(QCompleter::PopupCompletion);
        combo->setCompleter(completer);
        combo->setCurrentIndex(-1);
        combo->setEditText({});
        combo->lineEdit()->setPlaceholderText(QCoreApplication::translate("DialogFailover", "Type to search profiles"));
    }

    // Only a pick that matches an item counts, not half-typed search text.
    int comboProfile(const QComboBox *combo) {
        const int index = combo->findText(combo->currentText());
        return index >= 0 ? combo->itemData(index).toInt() : -1;
    }

    void setMuted(QLabel *label) {
        auto palette = label->palette();
        palette.setColor(QPalette::WindowText, themeManager()->tokens.muted);
        label->setPalette(palette);
    }
} // namespace

// ------------------------------------------------------------------ settings and list

DialogFailover::DialogFailover(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Failover"));
    resize(760, 520);
    auto *layout = new QVBoxLayout(this);

    auto *intro = new QLabel(tr("When a profile that has backups stops working while connected, its first working backup takes "
                                "over: the started profile is switched, a listener or routing rule goes through the backup. The "
                                "profile is put back once it works again. A local network outage does not count."),
                             this);
    intro->setWordWrap(true);
    setMuted(intro);
    layout->addWidget(intro);

    const auto &settings = Configs::dataManager->settingsRepo;
    enabledCheck = new QCheckBox(tr("Watch connections and switch to a backup when one goes down"), this);
    enabledCheck->setChecked(settings->failover_enabled);
    layout->addWidget(enabledCheck);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    intervalSpin = new QSpinBox(this);
    intervalSpin->setRange(10, 3600);
    intervalSpin->setSuffix(tr(" s"));
    intervalSpin->setValue(settings->failover_interval_s);
    form->addRow(tr("Check every"), intervalSpin);
    failSpin = new QSpinBox(this);
    failSpin->setRange(1, 20);
    failSpin->setValue(settings->failover_fail_count);
    form->addRow(tr("Switch after failed checks in a row"), failSpin);
    recoverSpin = new QSpinBox(this);
    recoverSpin->setRange(30, 86400);
    recoverSpin->setSingleStep(30);
    recoverSpin->setSuffix(tr(" s"));
    recoverSpin->setValue(settings->failover_recover_s);
    form->addRow(tr("Switch back after it works for"), recoverSpin);
    layout->addLayout(form);

    auto *backupsTitle = new QLabel(tr("Backups"), this);
    auto font = backupsTitle->font();
    font.setBold(true);
    backupsTitle->setFont(font);
    layout->addSpacing(6);
    layout->addWidget(backupsTitle);

    auto *content = new QHBoxLayout();
    table = new QTableWidget(0, 2, this);
    table->setHorizontalHeaderLabels({tr("Profile"), tr("Backups, in order")});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 12);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeading | Qt::AlignVCenter);
    table->setShowGrid(false);
    table->setAlternatingRowColors(true);
    table->setWordWrap(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    content->addWidget(table, 1);
    auto *buttons = new QVBoxLayout();
    auto *addButton = new QPushButton(tr("Add"), this);
    editButton = new QPushButton(tr("Edit"), this);
    removeButton = new QPushButton(tr("Remove"), this);
    for (auto *button : {addButton, editButton, removeButton}) buttons->addWidget(button);
    buttons->addStretch();
    content->addLayout(buttons);
    layout->addLayout(content, 1);

    statusLabel = new QLabel(this);
    statusLabel->setWordWrap(true);
    statusLabel->setTextFormat(Qt::PlainText);
    layout->addWidget(statusLabel);

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(close);

    connect(enabledCheck, &QCheckBox::toggled, this, &DialogFailover::saveSettings);
    for (auto *spin : {intervalSpin, failSpin, recoverSpin}) connect(spin, &QSpinBox::valueChanged, this, &DialogFailover::saveSettings);
    connect(addButton, &QPushButton::clicked, this, [this] { edit(-1); });
    connect(editButton, &QPushButton::clicked, this, [this] { edit(selectedProfile()); });
    connect(table, &QTableWidget::cellDoubleClicked, this, [this] { edit(selectedProfile()); });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        if (const int id = selectedProfile(); id >= 0) {
            Configs::dataManager->failoverRepo->SetBackups(id, {});
            reload();
        }
    });
    connect(table, &QTableWidget::currentCellChanged, this, [this] {
        editButton->setEnabled(selectedProfile() >= 0);
        removeButton->setEnabled(selectedProfile() >= 0);
    });
    if (auto *engine = Engine::host(); engine != nullptr && engine->failover() != nullptr) {
        connect(engine->failover(), &Engine::FailoverController::replacementsChanged, this, &DialogFailover::refreshStatus);
    }
    reload();
    refreshStatus();
}

void DialogFailover::saveSettings() {
    auto &settings = Configs::dataManager->settingsRepo;
    settings->failover_enabled = enabledCheck->isChecked();
    settings->failover_interval_s = intervalSpin->value();
    settings->failover_fail_count = failSpin->value();
    settings->failover_recover_s = recoverSpin->value();
    settings->Save();
    for (auto *widget : std::initializer_list<QWidget *>{intervalSpin, failSpin, recoverSpin}) widget->setEnabled(enabledCheck->isChecked());
    refreshStatus();
}

void DialogFailover::reload() {
    profileIds = Configs::dataManager->failoverRepo->ProfilesWithBackups();
    table->setRowCount(static_cast<int>(profileIds.size()));
    for (int row = 0; row < profileIds.size(); ++row) {
        table->setItem(row, 0, new QTableWidgetItem(profileLabel(profileIds[row])));
        QStringList backups;
        for (const int id : Configs::dataManager->failoverRepo->Backups(profileIds[row])) backups << profileLabel(id);
        auto *item = new QTableWidgetItem(backups.join(QStringLiteral("  ›  ")));
        item->setToolTip(backups.join(u'\n'));
        table->setItem(row, 1, item);
    }
    if (!profileIds.isEmpty()) table->setCurrentCell(0, 0);
    editButton->setEnabled(selectedProfile() >= 0);
    removeButton->setEnabled(selectedProfile() >= 0);
    for (auto *widget : std::initializer_list<QWidget *>{intervalSpin, failSpin, recoverSpin}) widget->setEnabled(enabledCheck->isChecked());
}

void DialogFailover::refreshStatus() {
    QString text;
    auto *engine = Engine::host();
    const auto replacements = engine != nullptr && engine->failover() != nullptr ? engine->failover()->replacements() : QHash<int, int>{};
    if (!enabledCheck->isChecked()) {
        text = tr("The watchdog is off.");
    } else if (profileIds.isEmpty()) {
        text = tr("Add backups to a profile to watch it.");
    } else if (replacements.isEmpty()) {
        text = tr("Every watched profile is in use as configured.");
    } else {
        QStringList lines;
        for (auto it = replacements.cbegin(); it != replacements.cend(); ++it) {
            lines << tr("%1 is down; %2 stands in for it.").arg(profileLabel(it.key()), profileLabel(it.value()));
        }
        text = lines.join(u'\n');
    }
    statusLabel->setText(text);
    auto palette = statusLabel->palette();
    palette.setColor(QPalette::WindowText, replacements.isEmpty() ? themeManager()->tokens.muted : themeManager()->tokens.warning);
    statusLabel->setPalette(palette);
}

int DialogFailover::selectedProfile() const {
    const int row = table->currentRow();
    return row >= 0 && row < profileIds.size() ? profileIds[row] : -1;
}

void DialogFailover::edit(int profileId) {
    DialogEditBackups editor(this, profileId);
    if (editor.exec() == QDialog::Accepted) reload();
    refreshStatus();
}

// ------------------------------------------------------------------ backups editor

DialogEditBackups::DialogEditBackups(QWidget *parent, int profileId) : QDialog(parent) {
    setWindowTitle(profileId < 0 ? tr("Add backups") : tr("Edit backups"));
    setMinimumWidth(520);
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout();

    profileCombo = new QComboBox(this);
    fillProfiles(profileCombo);
    if (profileId >= 0) {
        profileCombo->setCurrentIndex(profileCombo->findData(profileId));
        profileCombo->setEnabled(false);
    }
    form->addRow(tr("Profile"), profileCombo);

    list = new QListWidget(this);
    list->setMinimumHeight(list->fontMetrics().height() * 8);
    for (const int id : Configs::dataManager->failoverRepo->Backups(profileId)) {
        auto *item = new QListWidgetItem(profileLabel(id), list);
        item->setData(Qt::UserRole, id);
    }
    form->addRow(tr("Backups"), list);

    auto *row = new QHBoxLayout();
    addCombo = new QComboBox(this);
    fillProfiles(addCombo);
    auto *addButton = new QPushButton(tr("Add"), this);
    row->addWidget(addCombo, 1);
    row->addWidget(addButton);
    form->addRow(QString(), row);

    auto *orderRow = new QHBoxLayout();
    auto *upButton = new QPushButton(tr("Move up"), this);
    auto *downButton = new QPushButton(tr("Move down"), this);
    auto *removeButton = new QPushButton(tr("Remove"), this);
    orderRow->addWidget(upButton);
    orderRow->addWidget(downButton);
    orderRow->addWidget(removeButton);
    orderRow->addStretch();
    form->addRow(QString(), orderRow);
    layout->addLayout(form);

    auto *hint = new QLabel(tr("The first backup that passes its own test takes over; the others wait their turn."), this);
    hint->setWordWrap(true);
    setMuted(hint);
    layout->addWidget(hint);
    problemLabel = new QLabel(this);
    problemLabel->setWordWrap(true);
    auto problemPalette = problemLabel->palette();
    problemPalette.setColor(QPalette::WindowText, themeManager()->tokens.warning);
    problemLabel->setPalette(problemPalette);
    layout->addWidget(problemLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    okButton = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &DialogEditBackups::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(addButton, &QPushButton::clicked, this, [this] {
        const int id = comboProfile(addCombo);
        if (id < 0) return;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toInt() == id) return;
        }
        auto *item = new QListWidgetItem(profileLabel(id), list);
        item->setData(Qt::UserRole, id);
        addCombo->setCurrentIndex(-1);
        addCombo->setEditText({});
        validate();
    });
    const auto move = [this](int delta) {
        const int from = list->currentRow();
        const int to = from + delta;
        if (from < 0 || to < 0 || to >= list->count()) return;
        auto *item = list->takeItem(from);
        list->insertItem(to, item);
        list->setCurrentRow(to);
    };
    connect(upButton, &QPushButton::clicked, this, [move] { move(-1); });
    connect(downButton, &QPushButton::clicked, this, [move] { move(1); });
    connect(removeButton, &QPushButton::clicked, this, [this] {
        delete list->takeItem(list->currentRow());
        validate();
    });
    connect(profileCombo, &QComboBox::currentIndexChanged, this, &DialogEditBackups::validate);
    connect(profileCombo, &QComboBox::editTextChanged, this, &DialogEditBackups::validate);
    validate();
}

int DialogEditBackups::pickedProfile() const {
    return comboProfile(profileCombo);
}

void DialogEditBackups::validate() {
    QString problem;
    const int profile = pickedProfile();
    if (profile < 0) problem = tr("Pick the profile to watch.");
    else if (list->count() == 0) problem = tr("Add at least one backup.");
    for (int i = 0; problem.isEmpty() && i < list->count(); ++i) {
        if (list->item(i)->data(Qt::UserRole).toInt() == profile) problem = tr("A profile cannot be its own backup.");
    }
    problemLabel->setText(problem);
    problemLabel->setVisible(!problem.isEmpty());
    okButton->setEnabled(problem.isEmpty());
}

void DialogEditBackups::accept() {
    QList<int> ids;
    for (int i = 0; i < list->count(); ++i) ids << list->item(i)->data(Qt::UserRole).toInt();
    Configs::dataManager->failoverRepo->SetBackups(pickedProfile(), ids);
    QDialog::accept();
}
