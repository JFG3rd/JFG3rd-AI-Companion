// Resolves the optional Pi address: include/secrets.h if present, otherwise the
// example placeholders so a fresh clone still compiles.
#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""  // an older secrets.h: firmware upload off
#endif
