#include "crash.h"
#include <Windows.h>
#include <DbgHelp.h>
#include <cstdio>
#include <exception>
#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#pragma comment(lib, "dbghelp.lib")

static wchar_t g_file[MAX_PATH];
static volatile LONG g_done = 0;

static void writeStack(const char* why, CONTEXT ctx)
{
  if (InterlockedExchange(&g_done, 1)) return;
  FILE* f = nullptr;
  if (_wfopen_s(&f, g_file, L"w") || !f) return;
  fprintf(f, "%s, thread %lu\n", why, GetCurrentThreadId()); fflush(f);
  // at once and without help: the plain addresses
  void* frames[62]; const int n = RtlCaptureStackBackTrace(0, 62, frames, nullptr);
  ULONG_PTR low, high; GetCurrentThreadStackLimits(&low, &high);
  fprintf(f, "rip %llx rsp %llx, stack of this thread %llx-%llx\n", ctx.Rip, ctx.Rsp, (unsigned long long)low, (unsigned long long)high);
  for (int i = 0; i < n; ++i) {
    HMODULE m = nullptr; char mod[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)frames[i], &m)) GetModuleFileNameA(m, mod, MAX_PATH);
    const char* s = strrchr(mod, '\\'); fprintf(f, "raw %s+0x%llx\n", s ? s + 1 : mod, (unsigned long long)((char*)frames[i] - (char*)m));
  }
  fflush(f);
  const HANDLE p = GetCurrentProcess();
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
  wchar_t symbols[2048] = L"";  // set by run.ps1
  GetEnvironmentVariableW(L"BMO_TEST_SYMBOLS", symbols, 2048);
  SymInitializeW(p, symbols, TRUE);
  STACKFRAME64 s = {};
  s.AddrPC.Offset = ctx.Rip; s.AddrFrame.Offset = ctx.Rbp; s.AddrStack.Offset = ctx.Rsp;
  s.AddrPC.Mode = s.AddrFrame.Mode = s.AddrStack.Mode = AddrModeFlat;
  for (int i = 0; i < 70 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, GetCurrentThread(), &s, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++i) {
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512] = {};
    auto* y = reinterpret_cast<SYMBOL_INFO*>(buf); y->SizeOfStruct = sizeof(SYMBOL_INFO); y->MaxNameLen = 500;
    DWORD64 off = 0; DWORD col = 0; IMAGEHLP_LINE64 line = {sizeof(line)};
    char mod[MAX_PATH] = "?"; if (const auto base = SymGetModuleBase64(p, s.AddrPC.Offset)) GetModuleFileNameA(reinterpret_cast<HMODULE>(base), mod, MAX_PATH);
    const char* m = strrchr(mod, '\\'); m = m ? m + 1 : mod;
    const bool named = SymFromAddr(p, s.AddrPC.Offset, &off, y), at = SymGetLineFromAddr64(p, s.AddrPC.Offset, &col, &line);
    fprintf(f, "%2d %s!%s+0x%llx %s:%lu\n", i, m, named ? y->Name : "?", off, at ? line.FileName : "", at ? line.LineNumber : 0); fflush(f);
  }
  fclose(f);
}

void waitForCrash() { if (g_done) Sleep(20000); }

static LONG CALLBACK onException(EXCEPTION_POINTERS* e)
{
  const DWORD c = e->ExceptionRecord->ExceptionCode;
  if (c == EXCEPTION_ACCESS_VIOLATION || c == EXCEPTION_ILLEGAL_INSTRUCTION || c == EXCEPTION_STACK_OVERFLOW || c == 0xC0000374 || c == EXCEPTION_INT_DIVIDE_BY_ZERO) {
    char why[120]; sprintf_s(why, "exception %08lx, %s address %llx", c, e->ExceptionRecord->NumberParameters > 1 && e->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading", e->ExceptionRecord->NumberParameters > 1 ? (unsigned long long)e->ExceptionRecord->ExceptionInformation[1] : 0ull);
    writeStack(why, *e->ContextRecord);
    TerminateProcess(GetCurrentProcess(), 7);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

bool g_quitWanted = false;

// who tells the program to quit before the test is through?
class QuitWatch : public QObject
{
  bool eventFilter(QObject* o, QEvent* e) override
  {
    if (!g_quitWanted && (e->type() == QEvent::Quit || (e->type() == QEvent::Close && o->inherits("QMainWindow")))) {
      CONTEXT c; RtlCaptureContext(&c);
      writeStack(e->type() == QEvent::Quit ? "asked to quit" : "main window asked to close", c);
    }
    return false;
  }
};

// Every way a program ends itself goes through NtTerminateProcess. Nothing written here
// although the process is gone: somebody else ended it.
static unsigned char* g_nt; static unsigned char g_old[12];
static void patchNt(const unsigned char* bytes) { DWORD o; VirtualProtect(g_nt, 12, PAGE_EXECUTE_READWRITE, &o); memcpy(g_nt, bytes, 12); VirtualProtect(g_nt, 12, o, &o); FlushInstructionCache(GetCurrentProcess(), g_nt, 12); }
static LONG NTAPI onNtTerminate(HANDLE process, LONG code)
{
  patchNt(g_old);
  if ((!process || process == GetCurrentProcess()) && !g_quitWanted) {
    g_done = 0;  // also after another report
    CONTEXT c; RtlCaptureContext(&c); char why[80]; sprintf_s(why, "process ends itself, handle %p, code %ld", process, code);
    wcscat_s(g_file, L".end.txt"); writeStack(why, c);
  }
  return reinterpret_cast<LONG(NTAPI*)(HANDLE, LONG)>(g_nt)(process, code);
}
static void watchEnd()
{
  g_nt = reinterpret_cast<unsigned char*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTerminateProcess"));
  memcpy(g_old, g_nt, 12);
  unsigned char jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0}; void* to = reinterpret_cast<void*>(&onNtTerminate); memcpy(jump + 2, &to, 8);
  patchNt(jump);
}

void catchCrashes(const wchar_t* file)
{
  if (qEnvironmentVariableIsSet("BMO_TEST_EXIT")) watchEnd();
  wcscpy_s(g_file, file);
  AddVectoredExceptionHandler(1, onException);
  std::set_terminate([] { CONTEXT c; RtlCaptureContext(&c); writeStack("terminate", c); TerminateProcess(GetCurrentProcess(), 8); });
  qApp->installEventFilter(new QuitWatch);
  QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] {
    if (!g_quitWanted) { CONTEXT c; RtlCaptureContext(&c); writeStack("quitting", c); }
  });
  atexit([] { if (qEnvironmentVariableIsSet("BMO_TEST_EXIT") && !g_quitWanted) { CONTEXT c; RtlCaptureContext(&c); writeStack("exit", c); } });
}
