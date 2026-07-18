#include "RadioLibDebugPort.h"
#include <DomoticsCore/Logger.h>

RadioLibDebugPort RadioLibLogPort;

size_t RadioLibDebugPort::write(const uint8_t* buffer, size_t size) {
  for (size_t i = 0; i < size; i++) {
    write(buffer[i]);
  }
  return size;
}

size_t RadioLibDebugPort::write(uint8_t b) {
  if (b == '\r') {
    return 1;
  }

  if (b == '\n') {
    flushLine();
    return 1;
  }

  if (pos < sizeof(line) - 1) {
    line[pos++] = static_cast<char>(b);
  } else {
    flushLine();
  }

  return 1;
}

void RadioLibDebugPort::flushLine() {
  if (pos == 0) {
    return;
  }

  line[pos] = '\0';
  DLOG_D("RADIOLIB", "%s", line);
  pos = 0;
}
