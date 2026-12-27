#pragma once

#ifdef __cplusplus
#include <ship/window/gui/GuiWindow.h>

class OverhaulWindow : public Ship::GuiWindow {
  public:
    using GuiWindow::GuiWindow;

    void InitElement() override;
    void DrawElement() override;
    void UpdateElement() override {};
};

#endif
