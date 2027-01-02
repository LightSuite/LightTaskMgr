#include "caret_blink.h"

namespace core {

unsigned int caret_blink_interval_ms(unsigned int system_value)
{
    if (system_value == 0 || system_value == 0xFFFFFFFFu)
        return kDefaultCaretBlinkMs;
    return system_value;
}

} // namespace core
