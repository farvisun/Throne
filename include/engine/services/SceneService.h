#pragma once

#include <memory>
#include <optional>

#include <QList>
#include <QString>

#include "include/engine/services/ServiceTypes.h"

namespace Configs {
    class Scene;
}

namespace Engine::SceneService {
    // What applying it changes, in one line: "Starts Work VPN · Routing: Office · Tun on · 2 listeners on".
    QString Summary(const Configs::Scene &scene);

    // Why it cannot be applied as it is (a profile, routing profile or listener it names is gone). Empty when fine.
    QString Problem(const Configs::Scene &scene);

    // Main thread. Adds it (id < 0) or saves an edit.
    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Scene> &scene);

    // Main thread.
    void Delete(int sceneId);

    // Main thread.
    void Reorder(const QList<int> &idsInOrder);

    // The current setup as an unsaved scene: the running profile (or none), routing profile, Tun, system proxy and the
    // listeners that are on.
    Configs::Scene Capture();

    // Main thread. Sets the listeners, routing profile, Tun and system proxy without restarting, then starts, stops or
    // restarts once. Unattended callers (interactive false) get no dialog or elevation prompt.
    std::optional<ServiceError> Apply(int sceneId, bool interactive = true);
} // namespace Engine::SceneService
