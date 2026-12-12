#pragma once

#include <QList>
#include <memory>

#include "Database.h"
#include "include/database/entities/Scene.h"

namespace Configs {
    // Scenes are few and small: every read builds fresh objects, and a caller edits its own copy before Save().
    class ScenesRepo {
    private:
        Database &db;

        void createTables() const;

        [[nodiscard]] int NewSceneID() const;

    public:
        explicit ScenesRepo(Database &database);

        // Assigns the id; false when it already has one or the counter failed.
        bool AddScene(const std::shared_ptr<Scene> &scene);

        [[nodiscard]] std::shared_ptr<Scene> GetScene(int id) const;

        // In display order.
        [[nodiscard]] QList<std::shared_ptr<Scene>> GetAllScenes() const;

        bool Save(const std::shared_ptr<Scene> &scene);

        void DeleteScene(int id);

        void UpdateScenesOrder(const QList<int> &idsInOrder);
    };
} // namespace Configs
