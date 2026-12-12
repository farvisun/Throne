#include "include/engine/services/ListenerService.h"

#include <QCoreApplication>
#include <QHostAddress>

#include "include/configs/outbounds/custom.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/ThreadCheck.h"

namespace Engine::ListenerService {
    namespace {
        bool coreRunning() {
            auto *engine = host();
            return engine != nullptr && engine->connectionState() != ConnectionState::Idle;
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
        if (target->type == QLatin1String("autoselector")) return QCoreApplication::translate("ListenerService", "An auto selector cannot be a listener's target yet.");
        return {};
    }

    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Listener> &listener) {
        ENGINE_CHECK_MAIN_THREAD();
        if (listener == nullptr) return ServiceError{400, QStringLiteral("bad_request"), QCoreApplication::translate("ListenerService", "No listener given")};
        if (const auto problem = Problem(*listener); !problem.isEmpty()) {
            return ServiceError{400, QStringLiteral("bad_request"), problem};
        }
        auto saved = listener;
        const bool ok = saved->id < 0 ? Configs::dataManager->listenersRepo->AddListener(saved)
                                      : Configs::dataManager->listenersRepo->Save(saved);
        if (!ok) return ServiceError{500, QStringLiteral("internal"), QCoreApplication::translate("ListenerService", "Could not save the listener")};
        if (coreRunning()) host()->noteRestartNeeded(RestartReason::Settings);
        EngineEvents::ListenersChanged();
        return std::nullopt;
    }

    std::optional<ServiceError> Delete(int listenerId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto listener = Configs::dataManager->listenersRepo->GetListener(listenerId);
        if (listener == nullptr) return ServiceError{404, QStringLiteral("not_found"), QCoreApplication::translate("ListenerService", "No such listener")};
        const bool wasEnabled = listener->enabled;
        Configs::dataManager->listenersRepo->DeleteListener(listenerId);
        if (wasEnabled && coreRunning()) host()->noteRestartNeeded(RestartReason::Settings);
        EngineEvents::ListenersChanged();
        return std::nullopt;
    }

    void Reorder(const QList<int> &idsInOrder) {
        ENGINE_CHECK_MAIN_THREAD();
        Configs::dataManager->listenersRepo->UpdateListenersOrder(idsInOrder);
        EngineEvents::ListenersChanged();
    }
} // namespace Engine::ListenerService
