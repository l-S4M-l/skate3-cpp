// HOST diagnostic tool (not part of the game): a small sampling profiler for the running viewer (research/PERFORMANCE.md).
// perf_sampler <pid> <seconds> <out-prefix> [interval_us] [main|all] [waits]
// (waits: the .timeline keeps the samples whose leaf is a kernel call: waits, file reads; default busy samples only)
// Every interval it suspends each thread of the process, reads its context, walks its stack (x64 unwind data via DbgHelp)
// and resumes it. At the end the addresses are named from the PDBs next to the modules and three files are written:
//   <out>.txt     per thread: samples, the top exclusive (leaf) and inclusive functions
//   <out>.folded  "thread;outer;...;leaf count" lines (collapsed stacks) for grep / flame graphs
// The game needs a PDB for names (configure the test build with /Zi and link /DEBUG /OPT:REF /OPT:ICF: same code, plus symbols).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#include <timeapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")

namespace {
struct ThreadSamples {
    DWORD id = 0;
    std::uint64_t created = 0;
    std::vector<std::vector<DWORD64>> stacks;
    std::vector<double> at_ms; // each stack's sample time since the start (the .timeline file)
};

std::vector<DWORD> list_threads(DWORD pid) {
    std::vector<DWORD> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    THREADENTRY32 te{sizeof te};
    if (Thread32First(snap, &te))
        do {
            if (te.th32OwnerProcessID == pid) out.push_back(te.th32ThreadID);
        } while (Thread32Next(snap, &te));
    CloseHandle(snap);
    return out;
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: perf_sampler <pid> <seconds> <out-prefix> [interval_us]\n");
        return 2;
    }
    const DWORD pid = static_cast<DWORD>(std::strtoul(argv[1], nullptr, 10));
    const double seconds = std::atof(argv[2]);
    const std::string out = argv[3];
    const long interval_us = argc > 4 ? std::atol(argv[4]) : 1000;
    const bool main_only = argc > 5 && std::string(argv[5]) == "main"; // only the oldest thread: many more samples per second
    const bool keep_waits = argc > 6 && std::string(argv[6]) == "waits";
    HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (!process) {
        std::fprintf(stderr, "OpenProcess %lu failed (%lu)\n", pid, GetLastError());
        return 1;
    }
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    if (!SymInitialize(process, nullptr, TRUE)) {
        std::fprintf(stderr, "SymInitialize failed (%lu)\n", GetLastError());
        return 1;
    }
    timeBeginPeriod(1);
    std::map<DWORD, ThreadSamples> threads;
    std::map<DWORD, HANDLE> handles;
    const auto refresh = [&] {
        for (DWORD id : list_threads(pid)) {
            if (handles.count(id)) continue;
            HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
            if (!t) continue;
            handles[id] = t;
            auto& ts = threads[id];
            ts.id = id;
            FILETIME c{}, e{}, k{}, u{};
            if (GetThreadTimes(t, &c, &e, &k, &u)) ts.created = (std::uint64_t(c.dwHighDateTime) << 32) | c.dwLowDateTime;
        }
    };
    refresh();
    if (main_only && threads.size() > 1) { // keep the oldest thread (the game's main thread)
        DWORD oldest = 0;
        std::uint64_t at = ~0ull;
        for (const auto& [id, t] : threads)
            if (t.created < at) { at = t.created; oldest = id; }
        for (auto it = handles.begin(); it != handles.end();)
            if (it->first != oldest) { CloseHandle(it->second); it = handles.erase(it); } else ++it;
        for (auto it = threads.begin(); it != threads.end();)
            if (it->first != oldest) it = threads.erase(it); else ++it;
    }
    const auto start = std::chrono::steady_clock::now();
    auto last_refresh = start;
    std::uint64_t rounds = 0;
    while (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds) {
        DWORD code = 0;
        if (!GetExitCodeProcess(process, &code) || code != STILL_ACTIVE) break;
        if (!main_only && std::chrono::steady_clock::now() - last_refresh > std::chrono::seconds(1)) {
            refresh();
            last_refresh = std::chrono::steady_clock::now();
        }
        for (auto it = handles.begin(); it != handles.end();) {
            HANDLE t = it->second;
            if (SuspendThread(t) == static_cast<DWORD>(-1)) {
                CloseHandle(t);
                it = handles.erase(it);
                continue;
            }
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(t, &ctx)) {
                STACKFRAME64 f{};
                f.AddrPC.Offset = ctx.Rip;
                f.AddrPC.Mode = AddrModeFlat;
                f.AddrFrame.Offset = ctx.Rbp;
                f.AddrFrame.Mode = AddrModeFlat;
                f.AddrStack.Offset = ctx.Rsp;
                f.AddrStack.Mode = AddrModeFlat;
                std::vector<DWORD64> stack;
                stack.reserve(48);
                for (int d = 0; d < 64; ++d) {
                    if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, t, &f, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) break;
                    if (!f.AddrPC.Offset) break;
                    stack.push_back(f.AddrPC.Offset);
                }
                if (!stack.empty()) {
                    auto& ts = threads[it->first];
                    ts.stacks.push_back(std::move(stack));
                    ts.at_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
                }
            }
            ResumeThread(t);
            ++it;
        }
        ++rounds;
        if (interval_us >= 1000) Sleep(static_cast<DWORD>(interval_us / 1000));
        else {
            const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(interval_us);
            while (std::chrono::steady_clock::now() < until) YieldProcessor();
        }
    }
    timeEndPeriod(1);
    for (auto& [id, t] : handles) CloseHandle(t);

    // Name every address once.
    std::unordered_map<DWORD64, std::string> names;
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
    const auto name_of = [&](DWORD64 a) -> const std::string& {
        auto it = names.find(a);
        if (it != names.end()) return it->second;
        auto* s = reinterpret_cast<SYMBOL_INFO*>(buffer);
        s->SizeOfStruct = sizeof(SYMBOL_INFO);
        s->MaxNameLen = 511;
        DWORD64 disp = 0;
        std::string n;
        if (SymFromAddr(process, a, &disp, s)) n.assign(s->Name, s->NameLen);
        else {
            IMAGEHLP_MODULE64 m{sizeof m};
            char hex[32];
            std::snprintf(hex, sizeof hex, "+0x%llx", static_cast<unsigned long long>(a));
            n = SymGetModuleInfo64(process, a, &m) ? std::string(m.ModuleName) + hex : std::string("?") + hex;
        }
        return names.emplace(a, std::move(n)).first->second;
    };
    // Threads by creation time: the first is the main thread.
    std::vector<ThreadSamples*> order;
    for (auto& [id, t] : threads)
        if (!t.stacks.empty()) order.push_back(&t);
    std::sort(order.begin(), order.end(), [](auto* a, auto* b) { return a->created < b->created; });
    FILE* txt = nullptr;
    FILE* folded = nullptr;
    fopen_s(&txt, (out + ".txt").c_str(), "w");
    fopen_s(&folded, (out + ".folded").c_str(), "w");
    if (!txt || !folded) return 1;
    std::fprintf(txt, "perf_sampler pid %lu, %.1f s, interval %ld us, %llu rounds\n", pid, seconds, interval_us, static_cast<unsigned long long>(rounds));
    FILE* timeline = nullptr; // <ms> t<index> outer;...;leaf, busy samples only (time-ordered per thread)
    fopen_s(&timeline, (out + ".timeline").c_str(), "w");
    int index = 0;
    for (auto* t : order) {
        if (timeline)
            for (std::size_t k = 0; k < t->stacks.size(); ++k) {
                const auto& s = t->stacks[k];
                const std::string& leaf = name_of(s.front());
                if (!keep_waits && (leaf.rfind("Nt", 0) == 0 || leaf.rfind("Zw", 0) == 0)) continue; // waits and other kernel calls
                std::string line;
                for (auto r = s.rbegin(); r != s.rend(); ++r) { if (!line.empty()) line += ';'; line += name_of(*r); }
                std::fprintf(timeline, "%.1f t%d %s\n", t->at_ms[k], index, line.c_str());
            }
        std::unordered_map<std::string, std::uint64_t> excl, incl;
        std::map<std::string, std::uint64_t> folds;
        std::uint64_t idle = 0;
        for (const auto& s : t->stacks) {
            const std::string& leaf = name_of(s.front());
            ++excl[leaf];
            if (leaf.rfind("NtWait", 0) == 0 || leaf.rfind("ZwWait", 0) == 0 || leaf.rfind("NtDelayExecution", 0) == 0 || leaf.rfind("NtRemoveIoCompletion", 0) == 0 ||
                leaf.rfind("ZwRemoveIoCompletion", 0) == 0 || leaf.rfind("NtUserMsgWaitForMultipleObjectsEx", 0) == 0 || leaf.rfind("NtWaitForAlertByThreadId", 0) == 0 ||
                leaf.rfind("ZwDelayExecution", 0) == 0)
                ++idle;
            std::set<std::string> seen;
            std::string fold = "t" + std::to_string(index);
            for (auto r = s.rbegin(); r != s.rend(); ++r) {
                const std::string& n = name_of(*r);
                if (seen.insert(n).second) ++incl[n];
                fold += ';';
                fold += n;
            }
            ++folds[fold];
        }
        const double n = static_cast<double>(t->stacks.size());
        std::fprintf(txt, "\n==== thread %d (id %lu) samples %zu, idle (wait leaf) %.1f%%\n", index, t->id, t->stacks.size(), 100.0 * idle / n);
        const auto top = [&](const char* title, const std::unordered_map<std::string, std::uint64_t>& m, std::size_t count) {
            std::vector<std::pair<std::string, std::uint64_t>> v(m.begin(), m.end());
            std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
            std::fprintf(txt, "-- %s\n", title);
            for (std::size_t i = 0; i < v.size() && i < count; ++i)
                std::fprintf(txt, "%6.2f%% %7llu  %s\n", 100.0 * v[i].second / n, static_cast<unsigned long long>(v[i].second), v[i].first.c_str());
        };
        if (idle < t->stacks.size() * 98 / 100) {
            top("exclusive", excl, 60);
            top("inclusive", incl, 120);
        }
        for (const auto& [f, c] : folds) std::fprintf(folded, "%s %llu\n", f.c_str(), static_cast<unsigned long long>(c));
        ++index;
    }
    std::fclose(txt);
    std::fclose(folded);
    if (timeline) std::fclose(timeline);
    SymCleanup(process);
    CloseHandle(process);
    std::printf("perf_sampler: %llu rounds, %zu threads -> %s.txt / .folded\n", static_cast<unsigned long long>(rounds), order.size(), out.c_str());
    return 0;
}
