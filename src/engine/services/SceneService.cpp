#include "include/engine/services/SceneService.h"

#include <QCoreApplication>

#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ScenesRepo.h"
#include "include/database/entities/Scene.h"
#include "include/engine/EditLocks.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/ListenerService.h"
#include "include/global/Utils.hpp"

namespace Engine::SceneService {
    namespace {
        QString tr(const char *text) {
            // The context lupdate gives tr() calls in this namespace.
            return QCoreApplication::translate("Engine::SceneService", text);
        }

        QString profileName(int id) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            return profile != nullptr && profile->outbound != nullptr ? profile->outbound->DisplayTypeAndName() : QString();
        }

        Configs::Scene::Toggle toggleOf(bool on) {
            return on ? Configs::Scene::Toggle::On : Configs::Scene::Toggle::Off;
        }
    } // namespace

    QString Summary(const Configs::Scene &scene) {
        QStringList parts;
        switch (scene.profileAction) {
            case Configs::Scene::ProfileAction::Start: {
                const auto name = profileName(scene.profileId);
                parts << tr("Starts %1").arg(name.isEmpty() ? tr("a missing profile") : name);
                break;
            }
            case Configs::Scene::ProfileAction::ListenersOnly: parts << tr("Listeners only"); break;
            case Configs::Scene::ProfileAction::Disconnect: parts << tr("Disconnects"); break;
            case Configs::Scene::ProfileAction::Keep: break;
        }
        if (scene.routeId >= 0) {
            const auto name = Configs::dataManager->routesRepo->GetRouteProfileName(scene.routeId);
            parts << tr("Routing: %1").arg(name.has_value() ? *name : tr("missing"));
        }
        if (scene.tun != Configs::Scene::Toggle::Keep) parts << (scene.tun == Configs::Scene::Toggle::On ? tr("Tun on") : tr("Tun off"));
        if (scene.systemProxy != Configs::Scene::Toggle::Keep)
            parts << (scene.systemProxy == Configs::Scene::Toggle::On ? tr("System proxy on") : tr("System proxy off"));
        if (scene.setListeners) {
            QStringList names;
            for (const int id : scene.listenerIds) {
                if (const auto listener = Configs::dataManager->listenersRepo->GetListener(id)) names << listener->DisplayName();
            }
            parts << (names.isEmpty() ? tr("Listeners off") : tr("Listeners on: %1").arg(names.join(QStringLiteral(", "))));
        }
        return parts.isEmpty() ? tr("Changes nothing") : parts.join(QStringLiteral(" · "));
    }

    QString Problem(const Configs::Scene &scene) {
        if (scene.profileAction == Configs::Scene::ProfileAction::Start && profileName(scene.profileId).isEmpty())
            return tr("The profile it starts no longer exists.");
        if (scene.routeId >= 0 && Configs::dataManager->routesRepo->GetRouteProfile(scene.routeId) == nullptr)
            return tr("Its routing profile no longer exists.");
        if (scene.setListeners) {
            for (const int id : scene.listenerIds) {
                if (Configs::dataManager->listenersRepo->GetListener(id) == nullptr) return tr("A listener it turns on no longer exists.");
            }
        }
        if (scene.profileAction == Configs::Scene::ProfileAction::ListenersOnly) {
            const bool anyOn = scene.setListeners ? !scene.listenerIds.isEmpty()
                                                  : !Configs::dataManager->listenersRepo->GetEnabledListeners().isEmpty();
            if (!anyOn) return tr("\"Listeners only\" needs at least one listener on.");
        }
        return {};
    }

    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Scene> &scene) {
        ENGINE_CHECK_MAIN_THREAD();
        if (scene == nullptr) return ServiceError{400, QStringLiteral("bad_request"), tr("No scene given")};
        if (scene->name.trimmed().isEmpty()) return ServiceError{400, QStringLiteral("bad_request"), tr("Give the scene a name.")};
        const bool ok = scene->id < 0 ? Configs::dataManager->scenesRepo->AddScene(scene) : Configs::dataManager->scenesRepo->Save(scene);
        if (!ok) return ServiceError{500, QStringLiteral("internal"), tr("Could not save the scene")};
        return std::nullopt;
    }

    void Delete(int sceneId) {
        ENGINE_CHECK_MAIN_THREAD();
        Configs::dataManager->scenesRepo->DeleteScene(sceneId);
        auto &settings = Configs::dataManager->settingsRepo;
        if (settings->active_scene_id == sceneId) {
            settings->active_scene_id = -1;
            settings->Save();
        }
    }

    void Reorder(const QList<int> &idsInOrder) {
        ENGINE_CHECK_MAIN_THREAD();
        Configs::dataManager->scenesRepo->UpdateScenesOrder(idsInOrder);
    }

    Configs::Scene Capture() {
        Configs::Scene scene;
        const auto &settings = Configs::dataManager->settingsRepo;
        auto *engine = host();
        const auto running = engine != nullptr ? engine->connection()->runningSnapshot() : nullptr;
        if (running == nullptr) {
            scene.profileAction = Configs::Scene::ProfileAction::Disconnect;
        } else if (running->type == QLatin1String("direct") && running->outbound != nullptr &&
                   running->outbound->name == QLatin1String(ListenerService::kListenersOnlyProfileName)) {
            scene.profileAction = Configs::Scene::ProfileAction::ListenersOnly;
        } else {
            scene.profileAction = Configs::Scene::ProfileAction::Start;
            scene.profileId = running->id;
        }
        scene.routeId = settings->current_route_id;
        scene.tun = toggleOf(settings->spmode_vpn);
        scene.systemProxy = toggleOf(settings->spmode_system_proxy);
        scene.setListeners = true;
        for (const auto &listener : Configs::dataManager->listenersRepo->GetEnabledListeners()) scene.listenerIds << listener->id;
        return scene;
    }

    std::optional<ServiceError> Apply(int sceneId, bool interactive) {
        ENGINE_CHECK_MAIN_THREAD();
        auto *engine = host();
        if (engine == nullptr) return ServiceError{503, QStringLiteral("unavailable"), tr("Throne is not ready yet")};
        const auto scene = Configs::dataManager->scenesRepo->GetScene(sceneId);
        if (scene == nullptr) return ServiceError{404, QStringLiteral("not_found"), tr("No such scene")};
        if (const auto problem = Problem(*scene); !problem.isEmpty()) return ServiceError{409, QStringLiteral("conflict"), problem};
        auto &settings = Configs::dataManager->settingsRepo;
        auto *connection = engine->connection();
        if (scene->routeId >= 0 && scene->routeId != settings->current_route_id && IsBeingEdited(EditTarget::Routes)) {
            return ServiceError{409, QStringLiteral("busy"), tr("Close Routing Settings before applying a scene that switches the routing profile.")};
        }

        // Everything below changes settings only; the one start, stop or restart at the end builds the config from them.
        bool rebuild = false;
        if (scene->setListeners) {
            bool changed = false;
            for (const auto &stored : Configs::dataManager->listenersRepo->GetAllListeners()) {
                const bool want = scene->listenerIds.contains(stored->id);
                if (stored->enabled == want) continue;
                auto copy = std::make_shared<Configs::Listener>(*stored);
                copy->enabled = want;
                if (want) {
                    if (const auto problem = ListenerService::Problem(*copy); !problem.isEmpty()) {
                        MW_show_log(tr("[Scene] Listener %1 stays off: %2").arg(copy->DisplayName(), problem));
                        continue;
                    }
                }
                Configs::dataManager->listenersRepo->Save(copy);
                changed = true;
            }
            if (changed) {
                rebuild = true;
                EngineEvents::ListenersChanged();
            }
        }
        if (scene->routeId >= 0 && scene->routeId != settings->current_route_id) {
            settings->current_route_id = scene->routeId;
            settings->Save();
            rebuild = true;
        }
        const ModeChange quiet{.save = true, .interactive = interactive, .restart = false};
        if (scene->systemProxy != Configs::Scene::Toggle::Keep) {
            const bool on = scene->systemProxy == Configs::Scene::Toggle::On;
            if (on != settings->spmode_system_proxy) connection->setSystemProxy(on, quiet);
        }
        if (scene->tun != Configs::Scene::Toggle::Keep) {
            const bool on = scene->tun == Configs::Scene::Toggle::On;
            if (on != settings->spmode_vpn) {
                connection->setTun(on, quiet);
                if (settings->spmode_vpn == on) rebuild = true;
                else MW_show_log(on ? tr("[Scene] Tun could not be turned on; the rest of the scene still applies.")
                                    : tr("[Scene] Tun could not be turned off; the rest of the scene still applies."));
            }
        }

        const auto running = connection->runningSnapshot();
        const auto restartIfNeeded = [engine, rebuild] {
            if (!rebuild || engine->connectionState() == ConnectionState::Idle) return;
            engine->noteRestartNeeded(RestartReason::Settings);
            if (engine->connectionState() == ConnectionState::Running) engine->connection()->applyPendingRestart();
        };
        switch (scene->profileAction) {
            case Configs::Scene::ProfileAction::Keep: restartIfNeeded(); break;
            case Configs::Scene::ProfileAction::Disconnect:
                if (engine->connectionState() != ConnectionState::Idle) engine->stop(StopOptions{.manual = true, .interactive = interactive});
                break;
            case Configs::Scene::ProfileAction::Start:
            case Configs::Scene::ProfileAction::ListenersOnly: {
                int profileId = scene->profileId;
                if (scene->profileAction == Configs::Scene::ProfileAction::ListenersOnly) {
                    if (auto error = ListenerService::ListenersOnlyProfile(&profileId)) return error;
                }
                // A start while another profile runs switches to it in one step.
                if (running != nullptr && running->id == profileId) restartIfNeeded();
                else engine->start(StartRequest{profileId, interactive, engine->nextStartSerial()});
                break;
            }
        }

        settings->active_scene_id = scene->id;
        settings->Save();
        MW_show_log(tr("[Scene] Applied %1: %2").arg(scene->name, Summary(*scene)));
        return std::nullopt;
    }
} // namespace Engine::SceneService
