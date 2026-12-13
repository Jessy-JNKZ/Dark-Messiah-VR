#include "trace.h"
#include "log.h"
#include <dbghelp.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace dmvr {
namespace {
bool g_on = false;
std::wstring g_dir;
HANDLE g_file = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_cs;
std::string g_buf;
struct Shot { std::wstring path; int w, h; std::vector<unsigned char> rgb; };
std::vector<Shot*> g_shots;
volatile LONG g_want = 0;
char g_why[48] = "";
int g_nShot = 0;
DWORD g_lastShot = 0;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;

void Flush() {
  std::string out;
  EnterCriticalSection(&g_cs); out.swap(g_buf); LeaveCriticalSection(&g_cs);
  DWORD n; if (!out.empty()) WriteFile(g_file, out.data(), (DWORD)out.size(), &n, nullptr);
}

void WriteBmp(const Shot& s) {
  const int row = (s.w * 3 + 3) & ~3;
  BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
  fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + row * s.h;
  ih.biSize = sizeof ih; ih.biWidth = s.w; ih.biHeight = -s.h; ih.biPlanes = 1; ih.biBitCount = 24;
  HANDLE f = CreateFileW(s.path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD n; WriteFile(f, &fh, sizeof fh, &n, nullptr); WriteFile(f, &ih, sizeof ih, &n, nullptr);
  WriteFile(f, s.rgb.data(), (DWORD)s.rgb.size(), &n, nullptr);
  CloseHandle(f);
}

DWORD WINAPI Writer(LPVOID) {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
  for (;;) {
    Sleep(250);
    Flush();
    for (;;) {
      Shot* s = nullptr;
      EnterCriticalSection(&g_cs); if (!g_shots.empty()) { s = g_shots.front(); g_shots.erase(g_shots.begin()); } LeaveCriticalSection(&g_cs);
      if (!s) break;
      WriteBmp(*s); delete s;
    }
  }
}

void Where(const void* a, char* out, size_t n) {
  HMODULE m = nullptr; char path[MAX_PATH] = "";
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &m) && m && GetModuleFileNameA(m, path, MAX_PATH)) {
    const char* b = strrchr(path, '\\');
    snprintf(out, n, "%s+0x%X", b ? b + 1 : path, (unsigned)((const BYTE*)a - (const BYTE*)m));
  } else snprintf(out, n, "%p", a);
}

// premiere chance : la plupart sont rattrapees par le jeu ; on garde une ligne par adresse (40 au plus)
LONG CALLBACK Vectored(EXCEPTION_POINTERS* e) {
  const DWORD c = e->ExceptionRecord->ExceptionCode;
  if (c != EXCEPTION_ACCESS_VIOLATION && c != EXCEPTION_ILLEGAL_INSTRUCTION && c != EXCEPTION_INT_DIVIDE_BY_ZERO && c != 0xC0000374) return EXCEPTION_CONTINUE_SEARCH;
  static void* seen[40]; static volatile LONG n = 0;
  void* a = e->ExceptionRecord->ExceptionAddress;
  for (LONG i = 0; i < n && i < 40; ++i) if (seen[i] == a) return EXCEPTION_CONTINUE_SEARCH;
  const LONG k = InterlockedIncrement(&n) - 1;
  if (k < 40) {
    seen[k] = a;
    char w[128]; Where(a, w, sizeof w);
    const ULONG_PTR* p = e->ExceptionRecord->ExceptionInformation;
    Trace("EXCEPTION 1re chance 0x%08lX a %s%s 0x%08lX (fil %lu)", c, w, c == EXCEPTION_ACCESS_VIOLATION ? (p[0] ? " ecriture" : " lecture") : "",
          c == EXCEPTION_ACCESS_VIOLATION ? (unsigned long)p[1] : 0ul, GetCurrentThreadId());
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

LONG WINAPI Unhandled(EXCEPTION_POINTERS* e) {
  static volatile LONG once = 0;
  if (InterlockedExchange(&once, 1) == 0) {
    char w[128]; Where(e->ExceptionRecord->ExceptionAddress, w, sizeof w);
    Trace("PLANTAGE 0x%08lX a %s (fil %lu)", e->ExceptionRecord->ExceptionCode, w, GetCurrentThreadId());
    Flush();
    typedef BOOL (WINAPI* Dump)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
    HMODULE h = LoadLibraryW(L"dbghelp.dll");
    Dump dump = h ? (Dump)GetProcAddress(h, "MiniDumpWriteDump") : nullptr;
    if (dump) {
      HANDLE f = CreateFileW((g_dir + L"\\plantage.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mi{ GetCurrentThreadId(), e, FALSE };
        const BOOL ok = dump(GetCurrentProcess(), GetCurrentProcessId(), f, (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithIndirectlyReferencedMemory), &mi, nullptr, nullptr);
        CloseHandle(f);
        Trace("PLANTAGE : vidage %s", ok ? "ecrit (plantage.dmp)" : "ECHEC");
        Flush();
      }
    }
  }
  return g_prevFilter ? g_prevFilter(e) : EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

void Trace_Init(const std::wstring& modDir) {
  if (g_on) return;
  SYSTEMTIME t; GetLocalTime(&t);
  wchar_t name[64]; swprintf_s(name, L"\\session_%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  CreateDirectoryW((modDir + L"\\tests").c_str(), nullptr);
  g_dir = modDir + L"\\tests" + name;
  CreateDirectoryW(g_dir.c_str(), nullptr);
  g_file = CreateFileW((g_dir + L"\\trace.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (g_file == INVALID_HANDLE_VALUE) return;
  InitializeCriticalSection(&g_cs);
  g_buf.reserve(1 << 20);
  g_on = true;
  AddVectoredExceptionHandler(0, Vectored);
  HANDLE th = CreateThread(nullptr, 0, Writer, nullptr, 0, nullptr);   // demarre apres DllMain
  if (th) CloseHandle(th);
}

bool Trace_On() { return g_on; }

void Trace_Line(const char* line) {
  if (!g_on) return;
  EnterCriticalSection(&g_cs);
  if (g_buf.size() < (8u << 20)) g_buf += line;
  LeaveCriticalSection(&g_cs);
}

void Trace(const char* fmt, ...) {
  if (!g_on) return;
  char line[1400];
  SYSTEMTIME t; GetLocalTime(&t);
  int n = snprintf(line, 32, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list ap; va_start(ap, fmt);
  vsnprintf(line + n, sizeof(line) - n - 3, fmt, ap);
  va_end(ap);
  line[sizeof(line) - 3] = 0;
  strcat_s(line, "\r\n");
  Trace_Line(line);
}

void Trace_InstallCrashFilter() { if (g_on) g_prevFilter = SetUnhandledExceptionFilter(Unhandled); }

void Trace_RequestShot(const char* why) {
  if (!g_on || g_nShot >= 250 || g_want) return;
  const DWORD now = GetTickCount();
  const bool marker = strncmp(why, "marqueur", 8) == 0;   // "main" commence aussi par m : ces captures echappaient a la limite
  if (!marker && now - g_lastShot < 4000) return;
  strncpy_s(g_why, why, _TRUNCATE);
  InterlockedExchange(&g_want, 1);
}

void Trace_Shot(const void* bgra, int pitch, int w, int h) {
  if (!g_on || !InterlockedExchange(&g_want, 0)) return;
  g_lastShot = GetTickCount();
  Shot* s = new Shot;
  s->w = w / 2; s->h = h / 2;
  const int row = (s->w * 3 + 3) & ~3;
  s->rgb.assign((size_t)row * s->h, 0);
  for (int y = 0; y < s->h; ++y) {
    const unsigned char* src = (const unsigned char*)bgra + (size_t)y * 2 * pitch;
    unsigned char* d = s->rgb.data() + (size_t)y * row;
    for (int x = 0; x < s->w; ++x, src += 8, d += 3) { d[0] = src[0]; d[1] = src[1]; d[2] = src[2]; }
  }
  wchar_t name[96]; swprintf_s(name, L"\\img_%03d_%hs.bmp", ++g_nShot, g_why);
  s->path = g_dir + name;
  Trace("CAPTURE img_%03d_%s.bmp", g_nShot, g_why);
  EnterCriticalSection(&g_cs); g_shots.push_back(s); LeaveCriticalSection(&g_cs);
}
}  // namespace dmvr
