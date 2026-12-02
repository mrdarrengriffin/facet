// #235 virtual panel: what a board package gives the firmware on a real panel, for the host platform
#pragma once
#include <cstdint>
extern "C" uint32_t facet_overflow_magic;
uint32_t facet_overflow_magic = 0;  // board/stack_guard.h on a panel (no stack-overflow hook on the host)
