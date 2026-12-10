#pragma once
#include <windows.h>
#include <string>

namespace dmvr {
// Initialise le log (tronque le fichier). dllDir = dossier contenant notre DLL.
void LogInit(HMODULE self);
void Log(const char* fmt, ...);
const std::wstring& ModDir();
}
