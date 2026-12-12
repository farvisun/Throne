#pragma once

#include <QList>

#include "Database.h"

namespace Configs {
    // Each profile's ordered backups for the failover watchdog.
    class FailoverRepo {
    private:
        Database &db;

        void createTables() const;

    public:
        explicit FailoverRepo(Database &database);

        // In the order they are tried.
        [[nodiscard]] QList<int> Backups(int profileId) const;

        // Replaces the list; an empty one removes the profile from failover.
        void SetBackups(int profileId, const QList<int> &backupIds);

        // Every profile that has backups, in id order.
        [[nodiscard]] QList<int> ProfilesWithBackups() const;
    };
} // namespace Configs
