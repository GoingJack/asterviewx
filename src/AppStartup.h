#pragma once

// Both the desktop tests and the player must use the same native window,
// OpenGL and DPI policies. Call before constructing QApplication.
void configureDesktop();

// Select UI defaults once Qt has initialized the platform font database.
void configureInterface();
