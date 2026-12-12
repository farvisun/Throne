#include "include/ui/utils/ReadableText.h"

#include <QApplication>
#include <QEvent>
#include <QLabel>
#include <QTextDocumentFragment>

namespace ReadableText {
    namespace {
        // Help paragraphs only: short captions and values are single lines anyway.
        constexpr int kMinParagraphLength = 60;

        QString asHtml(const QString &plain) {
            return QStringLiteral("<div style=\"line-height:%1%;\">%2</div>")
                .arg(kLineHeightPercent)
                .arg(plain.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        }

        bool isTooltip(const QObject *object) { return object->objectName() == QLatin1String("qtooltip_label"); }

        class Filter : public QObject {
        public:
            using QObject::QObject;

        protected:
            bool eventFilter(QObject *watched, QEvent *event) override {
                const auto type = event->type();
                if (type != QEvent::Polish && type != QEvent::Show && type != QEvent::Resize) return false;
                auto *label = qobject_cast<QLabel *>(watched);
                if (label == nullptr || label->textFormat() != Qt::AutoText) return false;
                const QString text = label->text();
                if (text.isEmpty() || Qt::mightBeRichText(text)) return false;

                if (isTooltip(label)) {
                    // A reused tip gets its new text and size without a Show, so the resize that follows is caught too.
                    if (type == QEvent::Polish || !text.contains(QLatin1Char('\n'))) return false;
                    label->setText(asHtml(text));
                    label->resize(label->sizeHint());
                    return false;
                }
                if (type != QEvent::Polish || !label->wordWrap() || text.size() < kMinParagraphLength) return false;
                // Links and selectable text keep their own handling.
                if (label->textInteractionFlags() & ~Qt::LinksAccessibleByMouse & ~Qt::NoTextInteraction) return false;
                label->setText(asHtml(text));
                return false;
            }
        };
    } // namespace

    void Install(QApplication *app) {
        if (app == nullptr) return;
        app->installEventFilter(new Filter(app));
    }
} // namespace ReadableText
