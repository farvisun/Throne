#include "include/database/FailoverRepo.h"

namespace Configs {
    FailoverRepo::FailoverRepo(Database &database) : db(database) {
        createTables();
    }

    void FailoverRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS failover_backups (
                profile_id INTEGER NOT NULL,
                backup_id INTEGER NOT NULL,
                sort_order INTEGER NOT NULL DEFAULT 0,
                PRIMARY KEY (profile_id, backup_id)
            )
        )");
    }

    QList<int> FailoverRepo::Backups(int profileId) const {
        QList<int> ids;
        auto query = db.query("SELECT backup_id FROM failover_backups WHERE profile_id = ? ORDER BY sort_order", profileId);
        if (!query) return ids;
        while (query->executeStep()) ids << query->getColumn(0).getInt();
        return ids;
    }

    void FailoverRepo::SetBackups(int profileId, const QList<int> &backupIds) {
        db.exec("DELETE FROM failover_backups WHERE profile_id = ?", profileId);
        int order = 0;
        for (const int backupId : backupIds) {
            if (backupId == profileId) continue;
            db.exec("INSERT OR IGNORE INTO failover_backups (profile_id, backup_id, sort_order) VALUES (?, ?, ?)", profileId, backupId, order++);
        }
    }

    QList<int> FailoverRepo::ProfilesWithBackups() const {
        QList<int> ids;
        auto query = db.query("SELECT DISTINCT profile_id FROM failover_backups ORDER BY profile_id");
        if (!query) return ids;
        while (query->executeStep()) ids << query->getColumn(0).getInt();
        return ids;
    }
} // namespace Configs
