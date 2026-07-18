#pragma once

#ifdef __cplusplus
#include <Arduino.h>

class RadioLibDebugPort : public Print {
public:
  size_t write(uint8_t b) override;
  size_t write(const uint8_t* buffer, size_t size) override;

private:
  char line[192] = {};
  size_t pos = 0;
  void flushLine();
};

extern RadioLibDebugPort RadioLibLogPort;

#define RADIOLIB_DEBUG_PORT RadioLibLogPort
#endif
