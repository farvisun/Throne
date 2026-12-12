#pragma once

#include <QList>
#include <QMutex>
#include <map>
#include <memory>

#include "Database.h"
#include "include/database/entities/Listener.h"

namespace Configs {
    class ListenersRepo {
    private:
        Database &db;
        mutable QMutex mutex;
        mutable std::map<int, std::weak_ptr<Listener>> identityMap;

        void createTables() const;

        void saveToDatabase(const Listener *listener) const;

        [[nodiscard]] static std::shared_ptr<Listener> listenerFromRow(SQLite::Statement &stmt);

        [[nodiscard]] int NewListenerID() const;

    public:
        explicit ListenersRepo(Database &database);

        bool AddListener(std::shared_ptr<Listener> &listener);

        [[nodiscard]] std::shared_ptr<Listener> GetListener(int id) const;

        [[nodiscard]] QList<std::shared_ptr<Listener>> GetAllListeners() const;

        // Enabled ones only, in display order.
        [[nodiscard]] QList<std::shared_ptr<Listener>> GetEnabledListeners() const;

        bool Save(const std::shared_ptr<Listener> &listener);

        void DeleteListener(int id);

        void UpdateListenersOrder(const QList<int> &idsInOrder);
    };
} // namespace Configs
