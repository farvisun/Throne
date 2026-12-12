#pragma once

#include <QDialog>
#include <QList>
#include <memory>

#include "include/database/entities/Scene.h"

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTableWidget;

// Saved setups switched to in one step from here, the Scenes menus or a hotkey.
class DialogScenes : public QDialog {
    Q_OBJECT

public:
    explicit DialogScenes(QWidget *parent = nullptr);

signals:
    // A scene was added, edited, removed, reordered or applied: the menus and hotkeys rebuild.
    void scenesChanged();

private:
    QStackedWidget *stack = nullptr;
    QTableWidget *table = nullptr;
    QPushButton *applyButton = nullptr;
    QPushButton *editButton = nullptr;
    QPushButton *duplicateButton = nullptr;
    QPushButton *deleteButton = nullptr;
    QPushButton *upButton = nullptr;
    QPushButton *downButton = nullptr;
    QList<std::shared_ptr<Configs::Scene>> scenes;

    void reload();
    [[nodiscard]] std::shared_ptr<Configs::Scene> selected() const;
    void updateButtons();
    void add(const Configs::Scene &start);
    void edit(const std::shared_ptr<Configs::Scene> &scene);
    void duplicate();
    void remove();
    void move(int delta);
    void apply();
};

// Adds or edits one scene; saves through Engine::SceneService on OK.
class DialogEditScene : public QDialog {
    Q_OBJECT

public:
    DialogEditScene(QWidget *parent, const std::shared_ptr<Configs::Scene> &scene);

    void accept() override;

private:
    std::shared_ptr<Configs::Scene> scene;

    QFormLayout *form = nullptr;
    QLineEdit *nameEdit = nullptr;
    QComboBox *actionCombo = nullptr;
    QComboBox *profileCombo = nullptr;
    QComboBox *routeCombo = nullptr;
    QComboBox *tunCombo = nullptr;
    QComboBox *proxyCombo = nullptr;
    QCheckBox *listenersCheck = nullptr;
    QListWidget *listenersList = nullptr;
    QLabel *summaryLabel = nullptr;
    QLabel *problemLabel = nullptr;
    QPushButton *okButton = nullptr;

    [[nodiscard]] Configs::Scene draft() const;
    void validate();
};
