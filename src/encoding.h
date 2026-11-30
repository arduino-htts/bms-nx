// Text encoding conversion for BMS files.
//
// Charts in the wild are UTF-8, UTF-16 (with BOM) or Shift-JIS/CP932. The rest
// of the program only deals with UTF-8, so everything is normalised here.
#pragma once

#include <string>

namespace encoding {

// Converts a whole chart buffer to UTF-8.
//   * strips/uses a UTF-8, UTF-16LE or UTF-16BE BOM
//   * returns valid UTF-8 unchanged
//   * otherwise decodes CP932 (Shift-JIS), which covers the Japanese charts
// Unmappable bytes become U+FFFD.
std::string toUtf8(const std::string& raw);

// True when `s` is well-formed UTF-8.
bool isValidUtf8(const std::string& s);

// Decodes a byte string as CP932 into UTF-8, ignoring any BOM.
std::string cp932ToUtf8(const std::string& raw);

// Converts UTF-16 (host-endian independent, explicit byte order) to UTF-8.
std::string utf16ToUtf8(const std::string& raw, bool littleEndian);

}  // namespace encoding
