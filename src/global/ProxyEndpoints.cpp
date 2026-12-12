#include "include/global/ProxyEndpoints.hpp"

#include <QCoreApplication>
#include <QUrl>

#include "include/database/DatabaseManager.h"
#include "include/database/ListenersRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Listener.h"

namespace ProxyEndpoints {
    namespace {
        QString clientHost(const QString &listen) {
            if (listen.isEmpty() || listen == QLatin1String("0.0.0.0")) return QStringLiteral("127.0.0.1");
            if (listen == QLatin1String("::")) return QStringLiteral("[::1]");
            if (listen.contains(u':') && !listen.startsWith(u'[')) return QStringLiteral("[%1]").arg(listen);
            return listen;
        }

        // Single quotes keep a POSIX or fish shell from expanding anything; a quote inside is closed, escaped, reopened.
        QString posixQuote(const QString &text) {
            QString quoted = text;
            quoted.replace(QStringLiteral("'"), QStringLiteral("'\\''"));
            return u'\'' + quoted + u'\'';
        }

        QString powershellQuote(const QString &text) {
            QString quoted = text;
            quoted.replace(QStringLiteral("'"), QStringLiteral("''"));
            return u'\'' + quoted + u'\'';
        }

        const QStringList &variables() {
            static const QStringList names = {QStringLiteral("http_proxy"), QStringLiteral("https_proxy"), QStringLiteral("all_proxy"),
                                              QStringLiteral("no_proxy")};
            return names;
        }
    } // namespace

    QString Endpoint::url(const QString &scheme) const {
        return urlVia(scheme, host);
    }

    QString Endpoint::urlVia(const QString &scheme, const QString &otherHost) const {
        QString auth;
        if (!username.isEmpty()) {
            auth = QString::fromUtf8(QUrl::toPercentEncoding(username)) + u':' + QString::fromUtf8(QUrl::toPercentEncoding(password)) + u'@';
        }
        return QStringLiteral("%1://%2%3:%4").arg(scheme, auth, otherHost).arg(port);
    }

    QList<Endpoint> Available() {
        QList<Endpoint> out;
        if (Configs::dataManager == nullptr) return out;
        const auto &settings = Configs::dataManager->settingsRepo;
        if (!settings->disable_mixed_inbound) {
            Endpoint main;
            main.label = QCoreApplication::translate("ProxyEndpoints", "Main port");
            main.host = clientHost(settings->inbound_address);
            main.port = settings->inbound_socks_port;
            if (settings->inbound_auth) {
                main.username = settings->inbound_user;
                main.password = settings->inbound_pass;
            }
            out << main;
        }
        for (const auto &listener : Configs::dataManager->listenersRepo->GetEnabledListeners()) out << FromListener(*listener);
        return out;
    }

    Endpoint FromListener(const Configs::Listener &listener) {
        Endpoint endpoint;
        endpoint.label = listener.DisplayName();
        endpoint.host = listener.ClientHost();
        endpoint.port = listener.port;
        if (listener.HasAuth()) {
            endpoint.username = listener.username;
            endpoint.password = listener.password;
        }
        return endpoint;
    }

    QString ShellName(Shell shell) {
        switch (shell) {
            case Shell::Posix: return QStringLiteral("bash / zsh");
            case Shell::Fish: return QStringLiteral("fish");
            case Shell::PowerShell: return QStringLiteral("PowerShell");
            case Shell::Cmd: return QStringLiteral("Command Prompt");
        }
        return {};
    }

    QString SetSnippet(const Endpoint &endpoint, Shell shell) {
        const QStringList values = {endpoint.url(QStringLiteral("http")), endpoint.url(QStringLiteral("http")),
                                    endpoint.url(QStringLiteral("socks5h")), QString::fromLatin1(kNoProxy)};
        QStringList lines;
        for (int i = 0; i < variables().size(); ++i) {
            const QString &name = variables()[i];
            const QString &value = values[i];
            switch (shell) {
                case Shell::Posix:
                    lines << QStringLiteral("export %1=%2 %3=%2").arg(name, posixQuote(value), name.toUpper());
                    break;
                case Shell::Fish:
                    lines << QStringLiteral("set -gx %1 %2; set -gx %3 %2").arg(name, posixQuote(value), name.toUpper());
                    break;
                // Windows environment names ignore case.
                case Shell::PowerShell:
                    lines << QStringLiteral("$env:%1 = %2").arg(name.toUpper(), powershellQuote(value));
                    break;
                case Shell::Cmd:
                    // Quoted, set keeps & | < > literal; credentials are percent-encoded, so no quote can end it early.
                    lines << QStringLiteral("set \"%1=%2\"").arg(name.toUpper(), value);
                    break;
            }
        }
        return lines.join(u'\n') + u'\n';
    }

    QString UnsetSnippet(Shell shell) {
        QStringList names;
        for (const auto &name : variables()) names << name << name.toUpper();
        QStringList lines;
        switch (shell) {
            case Shell::Posix: lines << QStringLiteral("unset ") + names.join(u' '); break;
            case Shell::Fish:
                for (const auto &name : names) lines << QStringLiteral("set -e %1").arg(name);
                break;
            case Shell::PowerShell:
                for (const auto &name : variables()) lines << QStringLiteral("Remove-Item Env:%1 -ErrorAction SilentlyContinue").arg(name.toUpper());
                break;
            case Shell::Cmd:
                for (const auto &name : variables()) lines << QStringLiteral("set \"%1=\"").arg(name.toUpper());
                break;
        }
        return lines.join(u'\n') + u'\n';
    }
} // namespace ProxyEndpoints
