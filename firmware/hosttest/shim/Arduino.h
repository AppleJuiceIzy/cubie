// Host shim: just enough Arduino/FreeRTOS for sessionlog.cpp and sessionsync.cpp.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <climits>
#include <algorithm>
using std::min; using std::max;
struct SerialT {
  void printf(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
  void println(const char *s = "") { puts(s); }
  void print(const char *s) { fputs(s, stdout); }
};
extern SerialT Serial;
typedef void *SemaphoreHandle_t;
#define portMAX_DELAY 0
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() { return (void *)1; }
inline int xSemaphoreTakeRecursive(SemaphoreHandle_t, int) { return 1; }
inline int xSemaphoreGiveRecursive(SemaphoreHandle_t) { return 1; }
