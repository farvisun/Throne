#include "include/ui/app/UiSnapshot.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QMetaObject>
#include <QStyleHints>
#include <QTimer>
#include <QWidget>

#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/ui/setting/dialog_listeners.h"

namespace UiSnapshot {
    namespace {
        QString outDir() { return qEnvironmentVariable("THRONE_UI_SNAPSHOT_DIR"); }

        QString scheme() {
            const auto value = qEnvironmentVariable("THRONE_UI_SNAPSHOT_SCHEME").toLower();
            return value == QLatin1String("dark") ? value : QStringLiteral("light");
        }

        void save(QWidget *widget, const QString &name) {
            if (widget == nullptr) return;
            const auto path = QDir(outDir()).absoluteFilePath(QStringLiteral("%1-%2.png").arg(name, scheme()));
            widget->grab().save(path);
        }

        // Opens the dialog behind a main window slot, saves it once it has laid out, and closes it.
        void captureDialog(QWidget *mainWindow, const char *slot, const QString &name, int delayMs) {
            QTimer::singleShot(delayMs, mainWindow, [mainWindow, slot, name] {
                QTimer::singleShot(900, mainWindow, [name] {
                    for (auto *top : QApplication::topLevelWidgets()) {
                        auto *dialog = qobject_cast<QDialog *>(top);
                        if (dialog == nullptr || !dialog->isVisible()) continue;
                        save(dialog, name);
                        dialog->reject();
                    }
                });
                QMetaObject::invokeMethod(mainWindow, slot, Qt::QueuedConnection);
            });
        }
    } // namespace

    bool Enabled() { return !outDir().isEmpty(); }

    void Prepare() {
        if (!Enabled()) return;
        QDir().mkpath(outDir());
        qApp->styleHints()->setColorScheme(scheme() == QLatin1String("dark") ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    }

    void Schedule(QWidget *mainWindow) {
        if (!Enabled() || mainWindow == nullptr) return;
        const auto size = qEnvironmentVariable("THRONE_UI_SNAPSHOT_SIZE").split(QLatin1Char('x'));
        if (size.size() == 2) mainWindow->resize(size[0].toInt(), size[1].toInt());
        mainWindow->show();
        QTimer::singleShot(3500, mainWindow, [mainWindow] { save(mainWindow, QStringLiteral("main")); });
        captureDialog(mainWindow, "on_menu_listeners_triggered", QStringLiteral("listeners"), 4500);
        captureDialog(mainWindow, "on_menu_basic_settings_triggered", QStringLiteral("settings"), 6500);
        QTimer::singleShot(8000, mainWindow, [mainWindow] {
            const auto listeners = Configs::dataManager->listenersRepo->GetAllListeners();
            auto *dialog = new DialogEditListener(mainWindow, listeners.isEmpty() ? std::make_shared<Configs::Listener>() : listeners.first());
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
            QTimer::singleShot(600, dialog, [dialog] {
                save(dialog, QStringLiteral("listener-edit"));
                dialog->reject();
            });
        });
        QTimer::singleShot(9500, mainWindow, [mainWindow] {
            QMetaObject::invokeMethod(mainWindow, "on_menu_exit_triggered", Qt::QueuedConnection);
        });
    }
} // namespace UiSnapshot
