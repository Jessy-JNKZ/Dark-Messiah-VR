#pragma once
#include <windows.h>
#include <string>

// Trace de session de test ([Diag] Trace=1) : <mod>\tests\session_AAAAMMJJ_HHMMSS\ (trace.log, captures, vidage en cas de plantage).
// Ecriture tamponnee par un fil a part : on peut tracer a chaque image sans ralentir le jeu.
namespace dmvr {
void Trace_Init(const std::wstring& modDir);
bool Trace_On();
void Trace(const char* fmt, ...);
void Trace_Line(const char* line);            // ligne deja formatee (copie du journal principal)
void Trace_InstallCrashFilter();              // apres que le jeu a pose le sien
void Trace_RequestShot(const char* why);      // capture de la prochaine image de l'oeil gauche (ignoree si trop rapprochee)
void Trace_Shot(const void* bgra, int pitch, int w, int h);   // appele par le pont avec les pixels de l'oeil gauche
}
