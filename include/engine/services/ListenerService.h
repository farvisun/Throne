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

    // Main thread. Adds it (id < 0) or saves an edit; refuses one with a Problem(). Notes a restart while the core runs.
    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Listener> &listener);

    // Main thread. Notes a restart while the core runs and it was enabled.
    std::optional<ServiceError> Delete(int listenerId);

    // Main thread.
    void Reorder(const QList<int> &idsInOrder);
} // namespace Engine::ListenerService
