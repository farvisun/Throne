#include "include/global/DevToolProxy.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QVersionNumber>

#include <algorithm>

#include "include/global/Configs.hpp"

namespace DevToolProxy {
    namespace {
        QMutex backupMutex;

        QString tr(const char *text) {
            return QCoreApplication::translate("DevToolProxy", text);
        }

        // An app started from the Dock or Finder gets a bare PATH; package managers live elsewhere.
        QStringList searchPaths() {
            QStringList paths = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
            const QString home = QDir::homePath();
            QStringList extras = {QStringLiteral("/opt/homebrew/bin"), QStringLiteral("/usr/local/bin"), QStringLiteral("/usr/bin"),
                                  home + QStringLiteral("/.volta/bin"), home + QStringLiteral("/.asdf/shims"), home + QStringLiteral("/.local/bin")};
            // nvm keeps one folder per Node version; the newest goes first.
            QDir nvm(home + QStringLiteral("/.nvm/versions/node"));
            auto versions = nvm.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            std::sort(versions.begin(), versions.end(), [](const QString &a, const QString &b) {
                return QVersionNumber::fromString(a.mid(1)) > QVersionNumber::fromString(b.mid(1));
            });
            for (const auto &version : versions) extras << nvm.filePath(version + QStringLiteral("/bin"));
            for (const auto &extra : extras) {
                if (!paths.contains(extra)) paths << extra;
            }
            return paths;
        }

        QString findTool(const QStringList &names) {
            const auto paths = searchPaths();
            for (const auto &name : names) {
                if (const auto found = QStandardPaths::findExecutable(name, paths); !found.isEmpty()) return found;
            }
            return {};
        }

        struct Run {
            bool started = false;
            int exitCode = -1;
            QString out;
            QString err;
        };

        Run run(const QString &program, const QStringList &args) {
            Run result;
            if (program.isEmpty()) return result;
            QProcess process;
            auto env = QProcessEnvironment::systemEnvironment();
            // npm is a node script: its interpreter sits next to it, often not on the inherited PATH.
            QStringList path = searchPaths();
            path.prepend(QFileInfo(program).absolutePath());
            env.insert(QStringLiteral("PATH"), path.join(QDir::listSeparator()));
            process.setProcessEnvironment(env);
            process.start(program, args);
            if (!process.waitForStarted(5000)) return result;
            result.started = true;
            if (!process.waitForFinished(20000)) {
                process.kill();
                process.waitForFinished(2000);
                result.err = tr("Timed out.");
                return result;
            }
            result.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
            result.out = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
            result.err = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
            return result;
        }

        QString gitPath() { return findTool({QStringLiteral("git")}); }
        QString npmPath() { return findTool({QStringLiteral("npm")}); }

        // pip's own entry point, or the interpreter that carries it.
        QStringList pipCommand() {
            if (const auto pip = findTool({QStringLiteral("pip3"), QStringLiteral("pip")}); !pip.isEmpty()) return {pip};
            if (const auto python = findTool({QStringLiteral("python3"), QStringLiteral("python")}); !python.isEmpty())
                return {python, QStringLiteral("-m"), QStringLiteral("pip")};
            return {};
        }

        Run pip(const QStringList &args) {
            const auto command = pipCommand();
            if (command.isEmpty()) return {};
            return run(command.first(), command.mid(1) + args);
        }

        QString dockerConfigPath() {
            const QString dir = qEnvironmentVariableIsEmpty("DOCKER_CONFIG") ? QDir::homePath() + QStringLiteral("/.docker")
                                                                             : qEnvironmentVariable("DOCKER_CONFIG");
            return dir + QStringLiteral("/config.json");
        }

        QJsonObject readJson(const QString &path, bool *ok) {
            *ok = true;
            QFile file(path);
            if (!file.exists()) return {};
            if (!file.open(QIODevice::ReadOnly)) {
                *ok = false;
                return {};
            }
            QJsonParseError parseError{};
            const auto doc = QJsonDocument::fromJson(file.readAll(), &parseError);
            if (parseError.error != QJsonParseError::NoError || (!doc.isNull() && !doc.isObject())) {
                *ok = false;
                return {};
            }
            return doc.object();
        }

        bool writeJson(const QString &path, const QJsonObject &object, QString *error) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
                if (error) *error = tr("Could not write %1.").arg(QDir::toNativeSeparators(path));
                return false;
            }
            return true;
        }

        QString backupPath() {
            return Configs::GetBasePath() + QStringLiteral("/dev-proxy-backup.json");
        }

        QString toolKey(Tool tool) {
            switch (tool) {
                case Tool::Git: return QStringLiteral("git");
                case Tool::Npm: return QStringLiteral("npm");
                case Tool::Pip: return QStringLiteral("pip");
                case Tool::Docker: return QStringLiteral("docker");
            }
            return {};
        }

        // Each tool's keys and their values before Apply; null for a key that was unset.
        QJsonObject loadBackups() {
            bool ok = false;
            return readJson(backupPath(), &ok);
        }

        bool saveBackups(const QJsonObject &backups, QString *error) {
            return writeJson(backupPath(), backups, error);
        }

        // git and npm print nothing or "null"/"undefined" for an unset key.
        QString cleanValue(const Run &result) {
            if (result.exitCode != 0) return {};
            const QString value = result.out.trimmed();
            if (value == QLatin1String("null") || value == QLatin1String("undefined")) return {};
            return value;
        }

        QString gitGet(const QString &key) {
            return cleanValue(run(gitPath(), {QStringLiteral("config"), QStringLiteral("--global"), QStringLiteral("--get"), key}));
        }

        bool gitSet(const QString &key, const QJsonValue &value, QString *error) {
            const Run result = value.isString()
                                   ? run(gitPath(), {QStringLiteral("config"), QStringLiteral("--global"), key, value.toString()})
                                   : run(gitPath(), {QStringLiteral("config"), QStringLiteral("--global"), QStringLiteral("--unset"), key});
            // --unset exits 5 when the key is already absent.
            if (result.exitCode == 0 || (!value.isString() && result.exitCode == 5)) return true;
            if (error) *error = result.err.isEmpty() ? tr("git config failed.") : result.err;
            return false;
        }

        // Read from the user config itself: `npm config get` refuses a proxy that carries a login ("protected").
        QString npmGet(const QString &key) {
            const QString path = qEnvironmentVariableIsEmpty("NPM_CONFIG_USERCONFIG") ? QDir::homePath() + QStringLiteral("/.npmrc")
                                                                                      : qEnvironmentVariable("NPM_CONFIG_USERCONFIG");
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
            QString value;
            while (!file.atEnd()) {
                const QString line = QString::fromUtf8(file.readLine()).trimmed();
                if (line.startsWith(u'#') || line.startsWith(u';')) continue;
                const auto eq = line.indexOf(u'=');
                if (eq > 0 && line.left(eq).trimmed() == key) value = line.mid(eq + 1).trimmed();
            }
            if (value.size() >= 2 && (value.startsWith(u'"') || value.startsWith(u'\'')) && value.endsWith(value.front())) value = value.mid(1, value.size() - 2);
            return value;
        }

        bool npmSet(const QString &key, const QJsonValue &value, QString *error) {
            const Run result = value.isString() ? run(npmPath(), {QStringLiteral("config"), QStringLiteral("set"), key, value.toString()})
                                                : run(npmPath(), {QStringLiteral("config"), QStringLiteral("delete"), key});
            if (result.exitCode == 0) return true;
            if (error) *error = result.err.isEmpty() ? tr("npm config failed.") : result.err;
            return false;
        }

        QString pipGet() {
            return cleanValue(pip({QStringLiteral("config"), QStringLiteral("--user"), QStringLiteral("get"), QStringLiteral("global.proxy")}));
        }

        bool pipSet(const QJsonValue &value, QString *error) {
            const Run result = value.isString()
                                   ? pip({QStringLiteral("config"), QStringLiteral("--user"), QStringLiteral("set"), QStringLiteral("global.proxy"),
                                          value.toString()})
                                   : pip({QStringLiteral("config"), QStringLiteral("--user"), QStringLiteral("unset"), QStringLiteral("global.proxy")});
            // unset fails when the key is absent, which is the goal anyway.
            if (result.exitCode == 0 || (!value.isString() && result.started)) return true;
            if (error) *error = result.err.isEmpty() ? tr("pip config failed.") : result.err;
            return false;
        }

        const QStringList &gitKeys() {
            static const QStringList keys = {QStringLiteral("http.proxy"), QStringLiteral("https.proxy")};
            return keys;
        }

        const QStringList &npmKeys() {
            static const QStringList keys = {QStringLiteral("proxy"), QStringLiteral("https-proxy")};
            return keys;
        }

        // The values Apply would overwrite, as they are now.
        QJsonObject currentValues(Tool tool, bool *ok) {
            *ok = true;
            QJsonObject values;
            const auto put = [&values](const QString &key, const QString &value) {
                values.insert(key, value.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(value));
            };
            switch (tool) {
                case Tool::Git:
                    for (const auto &key : gitKeys()) put(key, gitGet(key));
                    break;
                case Tool::Npm:
                    for (const auto &key : npmKeys()) put(key, npmGet(key));
                    break;
                case Tool::Pip: put(QStringLiteral("global.proxy"), pipGet()); break;
                case Tool::Docker: {
                    const auto config = readJson(dockerConfigPath(), ok);
                    const auto proxies = config.value(QStringLiteral("proxies")).toObject();
                    values.insert(QStringLiteral("default"), proxies.contains(QStringLiteral("default")) ? proxies.value(QStringLiteral("default"))
                                                                                                         : QJsonValue(QJsonValue::Null));
                    break;
                }
            }
            return values;
        }

        bool writeValues(Tool tool, const QJsonObject &values, QString *error) {
            switch (tool) {
                case Tool::Git:
                    for (auto it = values.begin(); it != values.end(); ++it) {
                        if (!gitSet(it.key(), it.value(), error)) return false;
                    }
                    return true;
                case Tool::Npm:
                    for (auto it = values.begin(); it != values.end(); ++it) {
                        if (!npmSet(it.key(), it.value(), error)) return false;
                    }
                    return true;
                case Tool::Pip: return pipSet(values.value(QStringLiteral("global.proxy")), error);
                case Tool::Docker: {
                    bool ok = false;
                    auto config = readJson(dockerConfigPath(), &ok);
                    if (!ok) {
                        if (error) *error = tr("%1 is not valid JSON; left unchanged.").arg(QDir::toNativeSeparators(dockerConfigPath()));
                        return false;
                    }
                    auto proxies = config.value(QStringLiteral("proxies")).toObject();
                    const auto value = values.value(QStringLiteral("default"));
                    if (value.isObject()) proxies.insert(QStringLiteral("default"), value);
                    else proxies.remove(QStringLiteral("default"));
                    if (proxies.isEmpty()) config.remove(QStringLiteral("proxies"));
                    else config.insert(QStringLiteral("proxies"), proxies);
                    return writeJson(dockerConfigPath(), config, error);
                }
            }
            return false;
        }
    } // namespace

    QList<Tool> AllTools() {
        return {Tool::Git, Tool::Npm, Tool::Pip, Tool::Docker};
    }

    QString ToolName(Tool tool) {
        switch (tool) {
            case Tool::Git: return QStringLiteral("git");
            case Tool::Npm: return QStringLiteral("npm");
            case Tool::Pip: return QStringLiteral("pip");
            case Tool::Docker: return QStringLiteral("Docker");
        }
        return {};
    }

    QString ToolNote(Tool tool) {
        switch (tool) {
            case Tool::Git: return tr("git config --global http.proxy and https.proxy");
            case Tool::Npm: return tr("npm config proxy and https-proxy; Yarn 1 reads them too");
            case Tool::Pip: return tr("pip config --user global.proxy");
            case Tool::Docker:
                return tr("proxies.default in ~/.docker/config.json, for containers; image pulls use Docker Desktop's own proxy setting");
        }
        return {};
    }

    Status Probe(Tool tool) {
        Status status;
        switch (tool) {
            case Tool::Git: status.available = !gitPath().isEmpty(); break;
            case Tool::Npm: status.available = !npmPath().isEmpty(); break;
            case Tool::Pip: status.available = !pipCommand().isEmpty(); break;
            case Tool::Docker:
                status.available = !findTool({QStringLiteral("docker")}).isEmpty() || QFileInfo::exists(QFileInfo(dockerConfigPath()).absolutePath());
                break;
        }
        if (status.available) {
            bool ok = false;
            const auto values = currentValues(tool, &ok);
            switch (tool) {
                case Tool::Git: status.proxy = values.value(QStringLiteral("http.proxy")).toString(); break;
                case Tool::Npm: status.proxy = values.value(QStringLiteral("proxy")).toString(); break;
                case Tool::Pip: status.proxy = values.value(QStringLiteral("global.proxy")).toString(); break;
                case Tool::Docker:
                    status.proxy = values.value(QStringLiteral("default")).toObject().value(QStringLiteral("httpProxy")).toString();
                    break;
            }
        }
        QMutexLocker lock(&backupMutex);
        status.backedUp = loadBackups().contains(toolKey(tool));
        return status;
    }

    QString ProxyFor(Tool tool, const ProxyEndpoints::Endpoint &endpoint) {
        if (tool == Tool::Docker) return endpoint.urlVia(QStringLiteral("http"), QStringLiteral("host.docker.internal"));
        return endpoint.url(QStringLiteral("http"));
    }

    bool Apply(Tool tool, const ProxyEndpoints::Endpoint &endpoint, QString *error) {
        bool ok = false;
        const auto before = currentValues(tool, &ok);
        if (!ok) {
            if (error) *error = tr("Could not read the current settings.");
            return false;
        }
        {
            QMutexLocker lock(&backupMutex);
            auto backups = loadBackups();
            if (!backups.contains(toolKey(tool))) {
                backups.insert(toolKey(tool), before);
                if (!saveBackups(backups, error)) return false;
            }
        }
        const QString url = ProxyFor(tool, endpoint);
        QJsonObject values;
        switch (tool) {
            case Tool::Git:
                for (const auto &key : gitKeys()) values.insert(key, url);
                break;
            case Tool::Npm:
                for (const auto &key : npmKeys()) values.insert(key, url);
                break;
            case Tool::Pip: values.insert(QStringLiteral("global.proxy"), url); break;
            case Tool::Docker:
                values.insert(QStringLiteral("default"), QJsonObject{{QStringLiteral("httpProxy"), url},
                                                                     {QStringLiteral("httpsProxy"), url},
                                                                     {QStringLiteral("noProxy"), QString::fromLatin1(ProxyEndpoints::kNoProxy)}});
                break;
        }
        return writeValues(tool, values, error);
    }

    bool Undo(Tool tool, QString *error) {
        QMutexLocker lock(&backupMutex);
        auto backups = loadBackups();
        if (!backups.contains(toolKey(tool))) {
            if (error) *error = tr("Nothing to restore.");
            return false;
        }
        if (!writeValues(tool, backups.value(toolKey(tool)).toObject(), error)) return false;
        backups.remove(toolKey(tool));
        return saveBackups(backups, error);
    }

    QString MaskCredentials(const QString &url) {
        QUrl parsed(url);
        if (!parsed.isValid() || parsed.userInfo().isEmpty()) return url;
        parsed.setUserInfo(QStringLiteral("***"));
        return parsed.toString();
    }
} // namespace DevToolProxy
