#include <Arduino.h>
#include <Printable.h>

class PrintableHexBuffer : public Printable
  {
    public:

      const uint8_t* buffer;
      size_t length;
      bool printSpace;

      PrintableHexBuffer(const uint8_t* buf = NULL, size_t len = 0, bool space = true) : buffer(buf), length(len), printSpace(space) {};

      size_t printTo(Print& p) const
      {
        size_t printed = 0;
        if (buffer == NULL) return p.print("(null)");
        for (size_t i = 0; i < length; i++) { printed += p.print(buffer[i], HEX); if (printSpace) printed += p.print(' '); }
        return printed;
      }
  };