#include "app/app.h"
#include "app/win32_utils.h"

#include <windows.h>

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    wm::EnablePerMonitorDpiAwareness();
    wm::App app(instance);
    return app.Run();
}
