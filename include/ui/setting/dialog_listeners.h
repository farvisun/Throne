#pragma once

#include <QDialog>
#include <QList>
#include <memory>

#include "include/database/entities/Listener.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

// Extra local proxy ports, each sending its traffic through a profile of its own.
class DialogListeners : public QDialog {
    Q_OBJECT

public:
    explicit DialogListeners(QWidget *parent = nullptr);

private:
    QStackedWidget *stack = nullptr;
    QTableWidget *table = nullptr;
    QPushButton *editButton = nullptr;
    QPushButton *duplicateButton = nullptr;
    QPushButton *deleteButton = nullptr;
    QPushButton *copyButton = nullptr;
    QPushButton *upButton = nullptr;
    QPushButton *downButton = nullptr;
    QPushButton *startOnlyButton = nullptr;

    QList<std::shared_ptr<Configs::Listener>> listeners;
    bool filling = false;

    void reload();
    [[nodiscard]] std::shared_ptr<Configs::Listener> selected() const;
    void updateButtons();
    void startListenersOnly();
    void add();
    void edit(const std::shared_ptr<Configs::Listener> &listener);
    void duplicate();
    void remove();
    void move(int delta);
    void setEnabled(const std::shared_ptr<Configs::Listener> &listener, bool enabled);
};

// Adds or edits one listener; saves through Engine::ListenerService on OK.
class DialogEditListener : public QDialog {
    Q_OBJECT

public:
    DialogEditListener(QWidget *parent, const std::shared_ptr<Configs::Listener> &listener);

    void accept() override;

private:
    std::shared_ptr<Configs::Listener> listener;

    QLineEdit *nameEdit = nullptr;
    QCheckBox *enabledCheck = nullptr;
    QComboBox *listenCombo = nullptr;
    QSpinBox *portSpin = nullptr;
    QLineEdit *userEdit = nullptr;
    QLineEdit *passEdit = nullptr;
    QComboBox *targetCombo = nullptr;
    QLabel *problemLabel = nullptr;
    QPushButton *okButton = nullptr;

    void fillTargets();
    [[nodiscard]] Configs::Listener draft() const;
    void validate();
};
