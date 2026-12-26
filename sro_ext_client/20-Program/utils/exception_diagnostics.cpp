#include "pch.hpp"
#include "utils/exception_diagnostics.hpp"
#include <cstdarg>
#include <cstdio>

namespace ext_client::utils::exception_diagnostics {
  HANDLE output = INVALID_HANDLE_VALUE;
  volatile LONG busy = 0;
  HMODULE client_module = nullptr;
  struct signature {
    DWORD code{}, tid{};
    std::uintptr_t ip{}, target{}, access{};
    DWORD count{};
    DWORD last_detail{};
  };
  signature recent[32]{};
  unsigned next_slot = 0;

  bool read(const void* address, void* destination, SIZE_T bytes) noexcept {
    SIZE_T copied = 0;
    return ReadProcessMemory(GetCurrentProcess(), address, destination, bytes, &copied) && copied == bytes;
  }

  void line(const char* format, ...) noexcept {
    if (output == INVALID_HANDLE_VALUE) return;
    char text[1536];
    va_list args;
    va_start(args, format);
    const int length = std::vsnprintf(text, sizeof(text) - 2, format, args);
    va_end(args);
    if (length < 0) return;
    const unsigned used = length < sizeof(text) - 2 ? static_cast<unsigned>(length) : sizeof(text) - 3;
    text[used] = '\r'; text[used + 1] = '\n';
    DWORD written = 0;
    WriteFile(output, text, used + 2, &written, nullptr);
  }

  bool executable(std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD)) return false;
    const DWORD protection = info.Protect & 0xff;
    return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ ||
           protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
  }

  void location(const char* label, std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info))) {
      line("%s Address=%08X memory=unmapped", label, static_cast<unsigned>(address));
      return;
    }
    if (info.Type != MEM_IMAGE) {
      line("%s Address=%08X Region=%p State=%08X Protect=%08X Type=%08X", label,
           static_cast<unsigned>(address), info.BaseAddress, info.State, info.Protect, info.Type);
      return;
    }
    char path[MAX_PATH]{};
    const auto module = static_cast<HMODULE>(info.AllocationBase);
    GetModuleFileNameA(module, path, MAX_PATH);
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    if (read(module, &dos, sizeof(dos)) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        dos.e_lfanew > 0 && dos.e_lfanew < 1024 * 1024 &&
        read(reinterpret_cast<void*>(base + dos.e_lfanew), &nt, sizeof(nt)) && nt.Signature == IMAGE_NT_SIGNATURE) {
      line("%s Address=%08X Module=%s Base=%08X RVA=%08X PETime=%08X ImageSize=%08X Checksum=%08X", label,
           static_cast<unsigned>(address), path, static_cast<unsigned>(base), static_cast<unsigned>(address-base),
           nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage, nt.OptionalHeader.CheckSum);
    } else {
      line("%s Address=%08X Module=%s Base=%08X RVA=%08X", label,
           static_cast<unsigned>(address), path, static_cast<unsigned>(base), static_cast<unsigned>(address-base));
    }
  }

  void initialize(HMODULE module, const char* path) noexcept {
    client_module = module;
    output = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    line("Exception diagnostics v1; build=%s %s; PID=%u; x86", __DATE__, __TIME__, GetCurrentProcessId());
    line("Reports are first-chance observations; SEH may handle them. EBP frames are bounded; stack candidates are NOT a verified call stack.");
    location("ClientBuild", reinterpret_cast<std::uintptr_t>(module));
    location("GameBuild", reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr)));
  }

  // Called only after the VEH is removed. Serialize against an in-flight writer.
  void shutdown() noexcept {
    while (InterlockedCompareExchange(&busy, 1, 0)) Sleep(1);
    if (output != INVALID_HANDLE_VALUE) CloseHandle(output);
    output = INVALID_HANDLE_VALUE;
    InterlockedExchange(&busy, 0);
  }

  bool detailed(const EXCEPTION_RECORD& exception, DWORD tid, DWORD now) noexcept {
    const auto ip = reinterpret_cast<std::uintptr_t>(exception.ExceptionAddress);
    const auto target = exception.NumberParameters >= 2 ? exception.ExceptionInformation[1] : 0;
    const auto access = exception.NumberParameters >= 1 ? exception.ExceptionInformation[0] : 0;
    for (auto& entry : recent) {
      if (entry.count && entry.code == exception.ExceptionCode && entry.tid == tid &&
          entry.ip == ip && entry.target == target && entry.access == access) {
        if (entry.count != MAXDWORD) ++entry.count;
        if (static_cast<DWORD>(now - entry.last_detail) >= 30000) {
          entry.last_detail = now;
          line("Repeated fault total=%u; refreshing details", entry.count);
          return true;
        }
        // Powers of two provide evidence of recurring faults without per-frame spam.
        if ((entry.count & (entry.count - 1)) == 0)
          line("Repeated Code=%08X IP=%08X TID=%u Target=%08X Total=%u (details suppressed)",
               entry.code, static_cast<unsigned>(ip), tid, static_cast<unsigned>(target), entry.count);
        return false;
      }
    }
    recent[next_slot++ % 32] = {exception.ExceptionCode, tid, ip, target, access, 1, now};
    return true;
  }

  __declspec(noinline) void details(const EXCEPTION_POINTERS& pointers) noexcept {
    const auto& exception = *pointers.ExceptionRecord;
    const DWORD tid = GetCurrentThreadId();
    const DWORD now = GetTickCount();
    if (!detailed(exception, tid, now)) return;
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    line("=== FIRST-CHANCE %04u-%02u-%02uT%02u:%02u:%02u.%03uZ Tick=%u PID=%u TID=%u Code=%08X Flags=%08X ===",
         utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds,
         now, GetCurrentProcessId(), tid, exception.ExceptionCode, exception.ExceptionFlags);
    location("Fault", reinterpret_cast<std::uintptr_t>(exception.ExceptionAddress));
    location("ClientBuild", reinterpret_cast<std::uintptr_t>(client_module));
    for (DWORD i = 0; i < exception.NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i)
      line("ExceptionParameter[%u]=%08X", i, static_cast<unsigned>(exception.ExceptionInformation[i]));
    if ((exception.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || exception.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
        exception.NumberParameters >= 2) {
      const auto operation = exception.ExceptionInformation[0];
      line("Access=%s", operation == 0 ? "read" : operation == 1 ? "write" : operation == 8 ? "execute" : "unknown");
      location("AccessTarget", exception.ExceptionInformation[1]);
    }
    if (!pointers.ContextRecord) return;
    const auto& context = *pointers.ContextRecord;
    line("EIP=%08X ESP=%08X EBP=%08X EFLAGS=%08X ContextFlags=%08X", context.Eip, context.Esp, context.Ebp, context.EFlags, context.ContextFlags);
    line("EAX=%08X EBX=%08X ECX=%08X EDX=%08X ESI=%08X EDI=%08X", context.Eax, context.Ebx, context.Ecx, context.Edx, context.Esi, context.Edi);
    const DWORD registers[] = {context.Eax, context.Ebx, context.Ecx, context.Edx, context.Esi, context.Edi};
    const char* names[] = {"EAX", "EBX", "ECX", "EDX", "ESI", "EDI"};
    for (unsigned i = 0; i < 6; ++i) {
      DWORD words[4]{};
      if (read(reinterpret_cast<void*>(registers[i]), words, sizeof(words)))
        line("Memory[%s=%08X] %08X %08X %08X %08X", names[i], registers[i], words[0], words[1], words[2], words[3]);
      else line("Memory[%s=%08X] unreadable", names[i], registers[i]);
    }
    unsigned char instruction[16]{};
    if (read(reinterpret_cast<void*>(context.Eip), instruction, sizeof(instruction))) {
      char hex[49]{};
      for (unsigned i = 0; i < 16; ++i) std::snprintf(hex + i*3, 4, "%02X ", instruction[i]);
      line("InstructionBytes EIP=%08X: %s", context.Eip, hex);
    } else line("InstructionBytes unavailable");
    // EBP chains can be incomplete in optimized builds. Never follow outside
    // the current stack allocation, and require monotonically increasing EBP.
    MEMORY_BASIC_INFORMATION stack_info{};
    const bool stack_known = VirtualQuery(reinterpret_cast<void*>(context.Esp), &stack_info, sizeof(stack_info)) && stack_info.State == MEM_COMMIT;
    std::uintptr_t frame = context.Ebp;
    for (unsigned i = 0; stack_known && i < 32 && frame >= context.Esp && frame-context.Esp < 1024*1024 && !(frame & 3); ++i) {
      MEMORY_BASIC_INFORMATION region{};
      if (!VirtualQuery(reinterpret_cast<void*>(frame), &region, sizeof(region)) || region.AllocationBase != stack_info.AllocationBase) break;
      DWORD pair[2]{};
      if (!read(reinterpret_cast<void*>(frame), pair, sizeof(pair))) break;
      line("EBPFrame[%u] Frame=%08X Next=%08X Return=%08X", i, static_cast<unsigned>(frame), pair[0], pair[1]);
      if (executable(pair[1])) location("EBPReturn", pair[1]);
      if (pair[0] <= frame) break;
      frame = pair[0];
    }
    line("Raw stack: up to 128 DWORDs from saved ESP (includes arguments and data)");
    unsigned candidates = 0;
    for (unsigned i = 0; stack_known && i < 128; i += 4) {
      const auto address = static_cast<std::uintptr_t>(context.Esp) + i*4;
      DWORD words[4]{};
      if (!read(reinterpret_cast<void*>(address), words, sizeof(words))) break;
      line("Stack+%03X [%08X] %08X %08X %08X %08X", i*4, static_cast<unsigned>(address), words[0], words[1], words[2], words[3]);
      for (unsigned j = 0; j < 4 && candidates < 24; ++j) {
        if (executable(words[j])) {
          line("StackCandidate[%u] ESP+%03X", candidates++, (i+j)*4);
          location("Candidate", words[j]);
        }
      }
    }
    line("=== END FIRST-CHANCE ===");
  }

  void report(EXCEPTION_POINTERS* pointers) noexcept {
    if (!pointers || !pointers->ExceptionRecord || output == INVALID_HANDLE_VALUE) return;
    const DWORD code = pointers->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_STACK_OVERFLOW) return;
    if (InterlockedCompareExchange(&busy, 1, 0)) return; // Reentry or another faulting thread: never wait here.
    __try {
      if (code == EXCEPTION_STACK_OVERFLOW) {
        // No formatted output, probes or stack walking on an exhausted stack.
        static const char message[] = "FIRST-CHANCE stack overflow; detailed capture skipped\r\n";
        DWORD written = 0;
        WriteFile(output, message, sizeof(message)-1, &written, nullptr);
      } else {
        __try { details(*pointers); }
        __except (EXCEPTION_EXECUTE_HANDLER) {
          static const char message[] = "Diagnostic capture failed; original exception continues\r\n";
          DWORD written = 0;
          WriteFile(output, message, sizeof(message)-1, &written, nullptr);
        }
      }
    } __finally {
      InterlockedExchange(&busy, 0);
    }
  }
}
