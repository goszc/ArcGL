#pragma once

#include <string>

namespace arcgl {

void configureLogger(const std::wstring& path);
void logLine(const std::string& line);
std::wstring timestampUtc();

}  // namespace arcgl
