#pragma once

#include <memory>
#include <optional>

#include <QList>
#include <QString>

#include "include/engine/services/ServiceTypes.h"

namespace Configs {
    class Listener;
}

namespace Engine::ListenerService {
    // Why listener cannot be saved as it is: a bad port, a clash with another inbound, or no usable target. Empty when fine.
    QString Problem(const Configs::Listener &listener);

    // Main thread. Adds it (id < 0) or saves an edit; refuses one with a Problem(). A running profile restarts with it when it
    // is or was enabled.
    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Listener> &listener);

    // Main thread. A running profile restarts without it when it was enabled.
    std::optional<ServiceError> Delete(int listenerId);

    // Main thread.
    void Reorder(const QList<int> &idsInOrder);

    // The direct profile "listeners only" starts: everything but the listeners' traffic leaves directly. Found by its fixed
    // name, else created in the current group.
    inline constexpr auto kListenersOnlyProfileName = "Direct (listeners only)";

    // Main thread. That direct profile's id, creating it when missing.
    std::optional<ServiceError> ListenersOnlyProfile(int *profileId);

    // Main thread. Starts the listeners without a proxy profile of their own, through that direct profile; refused while
    // something runs or no listener is enabled. *profileId gets the profile started.
    std::optional<ServiceError> StartListenersOnly(int *profileId = nullptr);
} // namespace Engine::ListenerService
