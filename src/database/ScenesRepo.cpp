#include "include/database/ScenesRepo.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace Configs {
    namespace {
        constexpr auto kSelect =
            "SELECT id, name, profile_action, profile_id, route_id, tun, system_proxy, set_listeners, listener_ids FROM scenes";

        std::string idsToJson(const QList<int> &ids) {
            QJsonArray array;
            for (const int id : ids) array.append(id);
            return QJsonDocument(array).toJson(QJsonDocument::Compact).toStdString();
        }

        QList<int> idsFromJson(const std::string &text) {
            QList<int> ids;
            for (const auto &value : QJsonDocument::fromJson(QByteArray::fromStdString(text)).array()) {
                if (value.isDouble()) ids << value.toInt();
            }
            return ids;
        }

        Scene::Toggle toggleFrom(int value) {
            if (value == 0) return Scene::Toggle::Off;
            if (value == 1) return Scene::Toggle::On;
            return Scene::Toggle::Keep;
        }

        std::shared_ptr<Scene> sceneFromRow(SQLite::Statement &stmt) {
            auto scene = std::make_shared<Scene>();
            scene->id = stmt.getColumn(0).getInt();
            scene->name = QString::fromStdString(stmt.getColumn(1).getString());
            const int action = stmt.getColumn(2).getInt();
            scene->profileAction = action >= 0 && action <= 3 ? static_cast<Scene::ProfileAction>(action) : Scene::ProfileAction::Keep;
            scene->profileId = stmt.getColumn(3).getInt();
            scene->routeId = stmt.getColumn(4).getInt();
            scene->tun = toggleFrom(stmt.getColumn(5).getInt());
            scene->systemProxy = toggleFrom(stmt.getColumn(6).getInt());
            scene->setListeners = stmt.getColumn(7).getInt() != 0;
            scene->listenerIds = idsFromJson(stmt.getColumn(8).getString());
            return scene;
        }
    } // namespace

    ScenesRepo::ScenesRepo(Database &database) : db(database) {
        createTables();
    }

    void ScenesRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS scenes (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                profile_action INTEGER NOT NULL DEFAULT 0,
                profile_id INTEGER NOT NULL DEFAULT -1,
                route_id INTEGER NOT NULL DEFAULT -1,
                tun INTEGER NOT NULL DEFAULT -1,
                system_proxy INTEGER NOT NULL DEFAULT -1,
                set_listeners INTEGER NOT NULL DEFAULT 0,
                listener_ids TEXT NOT NULL DEFAULT '[]',
                sort_order INTEGER NOT NULL DEFAULT 0
            )
        )");
    }

    int ScenesRepo::NewSceneID() const {
        auto query = db.query("UPDATE entity_ids SET scene_last_id = scene_last_id + 1 RETURNING scene_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool ScenesRepo::AddScene(const std::shared_ptr<Scene> &scene) {
        if (!scene || scene->id >= 0) return false;
        scene->id = NewSceneID();
        if (scene->id <= 0) return false;
        return Save(scene);
    }

    std::shared_ptr<Scene> ScenesRepo::GetScene(int id) const {
        auto query = db.query(std::string(kSelect) + " WHERE id = ?", id);
        if (!query || !query->executeStep()) return nullptr;
        return sceneFromRow(*query);
    }

    QList<std::shared_ptr<Scene>> ScenesRepo::GetAllScenes() const {
        QList<std::shared_ptr<Scene>> scenes;
        auto query = db.query(std::string(kSelect) + " ORDER BY sort_order, id");
        if (!query) return scenes;
        while (query->executeStep()) scenes << sceneFromRow(*query);
        return scenes;
    }

    bool ScenesRepo::Save(const std::shared_ptr<Scene> &scene) {
        if (!scene || scene->id < 0) return false;
        // sort_order lives on the row: kept on update, appended on insert.
        db.exec(
            "INSERT OR REPLACE INTO scenes "
            "(id, name, profile_action, profile_id, route_id, tun, system_proxy, set_listeners, listener_ids, sort_order) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, "
            "COALESCE((SELECT sort_order FROM scenes WHERE id = ?), (SELECT COALESCE(MAX(sort_order), 0) + 1 FROM scenes)))",
            scene->id,
            scene->name.toStdString(),
            static_cast<int>(scene->profileAction),
            scene->profileId,
            scene->routeId,
            static_cast<int>(scene->tun),
            static_cast<int>(scene->systemProxy),
            scene->setListeners ? 1 : 0,
            idsToJson(scene->listenerIds),
            scene->id);
        return true;
    }

    void ScenesRepo::DeleteScene(int id) {
        db.exec("DELETE FROM scenes WHERE id = ?", id);
    }

    void ScenesRepo::UpdateScenesOrder(const QList<int> &idsInOrder) {
        for (int i = 0; i < idsInOrder.size(); ++i) db.exec("UPDATE scenes SET sort_order = ? WHERE id = ?", i + 1, idsInOrder[i]);
    }
} // namespace Configs
