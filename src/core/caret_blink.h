#pragma once

// Caret blink timing helpers (Win32-free). The system value comes from
// GetCaretBlinkTime(); the UI layer maps it through caret_blink_interval_ms()
// so every custom text field uses the same fallback and single source.
namespace core {

constexpr unsigned int kDefaultCaretBlinkMs = 500;

// Maps a GetCaretBlinkTime() value to a usable toggle interval. 0 (call
// failure) and INFINITE (0xFFFFFFFF) fall back to kDefaultCaretBlinkMs.
unsigned int caret_blink_interval_ms(unsigned int system_value);

} // namespace core
