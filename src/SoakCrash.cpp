// ours: a crash in a long unattended run (the soak check, #402) written
// down where the run's output goes - the exception, where it happened (the
// module and its offset) and a minidump for the debugger - instead of the
// process just ending
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>

namespace {
std::string g_out;

LONG WINAPI written(EXCEPTION_POINTERS *e) {
  char module[MAX_PATH] = "?";
  HMODULE mod = nullptr;
  void *at = e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionAddress : nullptr;
  if (at && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCSTR>(at), &mod))
    GetModuleFileNameA(mod, module, sizeof module);
  if (FILE *f = std::fopen((g_out + "/soak-crash.txt").c_str(), "w")) {
    std::fprintf(f, "FAIL crash: exception 0x%08lx at %s+0x%llx\n",
                 e && e->ExceptionRecord ? e->ExceptionRecord->ExceptionCode : 0ul, module,
                 static_cast<unsigned long long>(reinterpret_cast<char *>(at) - reinterpret_cast<char *>(mod)));
    std::fclose(f);
  }
  HANDLE dump = CreateFileA((g_out + "/soak-crash.dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (dump != INVALID_HANDLE_VALUE) {
    MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), e, FALSE};
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump,
                      static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo),
                      e ? &info : nullptr, nullptr, nullptr);
    CloseHandle(dump);
  }
  return EXCEPTION_EXECUTE_HANDLER;
}
} // namespace

void soakCatchCrashes(const std::string &outDir) {
  g_out = outDir;
  SetUnhandledExceptionFilter(written);
}
#else
void soakCatchCrashes(const std::string &) {}
#endif
