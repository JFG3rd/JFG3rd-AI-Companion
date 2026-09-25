// JFG3rd-AI-Companion: StackChan head firmware entry point.
// All behaviour lives in App and the libraries under lib/.
#include <Arduino.h>

#include "App.h"

static App app;

void setup()
{
    app.begin();
}

void loop()
{
    app.tick();
}
