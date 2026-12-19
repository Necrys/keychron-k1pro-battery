#pragma once

#include <string>

void LogInit();
void LogInfo(const std::wstring& message);
void LogInfo(const std::string& message);
std::wstring GetLogDirectory();
std::wstring GetLogPath();
