#include "include/ui/app/UiSnapshot.h"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QMetaObject>
#include <QStyleHints>
#include <QTabWidget>
#include <QTimer>
#include <QWidget>

#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/ui/setting/RouteItem.h"
#include "include/ui/setting/dialog_listeners.h"
#include "include/ui/setting/dialog_dev_proxy.h"
#include "include/ui/setting/dialog_scenes.h"
#include "include/database/ScenesRepo.h"
#include "include/ui/stats/UsagePanel.h"
#include "include/engine/EngineHost.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/SceneService.h"
#include "include/ui/profile/dialog_edit_profile.h"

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
        // THRONE_UI_SNAPSHOT_DELAY: seconds to wait first, e.g. for a remembered profile to connect and carry traffic.
        const int base = qMax(3500, qEnvironmentVariableIntValue("THRONE_UI_SNAPSHOT_DELAY") * 1000);
        int at = base;
        QTimer::singleShot(at, mainWindow, [mainWindow] { save(mainWindow, QStringLiteral("main")); });
        // The bottom pane's pages, each on the main window.
        const QList<QPair<int, QString>> pages = {{0, QStringLiteral("main-logs")}, {2, QStringLiteral("main-graph")},
                                                  {3, QStringLiteral("main-runtime")}, {1, QStringLiteral("main-connections")}};
        // THRONE_UI_SNAPSHOT_USAGE_FILTER=<name>: acts as a click on that usage panel row before the Connections capture.
        if (const auto filter = qEnvironmentVariable("THRONE_UI_SNAPSHOT_USAGE_FILTER"); !filter.isEmpty()) {
            QTimer::singleShot(at + 900 * static_cast<int>(pages.size()) - 300, mainWindow, [mainWindow, filter] {
                if (auto *panel = mainWindow->findChild<UsagePanel *>()) emit panel->filterRequested(panel->group(), filter);
            });
        }
        for (const auto &[index, name] : pages) {
            at += 900;
            QTimer::singleShot(at, mainWindow, [mainWindow, index, name] {
                if (auto *tabs = mainWindow->findChild<QTabWidget *>(QStringLiteral("stats_widget"))) tabs->setCurrentIndex(index);
                if (!name.isEmpty()) QTimer::singleShot(700, mainWindow, [mainWindow, name] { save(mainWindow, name); });
            });
        }
        at += 1200;
        // THRONE_UI_SNAPSHOT_MAIN_ONLY=1: just the main window pages, then quit after any hold.
        if (qEnvironmentVariableIntValue("THRONE_UI_SNAPSHOT_MAIN_ONLY") == 1) {
            at += qMax(0, qEnvironmentVariableIntValue("THRONE_UI_SNAPSHOT_HOLD")) * 1000;
            QTimer::singleShot(at, mainWindow, [mainWindow] {
                QMetaObject::invokeMethod(mainWindow, "on_menu_exit_triggered", Qt::QueuedConnection);
            });
            return;
        }
        captureDialog(mainWindow, "on_menu_listeners_triggered", QStringLiteral("listeners"), at);
        at += 2000;
        captureDialog(mainWindow, "on_menu_basic_settings_triggered", QStringLiteral("settings"), at);
        at += 2000;
        captureDialog(mainWindow, "on_menu_routing_settings_triggered", QStringLiteral("routes"), at);
        at += 2000;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            const auto route = Configs::dataManager->routesRepo->GetRouteProfile(Configs::dataManager->settingsRepo->current_route_id);
            if (route == nullptr || route->isRaw) return;
            auto *editor = new RouteItem(mainWindow, route);
            editor->setAttribute(Qt::WA_DeleteOnClose);
            editor->show();
            QTimer::singleShot(1200, editor, [editor] {
                save(editor, QStringLiteral("route-editor"));
                // Then every other tab of the editor, named after its index.
                auto *tabs = editor->findChild<QTabWidget *>();
                const int count = tabs == nullptr ? 0 : tabs->count();
                for (int i = 1; i < count; ++i) {
                    QTimer::singleShot(i * 700, editor, [editor, tabs, i] {
                        tabs->setCurrentIndex(i);
                        QTimer::singleShot(400, editor, [editor, i] { save(editor, QStringLiteral("route-editor-%1").arg(i)); });
                    });
                }
                QTimer::singleShot(count * 700 + 600, editor, [editor] { editor->reject(); });
            });
        });
        at += 6000;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            if (auto *action = mainWindow->findChild<QAction *>(QStringLiteral("actionTraffic_Stats"))) {
                QTimer::singleShot(1500, mainWindow, [] {
                    for (auto *top : QApplication::topLevelWidgets()) {
                        auto *dialog = qobject_cast<QDialog *>(top);
                        if (dialog == nullptr || !dialog->isVisible()) continue;
                        save(dialog, QStringLiteral("traffic-stats"));
                        dialog->reject();
                    }
                });
                action->trigger();
            }
        });
        at += 3000;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            const auto listeners = Configs::dataManager->listenersRepo->GetAllListeners();
            auto *dialog = new DialogEditListener(mainWindow, listeners.isEmpty() ? std::make_shared<Configs::Listener>() : listeners.first());
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
            QTimer::singleShot(600, dialog, [dialog] {
                save(dialog, QStringLiteral("listener-edit"));
                dialog->reject();
            });
        });
        at += 1500;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            // Its tool checks run child processes; give them time to land.
            auto *dialog = new DialogDevProxy(mainWindow);
            dialog->show();
            QTimer::singleShot(5000, dialog, [dialog] {
                save(dialog, QStringLiteral("dev-proxy"));
                dialog->reject();
            });
        });
        at += 6000;
        captureDialog(mainWindow, "on_menu_failover_triggered", QStringLiteral("failover"), at);
        at += 2000;
        captureDialog(mainWindow, "on_menu_manage_scenes_triggered", QStringLiteral("scenes"), at);
        at += 2000;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            const auto scenes = Configs::dataManager->scenesRepo->GetAllScenes();
            auto scene = std::make_shared<Configs::Scene>(scenes.isEmpty() ? Engine::SceneService::Capture() : *scenes.first());
            auto *dialog = new DialogEditScene(mainWindow, scene);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
            QTimer::singleShot(900, dialog, [dialog] {
                save(dialog, QStringLiteral("scene-edit"));
                dialog->reject();
            });
        });
        at += 2000;
        // THRONE_UI_SNAPSHOT_SCENE=<id>[,<id>...]: applies those scenes in turn, logging what each left running (a check of Apply).
        for (const auto &part : qEnvironmentVariable("THRONE_UI_SNAPSHOT_SCENE").split(u',', Qt::SkipEmptyParts)) {
            const int sceneId = part.trimmed().toInt();
            if (sceneId <= 0) continue;
            QTimer::singleShot(at, mainWindow, [sceneId] {
                const auto error = Engine::SceneService::Apply(sceneId, false);
                qInfo().noquote() << "[snapshot] scene" << sceneId << "apply:" << (error ? error->message : QStringLiteral("ok"));
            });
            at += 8000;
            QTimer::singleShot(at, mainWindow, [mainWindow, sceneId] {
                const auto &settings = Configs::dataManager->settingsRepo;
                const auto running = Engine::host()->connection()->runningSnapshot();
                QStringList on;
                for (const auto &listener : Configs::dataManager->listenersRepo->GetEnabledListeners()) on << QString::number(listener->id);
                qInfo().noquote() << "[snapshot] state: running" << (running ? QString::number(running->id) : QStringLiteral("none"))
                                  << "route" << settings->current_route_id << "tun" << settings->spmode_vpn << "sysproxy"
                                  << settings->spmode_system_proxy << "listeners" << on.join(u',') << "active_scene" << settings->active_scene_id;
                save(mainWindow, QStringLiteral("scene-%1-applied").arg(sceneId));
            });
            at += 1000;
        }
        // THRONE_UI_SNAPSHOT_PROFILE=<id>: that profile's editor too.
        if (const int profileId = qEnvironmentVariableIntValue("THRONE_UI_SNAPSHOT_PROFILE"); profileId > 0) {
            QTimer::singleShot(at, mainWindow, [mainWindow, profileId] {
                auto *dialog = new DialogEditProfile(QString(), profileId, mainWindow);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->show();
                QTimer::singleShot(900, dialog, [dialog] {
                    save(dialog, QStringLiteral("profile-edit"));
                    dialog->reject();
                });
            });
            at += 2000;
        }
        // THRONE_UI_SNAPSHOT_HOLD=<s>: stays up that long before quitting, for checks of what runs (the failover watchdog).
        at += qMax(0, qEnvironmentVariableIntValue("THRONE_UI_SNAPSHOT_HOLD")) * 1000;
        QTimer::singleShot(at, mainWindow, [mainWindow] {
            QMetaObject::invokeMethod(mainWindow, "on_menu_exit_triggered", Qt::QueuedConnection);
        });
    }
} // namespace UiSnapshot
