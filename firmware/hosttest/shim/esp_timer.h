#pragma once
#include <cstdint>
extern int64_t fakeUs;   // simulated uptime
inline int64_t esp_timer_get_time() { return fakeUs; }
