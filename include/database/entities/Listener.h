#pragma once

#include <QString>

namespace Configs {
    // An extra mixed (SOCKS4/5 + HTTP CONNECT) inbound whose traffic leaves through targetID instead of the started profile.
    // Routing rules still apply to it: only what they send to "proxy", and the route's final, go to the target.
    class Listener {
    public:
        int id = -1;
        QString name;
        bool enabled = true;
        QString listen = "127.0.0.1";
        int port = 0;
        QString username;
        QString password;
        // A profile id; -1 while none is picked.
        int targetID = -1;

        // The sing-box inbound tag; route rules may name it in their inbound condition.
        [[nodiscard]] QString Tag() const { return TagOf(id); }
        static QString TagOf(int id) { return QStringLiteral("listener-%1").arg(id); }

        [[nodiscard]] bool HasAuth() const { return !username.isEmpty(); }

        // "name" or, without one, "address:port".
        [[nodiscard]] QString DisplayName() const;

        // The host a client on this machine reaches it at: a wildcard listen address reads as loopback.
        [[nodiscard]] QString ClientHost() const;

        // scheme://[user:pass@]host:port for "socks5" or "http".
        [[nodiscard]] QString ProxyUrl(const QString &scheme) const;
    };
} // namespace Configs
