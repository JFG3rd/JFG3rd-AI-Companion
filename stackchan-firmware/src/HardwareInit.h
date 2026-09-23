#pragma once

namespace hw {

// One place for board bring-up: StackChan-BSP (M5Unified, IO expander, servo
// bus, touch, INA226), display, and the motion safety configuration.
void begin();

}  // namespace hw
