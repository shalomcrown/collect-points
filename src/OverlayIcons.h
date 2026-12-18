#pragma once

#include <QIcon>

// Font-independent icons for overlay buttons. Unicode symbols such as U+2630 depend on
// the platform font, and Android's default font does not always include them.
QIcon makeMenuIcon(int size);
QIcon makeGpsIcon(int size);

// Red plus with a white outline, matching the crosshair drawn at the map centre.
QIcon makeMapPointIcon(int size);
