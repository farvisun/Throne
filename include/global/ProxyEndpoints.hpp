#pragma once

#include <QList>
#include <QString>

namespace Configs {
    class Listener;
}

// Where local apps can reach Throne as a proxy: the main mixed port and every enabled listener, with the
// snippets that point a terminal at one.
namespace ProxyEndpoints {
    struct Endpoint {
        QString label;    // "Main port" or the listener's name
        QString host;     // as a client on this machine dials it; IPv6 in brackets
        int port = 0;
        QString username; // empty without a login
        QString password;

        // scheme://user:pass@host:port, credentials percent-encoded.
        [[nodiscard]] QString url(const QString &scheme) const;
        // The same with host replaced, for a client elsewhere (a container, another device).
        [[nodiscard]] QString urlVia(const QString &scheme, const QString &otherHost) const;
    };

    // The main port unless the mixed inbound is off, then the enabled listeners in their order.
    QList<Endpoint> Available();

    Endpoint FromListener(const Configs::Listener &listener);

    enum class Shell { Posix, Fish, PowerShell, Cmd };

    QString ShellName(Shell shell);

    // Sets http(s)_proxy, all_proxy (socks5h) and no_proxy, upper- and lower-case where the shell tells them apart.
    QString SetSnippet(const Endpoint &endpoint, Shell shell);

    // Clears what SetSnippet sets.
    QString UnsetSnippet(Shell shell);

    inline constexpr auto kNoProxy = "localhost,127.0.0.1,::1";
} // namespace ProxyEndpoints
