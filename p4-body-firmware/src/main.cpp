// JFG3rd-AI-Companion body display (ESP32-P4). Everything lives in App; see
// App.h for the task layout and README.md for the build and bring-up.
#include "App.h"

extern "C" void app_main(void)
{
    App::instance().begin();
    // app_main returns; the app, LVGL, link and httpd tasks keep running.
}
