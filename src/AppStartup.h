#pragma once

class QDialog;

// Both the desktop tests and the player must use the same native window,
// OpenGL and DPI policies. Call before constructing QApplication.
void configureDesktop();

// Select UI defaults once Qt has initialized the platform font database.
void configureInterface();

// Match native Windows title bars to the app's dark settings panels.
void styleSettingsTitleBar(QDialog* dialog);
