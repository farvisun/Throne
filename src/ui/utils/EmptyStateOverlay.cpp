#include "include/ui/utils/EmptyStateOverlay.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QEvent>
#include <QLabel>
#include <QPointer>

#include "include/ui/setting/ThemeManager.hpp"

namespace EmptyState {
    namespace {
        class Overlay : public QLabel {
        public:
            Overlay(QAbstractItemView *view, QString title, QString hint)
                : QLabel(view->viewport()), m_view(view), m_title(std::move(title)), m_hint(std::move(hint)) {
                setAlignment(Qt::AlignCenter);
                setWordWrap(true);
                setTextFormat(Qt::RichText);
                setAttribute(Qt::WA_TransparentForMouseEvents);
                view->viewport()->installEventFilter(this);
                if (auto *model = view->model()) {
                    for (const auto signal : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved}) {
                        connect(model, signal, this, &Overlay::sync);
                    }
                    connect(model, &QAbstractItemModel::modelReset, this, &Overlay::sync);
                    connect(model, &QAbstractItemModel::layoutChanged, this, &Overlay::sync);
                }
                connect(themeManager(), &ThemeManager::themeChanged, this, &Overlay::restyle);
                restyle();
                sync();
            }

        protected:
            bool eventFilter(QObject *watched, QEvent *event) override {
                if (watched == parent() && event->type() == QEvent::Resize) place();
                return QLabel::eventFilter(watched, event);
            }

        private:
            QPointer<QAbstractItemView> m_view;
            QString m_title;
            QString m_hint;

            void restyle() {
                const auto &tokens = themeManager()->tokens;
                setText(QStringLiteral("<div style='font-size:15px; font-weight:600; color:%1'>%2</div>"
                                       "<div style='margin-top:6px; line-height:135%; color:%3'>%4</div>")
                            .arg(tokens.onSurface.name(), m_title.toHtmlEscaped(), tokens.muted.name(), m_hint.toHtmlEscaped()));
            }

            void place() {
                auto *area = parentWidget();
                const int width = qMin(area->width() - 32, 460);
                const int height = heightForWidth(width);
                setGeometry((area->width() - width) / 2, (area->height() - height) / 2, width, height);
            }

            void sync() {
                const bool empty = m_view == nullptr || m_view->model() == nullptr || m_view->model()->rowCount() == 0;
                setVisible(empty);
                if (empty) place();
            }
        };
    } // namespace

    void Attach(QAbstractItemView *view, const QString &title, const QString &hint) {
        if (view == nullptr || view->viewport() == nullptr) return;
        new Overlay(view, title, hint);
    }
} // namespace EmptyState
