#include "status.h"

#include <stdarg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
SysStatus g_status;
SemaphoreHandle_t g_mutex = nullptr;

void ensureMutex() {
  if (!g_mutex) g_mutex = xSemaphoreCreateRecursiveMutex();
}
}  // namespace

namespace status {

void lock() {
  ensureMutex();
  xSemaphoreTakeRecursive(g_mutex, portMAX_DELAY);
}

void unlock() { xSemaphoreGiveRecursive(g_mutex); }

SysStatus& raw() { return g_status; }

SysStatus snapshot() {
  lock();
  SysStatus copy = g_status;
  unlock();
  return copy;
}

void setStep(Step s, StepState st) {
  lock();
  g_status.steps[static_cast<int>(s)] = st;
  unlock();
}

void setMessage(const char* headline, const char* detailFmt, ...) {
  lock();
  strlcpy(g_status.headline, headline, sizeof(g_status.headline));
  if (detailFmt) {
    va_list ap;
    va_start(ap, detailFmt);
    vsnprintf(g_status.detail, sizeof(g_status.detail), detailFmt, ap);
    va_end(ap);
  } else {
    g_status.detail[0] = '\0';
  }
  Serial.printf("[status] %s | %s\n", g_status.headline, g_status.detail);
  unlock();
}

void setDetail(const char* fmt, ...) {
  lock();
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_status.detail, sizeof(g_status.detail), fmt, ap);
  va_end(ap);
  unlock();
}

}  // namespace status
