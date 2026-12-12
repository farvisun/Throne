#include "include/engine/services/ListenerService.h"

#include <QCoreApplication>
#include <QHostAddress>

#include "include/configs/AutoSelectorPlan.h"
#include "include/configs/outbounds/custom.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ListenersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/services/ProfileService.h"

namespace Engine::ListenerService {
    namespace {
        // A listener change applies at once: the running profile restarts with it, or, while a start or stop is still
        // under way, the restart hint asks for it.
        void applyToRunning() {
            auto *engine = host();
            if (engine == nullptr || engine->connectionState() == ConnectionState::Idle) return;
            engine->noteRestartNeeded(RestartReason::Settings);
            if (engine->connectionState() == ConnectionState::Running) engine->connection()->applyPendingRestart();
        }

        // A copy of the stored listener, so a caller's edit of the shared object does not hide the old state.
        std::shared_ptr<Configs::Listener> storedCopy(int id) {
            if (id < 0) return nullptr;
            const auto stored = Configs::dataManager->listenersRepo->GetListener(id);
            return stored != nullptr ? std::make_shared<Configs::Listener>(*stored) : nullptr;
        }
    } // namespace

    QString Problem(const Configs::Listener &listener) {
        if (listener.port < 1 || listener.port > 65535) return QCoreApplication::translate("ListenerService", "Pick a port between 1 and 65535.");
        const auto listen = listener.listen.trimmed();
        if (!listen.isEmpty() && QHostAddress(listen).isNull()) return QCoreApplication::translate("ListenerService", "The listen address must be an IP address.");
        if (listener.username.isEmpty() != listener.password.isEmpty()) return QCoreApplication::translate("ListenerService", "Set both a username and a password, or neither.");

        const auto &settings = *Configs::dataManager->settingsRepo;
        if (!settings.disable_mixed_inbound && listener.port == settings.inbound_socks_port)
            return QCoreApplication::translate("ListenerService", "Port %1 is already the main mixed inbound's port.").arg(listener.port);
        if (listener.port == settings.core_dns_in_port) return QCoreApplication::translate("ListenerService", "Port %1 is already the core DNS inbound's port.").arg(listener.port);
        for (const auto &other : Configs::dataManager->listenersRepo->GetAllListeners()) {
            if (other->id == listener.id || other->port != listener.port) continue;
            return QCoreApplication::translate("ListenerService", "Port %1 is already used by listener \"%2\".").arg(listener.port).arg(other->DisplayName());
        }

        if (listener.targetID < 0) return QCoreApplication::translate("ListenerService", "Pick the profile its traffic goes through.");
        const auto target = Configs::dataManager->profilesRepo->GetProfile(listener.targetID);
        if (target == nullptr || target->outbound == nullptr) return QCoreApplication::translate("ListenerService", "The profile it goes through no longer exists; pick another one.");
        const bool fullConfig = target->type == QLatin1String("custom") && target->Custom() != nullptr &&
                                target->Custom()->type == Configs::Custom::CustomFullConfig;
        if (target->outbound->IsExtraCore() || fullConfig)
            return QCoreApplication::translate("ListenerService", "A profile that uses an extra core or is a full config cannot be a listener's target.");
        if (target->type == QLatin1String("chain") && Configs::RunningSelectorOf(target) != nullptr)
            return QCoreApplication::translate("ListenerService", "A chain that holds an auto selector cannot be a listener's target.");
        if (target->type == QLatin1String("autoselector") && !Configs::SelectorRunsUnwrapped(target))
            return QCoreApplication::translate("ListenerService", "This auto selector's group puts a front or landing proxy around it, so it can only be started.");
        return {};
    }

    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Listener> &listener) {
        ENGINE_CHECK_MAIN_THREAD();
        if (listener == nullptr) return ServiceError{400, QStringLiteral("bad_request"), QCoreApplication::translate("ListenerService", "No listener given")};
        if (const auto problem = Problem(*listener); !problem.isEmpty()) {
            return ServiceError{400, QStringLiteral("bad_request"), problem};
        }
        // A listener off before and after changes nothing the core runs.
        const auto before = storedCopy(listener->id);
        const bool affectsRun = listener->enabled || (before != nullptr && before->enabled);
        auto saved = listener;
        const bool ok = saved->id < 0 ? Configs::dataManager->listenersRepo->AddListener(saved)
                                      : Configs::dataManager->listenersRepo->Save(saved);
        if (!ok) return ServiceError{500, QStringLiteral("internal"), QCoreApplication::translate("ListenerService", "Could not save the listener")};
        if (affectsRun) applyToRunning();
        EngineEvents::ListenersChanged();
        return std::nullopt;
    }

    std::optional<ServiceError> Delete(int listenerId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto listener = Configs::dataManager->listenersRepo->GetListener(listenerId);
        if (listener == nullptr) return ServiceError{404, QStringLiteral("not_found"), QCoreApplication::translate("ListenerService", "No such listener")};
        const bool wasEnabled = listener->enabled;
        Configs::dataManager->listenersRepo->DeleteListener(listenerId);
        if (wasEnabled) applyToRunning();
        EngineEvents::ListenersChanged();
        return std::nullopt;
    }

    std::optional<ServiceError> StartListenersOnly(int *profileId) {
        ENGINE_CHECK_MAIN_THREAD();
        auto *engine = host();
        if (engine == nullptr) return ServiceError{503, QStringLiteral("unavailable"), QCoreApplication::translate("ListenerService", "Throne is not ready yet")};
        if (engine->connectionState() != ConnectionState::Idle) {
            return ServiceError{409, QStringLiteral("busy"),
                                QCoreApplication::translate("ListenerService", "A profile is already connected; the listeners run with it.")};
        }
        if (Configs::dataManager->listenersRepo->GetEnabledListeners().isEmpty()) {
            return ServiceError{409, QStringLiteral("no_listeners"), QCoreApplication::translate("ListenerService", "Turn on a listener first.")};
        }
        int id = -1;
        if (auto error = ListenersOnlyProfile(&id)) return error;
        if (profileId != nullptr) *profileId = id;
        engine->start(StartRequest{id, true, engine->nextStartSerial()});
        return std::nullopt;
    }

    std::optional<ServiceError> ListenersOnlyProfile(int *profileId) {
        ENGINE_CHECK_MAIN_THREAD();
        auto profile = Configs::dataManager->profilesRepo->GetProfileByName(QString::fromLatin1(kListenersOnlyProfileName));
        if (profile != nullptr && (profile->type != QLatin1String("direct") ||
                                   Configs::dataManager->groupsRepo->GetGroup(profile->gid) == nullptr)) {
            profile = nullptr;
        }
        if (profile == nullptr) {
            int gid = Configs::dataManager->settingsRepo->current_group;
            if (Configs::dataManager->groupsRepo->GetGroup(gid) == nullptr) {
                const auto order = Configs::dataManager->groupsRepo->GetGroupsTabOrder();
                if (order.isEmpty()) return ServiceError{409, QStringLiteral("no_group"), QCoreApplication::translate("ListenerService", "There is no group to add the direct profile to")};
                gid = order.first();
            }
            profile = Configs::ProfilesRepo::NewProfile(QStringLiteral("direct"));
            if (profile == nullptr || profile->outbound == nullptr) {
                return ServiceError{500, QStringLiteral("internal"), QCoreApplication::translate("ListenerService", "Could not create the direct profile")};
            }
            profile->outbound->name = QString::fromLatin1(kListenersOnlyProfileName);
            if (auto error = ProfileService::Add(profile, gid)) return error;
        }
        if (profileId != nullptr) *profileId = profile->id;
        return std::nullopt;
    }

    void Reorder(const QList<int> &idsInOrder) {
        ENGINE_CHECK_MAIN_THREAD();
        Configs::dataManager->listenersRepo->UpdateListenersOrder(idsInOrder);
        EngineEvents::ListenersChanged();
    }
} // namespace Engine::ListenerService
