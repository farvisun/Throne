#pragma once

#include <QString>

class QAbstractItemView;

namespace EmptyState {
    // Shows a centred title and hint over the view's viewport while its model has no rows. Call after setModel(); the overlay
    // follows the model's row changes and resets, and lets clicks through to the view.
    void Attach(QAbstractItemView *view, const QString &title, const QString &hint);
} // namespace EmptyState
