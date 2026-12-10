// DarkMessiahVR.exe : lance Dark Messiah avec les mods en un clic.
//  - Sans droits admin : demarre la tache planifiee "DarkMessiahVR" (qui relance cet exe avec les droits eleves, sans UAC).
//    Si la tache n'existe pas, propose de l'installer (une seule validation UAC).
//  - Avec droits admin (lance par la tache) : demarre mm.exe (deja eleve -> le lanceur wiltOS ne redemande pas l'UAC),
//    puis clique automatiquement sur "Launch with Mods".
//  - --install : cree la tache planifiee et le raccourci du bureau (necessite les droits admin).
//  - --uninstall : supprime la tache et le raccourci.
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <string>
#include <cstdio>
#include <cwchar>

static const wchar_t* kTask = L"DarkMessiahVR";
static const wchar_t* kTitle = L"Dark Messiah VR";
static std::wstring g_exe, g_dir, g_gameDir;
static FILE* g_log = nullptr;

static void Log(const wchar_t* fmt, ...) {
  if (!g_log) return;
  SYSTEMTIME t; GetLocalTime(&t);
  fwprintf(g_log, L"[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
  va_list a; va_start(a, fmt); vfwprintf(g_log, fmt, a); va_end(a);
  fputwc(L'\n', g_log); fflush(g_log);
}

static bool IsElevated() {
  HANDLE tok = nullptr; TOKEN_ELEVATION e{}; DWORD n = 0; bool r = false;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
    if (GetTokenInformation(tok, TokenElevation, &e, sizeof e, &n)) r = e.TokenIsElevated != 0;
    CloseHandle(tok);
  }
  return r;
}

// Lance un programme (fenetre cachee) et attend sa fin ; retourne son code de sortie.
static DWORD RunHidden(const std::wstring& cmd) {
  STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{}; std::wstring c = cmd;
  if (!CreateProcessW(nullptr, &c[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return (DWORD)-1;
  WaitForSingleObject(pi.hProcess, 30000);
  DWORD code = (DWORD)-1; GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
  return code;
}

static std::wstring Schtasks() {
  wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
  return std::wstring(L"\"") + sys + L"\\schtasks.exe\"";
}

static bool TaskExists() { return RunHidden(Schtasks() + L" /query /tn \"" + kTask + L"\"") == 0; }

static bool MakeShortcut() {
  wchar_t desk[MAX_PATH];
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) return false;
  std::wstring lnk = std::wstring(desk) + L"\\Dark Messiah VR.lnk";
  CoInitialize(nullptr);
  IShellLinkW* sl = nullptr; bool ok = false;
  if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
    sl->SetPath(g_exe.c_str());
    sl->SetWorkingDirectory(g_dir.c_str());
    sl->SetDescription(L"Dark Messiah of Might and Magic - VR (mods)");
    sl->SetIconLocation(g_exe.c_str(), 0);
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) { ok = SUCCEEDED(pf->Save(lnk.c_str(), TRUE)); pf->Release(); }
    sl->Release();
  }
  CoUninitialize();
  Log(L"raccourci %s : %s", ok ? L"cree" : L"ECHEC", lnk.c_str());
  return ok;
}

static void RemoveShortcut() {
  wchar_t desk[MAX_PATH];
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) DeleteFileW((std::wstring(desk) + L"\\Dark Messiah VR.lnk").c_str());
}

static int Install() {
  // Tache : declenchement manuel uniquement (date passee, jamais atteinte), droits les plus eleves, session interactive de l'utilisateur.
  std::wstring cmd = Schtasks() + L" /create /f /tn \"" + kTask + L"\" /sc once /sd 01/01/2000 /st 00:00 /rl highest /tr \"\\\"" + g_exe + L"\\\"\"";
  DWORD r = RunHidden(cmd);
  Log(L"creation de la tache : code %lu", r);
  if (r != 0) { MessageBoxW(nullptr, L"La creation de la tache planifiee a echoue.", kTitle, MB_ICONERROR); return 1; }
  MakeShortcut();
  MessageBoxW(nullptr, L"Installation terminee.\n\nUtilise le raccourci \"Dark Messiah VR\" du bureau pour lancer le jeu avec les mods (Steam doit etre ouvert).", kTitle, MB_ICONINFORMATION);
  return 0;
}

static int Uninstall() {
  DWORD r = RunHidden(Schtasks() + L" /delete /f /tn \"" + kTask + L"\"");
  Log(L"suppression de la tache : code %lu", r);
  RemoveShortcut();
  MessageBoxW(nullptr, L"Tache planifiee et raccourci supprimes.", kTitle, MB_ICONINFORMATION);
  return 0;
}

static bool ProcessIsMm(DWORD pid) {
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return false;
  wchar_t p[MAX_PATH]; DWORD n = MAX_PATH; bool r = false;
  if (QueryFullProcessImageNameW(h, 0, p, &n)) { const wchar_t* b = wcsrchr(p, L'\\'); r = b && !_wcsicmp(b + 1, L"mm.exe"); }
  CloseHandle(h);
  return r;
}

struct Find { HWND btn = nullptr; };
static BOOL CALLBACK ChildProc(HWND h, LPARAM lp) {
  wchar_t t[128]; GetWindowTextW(h, t, 128);
  std::wstring s; for (const wchar_t* c = t; *c; ++c) if (*c != L'&') s += *c;   // "&Launch with Mods" -> "Launch with Mods"
  if (!_wcsicmp(s.c_str(), L"Launch with Mods")) { ((Find*)lp)->btn = h; return FALSE; }
  return TRUE;
}
static BOOL CALLBACK TopProc(HWND h, LPARAM lp) {
  DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
  if (!IsWindowVisible(h) || !ProcessIsMm(pid)) return TRUE;
  EnumChildWindows(h, ChildProc, lp);
  return ((Find*)lp)->btn ? FALSE : TRUE;
}

static bool MmRunning() {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); bool r = false;
  PROCESSENTRY32W e{}; e.dwSize = sizeof e;
  if (Process32FirstW(s, &e)) do { if (!_wcsicmp(e.szExeFile, L"mm.exe")) { r = true; break; } } while (Process32NextW(s, &e));
  CloseHandle(s);
  return r;
}

static bool SteamRunning() {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); bool r = false;
  PROCESSENTRY32W e{}; e.dwSize = sizeof e;
  if (Process32FirstW(s, &e)) do { if (!_wcsicmp(e.szExeFile, L"steam.exe")) { r = true; break; } } while (Process32NextW(s, &e));
  CloseHandle(s);
  return r;
}

// Fenetre principale du jeu (classe Valve001, processus mm.exe).
static BOOL CALLBACK GameWndProc(HWND h, LPARAM lp) {
  wchar_t c[64]; GetClassNameW(h, c, 64); DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
  if (IsWindowVisible(h) && !_wcsicmp(c, L"Valve001") && ProcessIsMm(pid)) { *(HWND*)lp = h; return FALSE; }
  return TRUE;
}
// Met la fenetre du jeu au premier plan (le mod ne pilote les manettes que si le jeu a le focus).
// Un processus lance par une tache planifiee n'a pas le droit de prendre le premier plan : c'est l'instance
// lancee par l'utilisateur (raccourci) qui s'en charge.
static bool FocusGame(int timeoutMs) {
  for (int t = 0; t < timeoutMs; t += 250) {
    HWND g = nullptr; EnumWindows(GameWndProc, (LPARAM)&g);
    if (g) {
      if (GetForegroundWindow() == g) { Log(L"fenetre du jeu au premier plan"); return true; }
      keybd_event(VK_MENU, 0, 0, 0); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);   // debloque SetForegroundWindow
      ShowWindow(g, SW_RESTORE); SetForegroundWindow(g); BringWindowToTop(g);
    }
    Sleep(250);
  }
  Log(L"impossible de mettre la fenetre du jeu au premier plan");
  return false;
}
// Nom de l'executable d'un processus (sans le chemin).
static std::wstring ProcName(DWORD pid) {
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return L"";
  wchar_t p[MAX_PATH]; DWORD n = MAX_PATH; std::wstring r;
  if (QueryFullProcessImageNameW(h, 0, p, &n)) { const wchar_t* b = wcsrchr(p, L'\\'); r = b ? b + 1 : p; }
  CloseHandle(h); return r;
}
// Steam ouvre parfois sa fenetre principale (page vide) quelques secondes apres le lancement du jeu et lui vole le
// focus : le mod ne pilote alors plus les manettes. Pendant les premieres minutes, si une fenetre de Steam passe au
// premier plan alors que le jeu tourne, on la reduit et on rend le focus au jeu.
static void GuardFocus(int durationMs) {
  int fixes = 0;
  for (int t = 0; t < durationMs; t += 200) {
    Sleep(200);
    HWND g = nullptr; EnumWindows(GameWndProc, (LPARAM)&g);
    if (!g) { if (t > 20000) break; continue; }   // jeu ferme
    HWND fg = GetForegroundWindow(); if (!fg || fg == g) continue;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    std::wstring n = ProcName(pid);
    if (_wcsicmp(n.c_str(), L"steam.exe") && _wcsicmp(n.c_str(), L"steamwebhelper.exe")) continue;
    HWND top = GetAncestor(fg, GA_ROOTOWNER); if (!top) top = fg;
    Log(L"fenetre de Steam au premier plan (%s, apres %d s) : reduite, focus rendu au jeu", n.c_str(), t / 1000);
    ShowWindow(top, SW_MINIMIZE);
    keybd_event(VK_MENU, 0, 0, 0); keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    SetForegroundWindow(g); BringWindowToTop(g);
    if (++fixes >= 10) break;
  }
}

static int LaunchGame() {
  if (MmRunning()) { Log(L"mm.exe deja en cours"); MessageBoxW(nullptr, L"Le jeu est deja lance.", kTitle, MB_ICONINFORMATION); return 0; }
  if (!SteamRunning()) Log(L"attention : Steam n'est pas lance");
  SetEnvironmentVariableW(L"SteamAppId", L"2100");
  SetEnvironmentVariableW(L"SteamGameId", L"2100");
  std::wstring exe = g_gameDir + L"\\mm.exe";
  std::wstring cmd = L"\"" + exe + L"\"";
  STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, g_gameDir.c_str(), &si, &pi)) {
    Log(L"echec du lancement de mm.exe (%lu)", GetLastError());
    MessageBoxW(nullptr, L"Impossible de lancer mm.exe.", kTitle, MB_ICONERROR); return 1;
  }
  Log(L"mm.exe lance (pid %lu, eleve=%d)", pi.dwProcessId, IsElevated() ? 1 : 0);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
  // Attente de la fenetre du lanceur wiltOS puis clic sur "Launch with Mods" (le processus peut etre relance : on cherche tout mm.exe).
  for (int i = 0; i < 1200; ++i) {   // 2 minutes max (UAC eventuel, chargement)
    Find f; EnumWindows(TopProc, (LPARAM)&f);
    if (f.btn) {
      Sleep(400);   // fenetre completement initialisee
      HWND top = GetAncestor(f.btn, GA_ROOT);
      SetForegroundWindow(top);
      SendMessageW(f.btn, BM_CLICK, 0, 0);
      Log(L"bouton \"Launch with Mods\" clique (apres %.1f s)", i * 0.1f);
      return 0;
    }
    Sleep(100);
  }
  Log(L"bouton \"Launch with Mods\" introuvable apres 2 minutes");
  return 1;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
  wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
  g_exe = p; g_dir = g_exe.substr(0, g_exe.find_last_of(L'\\'));
  // l'exe est dans <jeu>\_mods\dark_messiah_vr
  std::wstring mods = g_dir.substr(0, g_dir.find_last_of(L'\\'));
  g_gameDir = mods.substr(0, mods.find_last_of(L'\\'));
  _wfopen_s(&g_log, (g_dir + L"\\dark_messiah_vr_launcher.log").c_str(), L"a, ccs=UTF-8");
  Log(L"=== lanceur (eleve=%d) : %s", IsElevated() ? 1 : 0, GetCommandLineW());

  int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool install = false, uninstall = false;
  for (int i = 1; i < argc; ++i) { if (!_wcsicmp(argv[i], L"--install")) install = true; if (!_wcsicmp(argv[i], L"--uninstall")) uninstall = true; }
  LocalFree(argv);

  if (install || uninstall) {
    if (!IsElevated()) {   // l'installation demande les droits admin (une seule fois)
      ShellExecuteW(nullptr, L"runas", g_exe.c_str(), install ? L"--install" : L"--uninstall", g_dir.c_str(), SW_SHOWNORMAL);
      return 0;
    }
    return install ? Install() : Uninstall();
  }
  if (IsElevated()) return LaunchGame();
  // Utilisateur normal : Steam demarre ici (sans droits admin), puis on passe par la tache planifiee (droits eleves sans UAC).
  if (!SteamRunning()) {
    Log(L"Steam n'est pas lance : demarrage");
    ShellExecuteW(nullptr, L"open", L"steam://open/main", nullptr, nullptr, SW_SHOWMINNOACTIVE);
    for (int i = 0; i < 60 && !SteamRunning(); ++i) Sleep(1000);
    Sleep(8000);   // laisse Steam se connecter
  }
  if (TaskExists()) {
    AllowSetForegroundWindow(ASFW_ANY);
    DWORD r = RunHidden(Schtasks() + L" /run /tn \"" + kTask + L"\"");
    Log(L"tache demarree (code %lu)", r);
    if (r == 0) { if (FocusGame(180000)) GuardFocus(180000); return 0; }   // attend le jeu (3 min max) et lui donne le focus
  }
  if (MessageBoxW(nullptr, L"La tache planifiee \"DarkMessiahVR\" n'est pas installee.\n\nL'installer maintenant ? (une validation UAC sera demandee une seule fois ; ensuite le jeu se lancera sans UAC)",
                  kTitle, MB_YESNO | MB_ICONQUESTION) == IDYES)
    ShellExecuteW(nullptr, L"runas", g_exe.c_str(), L"--install", g_dir.c_str(), SW_SHOWNORMAL);
  return 0;
}
