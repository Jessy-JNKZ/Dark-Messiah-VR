#include "log.h"
#include "trace.h"
#include <cstdarg>
#include <cstdio>

namespace dmvr {
static HANDLE g_file = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_cs;
static bool g_csInit = false;
static std::wstring g_modDir;

const std::wstring& ModDir() { return g_modDir; }

void LogInit(HMODULE self) {
  InitializeCriticalSection(&g_cs);
  g_csInit = true;

  wchar_t path[MAX_PATH] = {};
  GetModuleFileNameW(self, path, MAX_PATH);
  std::wstring dir(path);
  dir.erase(dir.find_last_of(L"\\/"));
  // DLL deployee dans <mod>\bin\ -> le log vit dans <mod>\ .
  size_t p = dir.find_last_of(L"\\/");
  if (p != std::wstring::npos && _wcsicmp(dir.c_str() + p + 1, L"bin") == 0) dir.erase(p);
  g_modDir = dir;

  std::wstring logPath = g_modDir + L"\\dark_messiah_vr.log";
  g_file = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void Log(const char* fmt, ...) {
  if (g_file == INVALID_HANDLE_VALUE || !g_csInit) return;
  char msg[1024];
  va_list ap; va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
  va_end(ap);
  msg[sizeof(msg) - 1] = 0;

  SYSTEMTIME t; GetLocalTime(&t);
  char line[1100];
  int n = snprintf(line, sizeof(line), "[%02u:%02u:%02u.%03u][T%05lu] %s\r\n",
                   t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentThreadId(), msg);
  if (n <= 0) return;
  Trace_Line(line);
  EnterCriticalSection(&g_cs);
  DWORD w; WriteFile(g_file, line, (DWORD)n, &w, nullptr);
  FlushFileBuffers(g_file);
  LeaveCriticalSection(&g_cs);
}
}
