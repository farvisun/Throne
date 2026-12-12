#pragma once

#include <QDialog>
#include <QList>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

// Preferences > Failover: the watchdog's settings and each profile's ordered backups. Everything saves at once.
class DialogFailover : public QDialog {
    Q_OBJECT

public:
    explicit DialogFailover(QWidget *parent = nullptr);

private:
    QCheckBox *enabledCheck = nullptr;
    QSpinBox *intervalSpin = nullptr;
    QSpinBox *failSpin = nullptr;
    QSpinBox *recoverSpin = nullptr;
    QTableWidget *table = nullptr;
    QPushButton *editButton = nullptr;
    QPushButton *removeButton = nullptr;
    QLabel *statusLabel = nullptr;
    QList<int> profileIds;

    void reload();
    void refreshStatus();
    void saveSettings();
    void edit(int profileId);
    [[nodiscard]] int selectedProfile() const;
};

// Picks a profile and orders its backups.
class DialogEditBackups : public QDialog {
    Q_OBJECT

public:
    // profileId < 0 lets the user pick the profile.
    DialogEditBackups(QWidget *parent, int profileId);

    void accept() override;

private:
    QComboBox *profileCombo = nullptr;
    QComboBox *addCombo = nullptr;
    QListWidget *list = nullptr;
    QLabel *problemLabel = nullptr;
    QPushButton *okButton = nullptr;

    [[nodiscard]] int pickedProfile() const;
    void validate();
};
