#pragma once

class QString;
class QWidget;

namespace AppToolTip {
// Keep using QWidget::setToolTip and Qt::ToolTipRole for hover hints.
void install();
// Render hints for the panel's controls inside its own window during capture.
void embedIn(QWidget* panel);

// Show a plain-text hint immediately, e.g. in response to a shortcut.
enum class Placement { Below, Above, Center };
void showText(QWidget* anchor, const QString& text, Placement placement = Placement::Below);
void hideText();
}  // namespace AppToolTip
