#include "texpack.h"
#include "log.h"
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace dmvr {
namespace fs = std::filesystem;

// Archives attendues (prefixe du nom de fichier, tel que telecharge), dans l'ordre d'installation : la mise a jour 2.0
// remplace des fichiers des parties 1 et 2. Une archive sans dossier "materials" a sa racine (sorts) va dans materials\.
static const struct { const wchar_t* pre; const wchar_t* label; } kZips[] = {
  { L"DME - Part 1", L"Part 1" }, { L"DME - Part 2", L"Part 2" }, { L"Update to 2.0", L"Update to 2.0" }, { L"Spells and etc", L"Spells and etc." },
};
static const int N_ZIPS = 4;

static std::mutex g_mx;
static std::wstring g_msg;   // message d'installation / d'erreur (protege par g_mx)
static std::atomic<int> g_state{ TEX_MISSING }, g_prog{ 0 };
static std::atomic<unsigned> g_seq{ 1 };
static std::wstring g_ini, g_dropDir, g_filesDir, g_gameinfo;
static std::string g_searchRel;   // chemin ajoute a gameinfo.txt (relatif au dossier du jeu, separateurs '/')
static std::wstring g_zipPath[N_ZIPS];
static ULONGLONG g_zipSize[N_ZIPS] = {};
static bool g_enabled = false, g_activeAtLaunch = false;
static DWORD g_lastScan = 0;
static HANDLE g_job = nullptr;

static void Bump() { ++g_seq; }
static void SetMsg(const std::wstring& m) { std::lock_guard<std::mutex> l(g_mx); g_msg = m; }
static bool Installed() { return GetFileAttributesW((g_filesDir + L"\\dme_installed.txt").c_str()) != INVALID_FILE_ATTRIBUTES; }

// ---- gameinfo.txt ----
static bool ReadAll(const std::wstring& p, std::string& s) {
  FILE* f = nullptr; if (_wfopen_s(&f, p.c_str(), L"rb") || !f) return false;
  char b[8192]; size_t n; s.clear(); while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); return true;
}
static bool WriteAll(const std::wstring& p, const std::string& s) {
  FILE* f = nullptr; if (_wfopen_s(&f, p.c_str(), L"wb") || !f) return false;
  bool ok = fwrite(s.data(), 1, s.size(), f) == s.size(); fclose(f); return ok;
}
static bool HasLine(const std::string& s) { return !g_searchRel.empty() && s.find(g_searchRel) != std::string::npos; }
// Les fichiers d'origine (VPK) sont vus par le jeu comme faisant partie de "mm" : le pack doit passer AVANT mm.
// Le premier chemin est aussi celui ou le jeu ecrit (sauvegardes, config) et lit les videos : dans le dossier du pack,
// chaque sous-dossier de mm (sauf materials) est donc une jonction vers celui de mm -> une seule sauvegarde, une seule config.
static bool IsLink(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT); }
static void RemoveLinks(const std::wstring& dir) {   // retire les jonctions elles-memes (jamais leur contenu)
  WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return;
  do { std::wstring p = dir + L"\\" + fd.cFileName; if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) RemoveDirectoryW(p.c_str()); }
  while (FindNextFileW(h, &fd));
  FindClose(h);
}
static bool EnsureLinks() {
  const std::wstring mm = fs::path(g_gameinfo).parent_path().wstring(); bool ok = true;
  WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((mm + L"\\*").c_str(), &fd); if (h == INVALID_HANDLE_VALUE) return false;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") || !_wcsicmp(fd.cFileName, L"materials")) continue;
    std::wstring link = g_filesDir + L"\\" + fd.cFileName, target = mm + L"\\" + fd.cFileName;
    if (IsLink(link)) continue;
    if (GetFileAttributesW(link.c_str()) != INVALID_FILE_ATTRIBUTES) { Log("Textures HD: %ls existe deja (dossier reel) -> pas de jonction", fd.cFileName); continue; }
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\cmd.exe\" /c mklink /J \"" + link + L"\" \"" + target + L"\"";
    STARTUPINFOW si{ sizeof si }; PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
      WaitForSingleObject(pi.hProcess, 10000); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    if (IsLink(link)) Log("Textures HD: jonction %ls -> mm\\%ls", fd.cFileName, fd.cFileName);
    else { Log("Textures HD: jonction %ls impossible", fd.cFileName); ok = false; }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return ok;
}
// Ajoute (on) ou retire notre chemin de recherche, juste AVANT la ligne "Game mm".
static bool SetGameinfo(bool on) {
  std::string s; if (!ReadAll(g_gameinfo, s)) { Log("Textures HD: lecture de gameinfo.txt impossible"); return false; }
  const bool crlf = s.find("\r\n") != std::string::npos; const char* nl = crlf ? "\r\n" : "\n";
  std::string out; size_t i = 0; bool inserted = false, found = false;
  while (i < s.size()) {
    size_t e = s.find('\n', i); size_t end = e == std::string::npos ? s.size() : e + 1;
    std::string line = s.substr(i, end - i); i = end;
    if (HasLine(line)) continue;   // ancienne ligne retiree (remise au propre)
    // "Game <espaces> mm" ? -> notre ligne est inseree juste avant
    size_t a = line.find_first_not_of(" \t");
    if (a != std::string::npos && !_strnicmp(line.c_str() + a, "Game", 4)) {
      size_t b = line.find_first_not_of(" \t", a + 4);
      if (b != std::string::npos && b > a + 4 && !_strnicmp(line.c_str() + b, "mm", 2)) {
        size_t c = line.find_first_not_of(" \t\r\n", b + 2);
        if (c == std::string::npos) {
          found = true;
          if (on && !inserted) { out += line.substr(0, a) + "Game\t" + g_searchRel + nl; inserted = true; }
        }
      }
    }
    out += line;
  }
  if (on && !found) { Log("Textures HD: ligne \"Game mm\" introuvable dans gameinfo.txt -> non modifie"); return false; }
  if (on && !EnsureLinks()) { Log("Textures HD: jonctions incompletes -> pack non active (sauvegardes protegees)"); return SetGameinfo(false); }
  if (out == s) return true;
  CopyFileW(g_gameinfo.c_str(), (g_gameinfo + L".dmvr_backup").c_str(), TRUE);   // copie d'origine (une seule fois)
  if (!WriteAll(g_gameinfo, out)) { Log("Textures HD: ecriture de gameinfo.txt impossible"); return false; }
  Log("Textures HD: gameinfo.txt -> chemin %s %s", g_searchRel.c_str(), on ? "ajoute" : "retire");
  return true;
}

// ---- recherche des archives ----
static void Scan() {
  if (g_state == TEX_INSTALLING) return;
  int found = 0;
  for (int k = 0; k < N_ZIPS; ++k) {
    WIN32_FIND_DATAW fd; std::wstring pat = g_dropDir + L"\\" + kZips[k].pre + L"*.zip";
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      g_zipPath[k] = g_dropDir + L"\\" + fd.cFileName; g_zipSize[k] = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; ++found; FindClose(h);
    } else { g_zipPath[k].clear(); g_zipSize[k] = 0; }
  }
  int st = Installed() ? TEX_INSTALLED : (found == N_ZIPS ? TEX_READY : TEX_MISSING);
  if (g_state == TEX_ERROR && st != TEX_INSTALLED) return;   // le message d'erreur reste jusqu'au prochain essai
  if (st != g_state) { g_state = st; Bump(); }
}

// ---- decompression (tar.exe de Windows, libarchive : zip/zip64) ----
static int RunTar(const std::wstring& args, const std::function<void(const std::string&)>& onLine, std::string* last) {
  wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
  std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" " + args;
  SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE }; HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{ sizeof si }; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = wr;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
    CloseHandle(rd); CloseHandle(wr); return -1;
  }
  if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);   // tar s'arrete avec le jeu
  ResumeThread(pi.hThread); CloseHandle(wr);
  char buf[4096]; DWORD n; std::string acc;
  while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) {
    acc.append(buf, n); size_t p;
    while ((p = acc.find('\n')) != std::string::npos) {
      std::string l = acc.substr(0, p); acc.erase(0, p + 1);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      if (!l.empty()) { if (last) *last = l; onLine(l); }
    }
  }
  if (!acc.empty()) { if (last) *last = acc; onLine(acc); }
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, INFINITE); DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return (int)code;
}
static std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

static void Worker() {
  auto fail = [](const std::wstring& m) { SetMsg(m); g_state = TEX_ERROR; g_prog = 0; Bump(); Log("Textures HD: echec - %ls", m.c_str()); };
  wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
  if (GetFileAttributesW((std::wstring(sys) + L"\\tar.exe").c_str()) == INVALID_FILE_ATTRIBUTES)
    return fail(L"tar.exe de Windows est introuvable (Windows 10 version 1803 ou plus récent requis).");
  ULONGLONG need = 0; for (int k = 0; k < N_ZIPS; ++k) need += g_zipSize[k] * 2;
  ULARGE_INTEGER freeB{}; GetDiskFreeSpaceExW(g_dropDir.c_str(), &freeB, nullptr, nullptr);
  if (freeB.QuadPart && freeB.QuadPart < need) {
    wchar_t m[160]; swprintf_s(m, L"espace disque insuffisant : %.0f Go nécessaires, %.0f Go libres.", need / 1e9, freeB.QuadPart / 1e9); return fail(m);
  }
  const fs::path tmp = fs::path(g_dropDir) / L"files.tmp";
  std::error_code ec; fs::remove_all(tmp, ec); fs::create_directories(tmp / L"materials", ec);
  if (ec) return fail(L"impossible de créer le dossier de décompression.");
  // 1) inventaire des archives : nombre de fichiers (progression) et destination
  int total = 0, cnt[N_ZIPS] = {}; bool intoMat[N_ZIPS] = {};
  SetMsg(L"Analyse des archives…"); Bump();
  for (int k = 0; k < N_ZIPS; ++k) {
    bool hasMat = false; std::string last;
    int r = RunTar(L"-tf \"" + g_zipPath[k] + L"\"", [&](const std::string& l) {
      if (l.back() != '/') ++cnt[k];
      if (!_strnicmp(l.c_str(), "materials/", 10) || !_stricmp(l.c_str(), "materials")) hasMat = true; }, &last);
    if (r != 0) return fail(std::wstring(L"archive illisible : ") + kZips[k].label + L" (" + Widen(last) + L")");
    intoMat[k] = !hasMat; total += cnt[k];
    Log("Textures HD: %ls -> %d fichiers, destination %s", kZips[k].label, cnt[k], intoMat[k] ? "materials\\" : "racine");
  }
  if (total <= 0) total = 1;
  // 2) decompression, dans l'ordre (les fichiers des archives suivantes remplacent les precedents)
  int done = 0;
  for (int k = 0; k < N_ZIPS; ++k) {
    const fs::path dest = intoMat[k] ? tmp / L"materials" : tmp;
    int inZip = 0; std::string last;
    auto update = [&]() {
      wchar_t m[200]; swprintf_s(m, L"Décompression %d/%d : %ls — %d / %d fichiers", k + 1, N_ZIPS, kZips[k].label, inZip, cnt[k]);
      SetMsg(m); g_prog = done * 100 / total; Bump();
    };
    update();
    int r = RunTar(L"-xvf \"" + g_zipPath[k] + L"\" -C \"" + dest.wstring() + L"\"", [&](const std::string&) {
      ++done; ++inZip; if (inZip % 40 == 0) update(); }, &last);
    if (r != 0) return fail(std::wstring(L"décompression de ") + kZips[k].label + L" interrompue (" + Widen(last) + L")");
    Log("Textures HD: %ls decompresse", kZips[k].label);
  }
  // 3) mise en place : files.tmp -> files
  SetMsg(L"Finalisation…"); g_prog = 100; Bump();
  const fs::path files(g_filesDir);
  RemoveLinks(g_filesDir);   // jonctions vers mm : on retire les liens, jamais le contenu de mm
  fs::remove_all(files, ec);
  if (ec) return fail(L"l'ancien pack est en cours d'utilisation : désactivez-le, relancez le jeu, puis réinstallez.");
  fs::rename(tmp, files, ec);
  if (ec) return fail(L"impossible de mettre le pack en place (dossier verrouillé).");
  { FILE* f = nullptr; if (!_wfopen_s(&f, (g_filesDir + L"\\dme_installed.txt").c_str(), L"wb") && f) { fputs("Dark Messiah Enhanced installe par le mod VR\r\n", f); fclose(f); } }
  Log("Textures HD: installation terminee (%d fichiers)", done);
  g_state = TEX_INSTALLED; g_prog = 0;
  Tex_SetEnabled(true);   // active d'office : effet au prochain lancement
}

// ---- interface ----
void Tex_Init(const wchar_t* iniPath) {
  g_ini = iniPath;
  g_dropDir = ModDir() + L"\\textures_hd"; g_filesDir = g_dropDir + L"\\files";
  CreateDirectoryW(g_dropDir.c_str(), nullptr);
  {   // mode d'emploi dans le dossier de depot
    std::wstring rd = g_dropDir + L"\\LISEZ-MOI.txt";
    if (GetFileAttributesW(rd.c_str()) == INVALID_FILE_ATTRIBUTES) {
      FILE* f = nullptr;
      if (!_wfopen_s(&f, rd.c_str(), L"wb") && f) {
        fputs("Pack de textures HD (optionnel) - Dark Messiah Enhanced\r\n\r\n"
              "1. Telechargez sur la page du mod \"Dark Messiah Enhanced\" ces 4 fichiers :\r\n"
              "     DME - Part 1-....zip\r\n     DME - Part 2-....zip\r\n     Update to 2.0-....zip\r\n     Spells and etc.-....zip\r\n"
              "2. Deposez-les tels quels (sans les decompresser) dans ce dossier.\r\n"
              "3. En jeu : Reglages VR > Affichage > Textures HD > Installer le pack.\r\n"
              "4. Relancez le jeu. L'interrupteur du meme menu active ou desactive le pack (au lancement suivant).\r\n\r\n"
              "Une fois installe, les zips peuvent etre supprimes (environ 4,7 Go).\r\n", f);
        fclose(f);
      }
    }
  }
  const fs::path root = fs::path(ModDir()).parent_path().parent_path();   // <jeu>\_mods\<mod> -> <jeu>
  g_gameinfo = (root / L"mm" / L"gameinfo.txt").wstring();
  {
    std::error_code ec; fs::path rel = fs::relative(fs::path(g_filesDir), root, ec);
    std::wstring w = ec ? std::wstring() : rel.wstring();
    for (auto& c : w) if (c == L'\\') c = L'/';
    char b[MAX_PATH] = {}; WideCharToMultiByte(CP_ACP, 0, w.c_str(), -1, b, MAX_PATH, nullptr, nullptr); g_searchRel = b;
  }
  g_job = CreateJobObjectW(nullptr, nullptr);
  if (g_job) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{}; li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
               SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li); }
  g_enabled = GetPrivateProfileIntW(L"Textures", L"HD", 0, g_ini.c_str()) != 0;
  std::string s; g_activeAtLaunch = ReadAll(g_gameinfo, s) && HasLine(s);
  Scan();
  SetGameinfo(g_enabled && g_state == TEX_INSTALLED);   // remet gameinfo.txt en accord avec le reglage (ex. apres une verification Steam)
  Log("Textures HD: %s, pack %s, %s ce lancement (chemin %s)", g_enabled ? "activees" : "desactivees",
      g_state == TEX_INSTALLED ? "installe" : (g_state == TEX_READY ? "pret a installer" : "absent"), g_activeAtLaunch ? "chargees pour" : "non chargees pour", g_searchRel.c_str());
}
unsigned Tex_Seq() {
  DWORD nw = GetTickCount();
  if (nw - g_lastScan > 2000) { g_lastScan = nw; Scan(); }
  return g_seq;
}
int Tex_State() { return g_state; }
int Tex_Progress() { return g_prog; }
bool Tex_Enabled() { return g_enabled; }
void Tex_SetEnabled(bool on) {
  g_enabled = on;
  WritePrivateProfileStringW(L"Textures", L"HD", on ? L"1" : L"0", g_ini.c_str());
  SetGameinfo(on && Installed());
  Log("Textures HD: %s (effet au prochain lancement)", on ? "activees" : "desactivees");
  Bump();
}
void Tex_Install() {
  Scan();
  for (int k = 0; k < N_ZIPS; ++k) if (g_zipPath[k].empty()) { Bump(); return; }
  if (g_state == TEX_INSTALLING) return;
  g_state = TEX_INSTALLING; g_prog = 0; SetMsg(L"Préparation…"); Bump();
  Log("Textures HD: installation demandee");
  std::thread(Worker).detach();
}
void Tex_Status(wchar_t* buf, size_t n) {
  switch ((int)g_state) {
  case TEX_MISSING: {
    std::wstring miss; for (int k = 0; k < N_ZIPS; ++k) if (g_zipPath[k].empty()) { if (!miss.empty()) miss += L", "; miss += kZips[k].label; }
    swprintf_s(buf, n, L"Pack optionnel « Dark Messiah Enhanced ». Déposez ses 4 zips (sans les décompresser) dans _mods\\dark_messiah_vr\\textures_hd. Manquant : %ls.", miss.c_str());
    break; }
  case TEX_READY: {
    ULONGLONG t = 0; for (int k = 0; k < N_ZIPS; ++k) t += g_zipSize[k];
    swprintf_s(buf, n, L"Les 4 zips sont prêts (%.1f Go). L'installation occupe environ %.0f Go et prend quelques minutes ; le jeu reste jouable pendant ce temps.", t / 1e9, t * 1.75 / 1e9);
    break; }
  case TEX_INSTALLING: { std::lock_guard<std::mutex> l(g_mx); swprintf_s(buf, n, L"%ls", g_msg.c_str()); break; }
  case TEX_INSTALLED:
    if (g_enabled != g_activeAtLaunch) swprintf_s(buf, n, L"Pack installé. Relancez le jeu pour %ls les textures HD.", g_enabled ? L"activer" : L"désactiver");
    else swprintf_s(buf, n, g_enabled ? L"Pack installé : textures HD actives." : L"Pack installé : textures HD désactivées (textures d'origine).");
    break;
  default: { std::lock_guard<std::mutex> l(g_mx); swprintf_s(buf, n, L"Échec de l'installation : %ls", g_msg.c_str()); break; }
  }
}
}
