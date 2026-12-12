#pragma once

#include <QList>
#include <QString>

namespace Configs {
    // A saved setup the user switches to in one step: which profile runs, the routing profile, Tun, the system proxy and
    // which listeners are on. Each part can be left as it is.
    class Scene {
    public:
        enum class ProfileAction { Keep = 0, Start = 1, ListenersOnly = 2, Disconnect = 3 };
        // Tun and the system proxy.
        enum class Toggle { Keep = -1, Off = 0, On = 1 };

        int id = -1;
        QString name;
        ProfileAction profileAction = ProfileAction::Keep;
        int profileId = -1; // with ProfileAction::Start
        int routeId = -1;   // -1 keeps the current routing profile
        Toggle tun = Toggle::Keep;
        Toggle systemProxy = Toggle::Keep;
        // When set, exactly listenerIds are on afterwards; otherwise the listeners stay as they are.
        bool setListeners = false;
        QList<int> listenerIds;

        // The hotkey and menu id: "s<id>".
        [[nodiscard]] QString ActionId() const { return QStringLiteral("s%1").arg(id); }
    };
} // namespace Configs
