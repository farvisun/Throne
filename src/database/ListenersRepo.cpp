#include "include/database/ListenersRepo.h"

#include <QMutexLocker>
#include <QUrl>

namespace Configs {
    QString Listener::DisplayName() const {
        if (!name.trimmed().isEmpty()) return name.trimmed();
        return QStringLiteral("%1:%2").arg(listen).arg(port);
    }

    QString Listener::ClientHost() const {
        if (listen == QLatin1String("0.0.0.0") || listen.isEmpty()) return QStringLiteral("127.0.0.1");
        if (listen == QLatin1String("::")) return QStringLiteral("[::1]");
        if (listen.contains(u':')) return QStringLiteral("[%1]").arg(listen);
        return listen;
    }

    QString Listener::ProxyUrl(const QString &scheme) const {
        QString auth;
        if (HasAuth()) {
            auth = QString::fromUtf8(QUrl::toPercentEncoding(username)) + u':' +
                   QString::fromUtf8(QUrl::toPercentEncoding(password)) + u'@';
        }
        return QStringLiteral("%1://%2%3:%4").arg(scheme, auth, ClientHost()).arg(port);
    }

    ListenersRepo::ListenersRepo(Database &database) : db(database) {
        createTables();
    }

    void ListenersRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS listeners (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                enabled INTEGER NOT NULL DEFAULT 1,
                listen TEXT NOT NULL DEFAULT '127.0.0.1',
                port INTEGER NOT NULL DEFAULT 0,
                username TEXT NOT NULL DEFAULT '',
                password TEXT NOT NULL DEFAULT '',
                target_id INTEGER NOT NULL DEFAULT -1,
                sort_order INTEGER NOT NULL DEFAULT 0
            )
        )");
    }

    void ListenersRepo::saveToDatabase(const Listener *listener) const {
        // sort_order lives on the row, not the entity: preserved on update, appended on insert.
        db.exec(
            "INSERT OR REPLACE INTO listeners "
            "(id, name, enabled, listen, port, username, password, target_id, sort_order) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, "
            "COALESCE((SELECT sort_order FROM listeners WHERE id = ?), "
            "(SELECT COALESCE(MAX(sort_order), 0) + 1 FROM listeners)))",
            listener->id,
            listener->name.toStdString(),
            listener->enabled ? 1 : 0,
            listener->listen.toStdString(),
            listener->port,
            listener->username.toStdString(),
            listener->password.toStdString(),
            listener->targetID,
            listener->id);
    }

    std::shared_ptr<Listener> ListenersRepo::listenerFromRow(SQLite::Statement &stmt) {
        auto listener = std::make_shared<Listener>();
        listener->id = stmt.getColumn(0).getInt();
        listener->name = QString::fromStdString(stmt.getColumn(1).getString());
        listener->enabled = stmt.getColumn(2).getInt() != 0;
        listener->listen = QString::fromStdString(stmt.getColumn(3).getString());
        listener->port = stmt.getColumn(4).getInt();
        listener->username = QString::fromStdString(stmt.getColumn(5).getString());
        listener->password = QString::fromStdString(stmt.getColumn(6).getString());
        listener->targetID = stmt.getColumn(7).getInt();
        return listener;
    }

    int ListenersRepo::NewListenerID() const {
        auto query = db.query("UPDATE entity_ids SET listener_last_id = listener_last_id + 1 RETURNING listener_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool ListenersRepo::AddListener(std::shared_ptr<Listener> &listener) {
        if (!listener || listener->id >= 0) return false;
        listener->id = NewListenerID();
        if (listener->id <= 0) return false;
        QMutexLocker locker(&mutex);
        identityMap[listener->id] = std::weak_ptr<Listener>(listener);
        saveToDatabase(listener.get());
        return true;
    }

    namespace {
        constexpr auto kSelect = "SELECT id, name, enabled, listen, port, username, password, target_id FROM listeners";
    }

    std::shared_ptr<Listener> ListenersRepo::GetListener(int id) const {
        QMutexLocker locker(&mutex);
        if (auto it = identityMap.find(id); it != identityMap.end()) {
            if (auto shared = it->second.lock()) return shared;
            identityMap.erase(it);
        }
        auto query = db.query(std::string(kSelect) + " WHERE id = ?", id);
        if (!query || !query->executeStep()) return nullptr;
        auto listener = listenerFromRow(*query);
        identityMap[id] = std::weak_ptr<Listener>(listener);
        return listener;
    }

    QList<std::shared_ptr<Listener>> ListenersRepo::GetAllListeners() const {
        QList<std::shared_ptr<Listener>> listeners;
        auto query = db.query(std::string(kSelect) + " ORDER BY sort_order, id");
        if (!query) return listeners;

        QMutexLocker locker(&mutex);
        while (query->executeStep()) {
            const int id = query->getColumn(0).getInt();
            if (auto it = identityMap.find(id); it != identityMap.end()) {
                if (auto shared = it->second.lock()) {
                    listeners.append(shared);
                    continue;
                }
                identityMap.erase(it);
            }
            auto listener = listenerFromRow(*query);
            identityMap[id] = std::weak_ptr<Listener>(listener);
            listeners.append(listener);
        }
        return listeners;
    }

    QList<std::shared_ptr<Listener>> ListenersRepo::GetEnabledListeners() const {
        QList<std::shared_ptr<Listener>> enabled;
        for (const auto &listener : GetAllListeners()) {
            if (listener->enabled) enabled.append(listener);
        }
        return enabled;
    }

    bool ListenersRepo::Save(const std::shared_ptr<Listener> &listener) {
        if (!listener || listener->id < 0) return false;
        QMutexLocker locker(&mutex);
        identityMap[listener->id] = std::weak_ptr<Listener>(listener);
        saveToDatabase(listener.get());
        return true;
    }

    void ListenersRepo::DeleteListener(int id) {
        QMutexLocker locker(&mutex);
        identityMap.erase(id);
        db.exec("DELETE FROM listeners WHERE id = ?", id);
    }

    void ListenersRepo::UpdateListenersOrder(const QList<int> &idsInOrder) {
        for (int i = 0; i < idsInOrder.size(); ++i) {
            db.exec("UPDATE listeners SET sort_order = ? WHERE id = ?", i + 1, idsInOrder[i]);
        }
    }
} // namespace Configs
