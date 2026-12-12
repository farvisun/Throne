#pragma once

class QApplication;

namespace ReadableText {
    // Proportional line height for multi-line text: Qt lays lines out at the font's bare line spacing, which packs wrapped
    // paragraphs tight.
    inline constexpr int kLineHeightPercent = 135;

    // Gives multi-line plain tooltips and wrapped help paragraphs (long static plain-text labels) that line height. Labels
    // keep AutoText, so code that later sets plain text on them gets plain text back.
    void Install(QApplication *app);
} // namespace ReadableText
