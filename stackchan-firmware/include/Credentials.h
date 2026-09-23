// Resolves credentials: include/secrets.h if present, otherwise the example
// placeholders so a fresh clone still compiles (it just cannot join Wi-Fi).
#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "include/secrets.h not found - using secrets.example.h placeholders (Wi-Fi will not connect)"
#include "secrets.example.h"
#endif
