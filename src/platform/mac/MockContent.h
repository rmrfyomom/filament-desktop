#pragma once

#include "platform/Rasterizer.h"

namespace fd {

// Draws a believable application window body (terminal, file manager, editor, browser, ...)
// with real text, at the exact surface size, as a stand-in for client buffers.
Bitmap drawMockApp(AppContentSpec const& spec);
Bitmap drawTitleStrip(std::string const& title, int width, int height, float scale, bool dark);

} // namespace fd
