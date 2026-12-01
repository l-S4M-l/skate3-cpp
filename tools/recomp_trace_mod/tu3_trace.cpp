// TU3 trace / replay mod for the ReXGlue Skate 3 recomp (Skate3Recomp-Windows). HOST tooling: nothing here is game data.
//
// Loaded by the recomp's XInput1_4.dll proxy modloader (it LoadLibrary's every DLL under Mods\). It:
//  - finds guest memory through rexruntime's exported rex::Runtime::instance() / virtual_membase();
//  - hooks guest functions that the game reaches through INDIRECT calls (vtables / bctrl) by swapping their entry in the
//    recomp's function table (guest image end 0x831B0000, one 8-byte host pointer per guest instruction from the code base
//    0x82380000; skate3.exe's indirect calls load [base + 0x831B0000 + (target - 0x82380000) * 2]);
//  - records, once per call of the tick hook, the pad the game last read and skater fields read from guest memory
//    (big-endian) into recordings\tu3-<time>.trace.tsv (the port's --pad-record columns, then the configured watches) and
//    recordings\tu3-<time>.script.txt (the port's `TICK pad BUTTONS_HEX LT RT LX LY RX RY` lines, replayable there);
//  - F8 (game window focused): replays the configured pad script from the next tick, overriding pad 0 through the proxy's
//    XInputGetState function-pointer slot; F7 writes a marker comment; F6 starts a new recording pair;
//  - blocks (2026-11-22, nate pop): raw snapshots of whole guest objects (Player, Processed, the state object, Skeleton,
//    SkateboardBody, trajectory selector ...) after each of the Player's update phases, delta-coded into
//    recordings\tu3-<time>.blocks.bin, so one recording answers questions nobody asked when it was made
//    (tu3_blocks.py reads it); call probes log the arguments of indirectly called guest functions into .calls.tsv;
//    the skater's riding fields and a copy of the save's SKATER.P are stored with every recording.
//
// Configuration: tu3_trace.ini next to the DLL (see the default written on first run).
#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::uint32_t kImageEnd = 0x831B0000u;  // function table start (guest)
constexpr std::uint32_t kCodeBase = 0x82380000u;
constexpr std::uint32_t kCodeSize = 0x00C2E16Cu;  // 82380000-82F9E16C (skate3.log "Function table initialized")
constexpr std::uint32_t kGetIdGrindTrick = 0x82D33160u; // li r3,202; blr: the self test of the table and of PPCContext.r3

using PPCFunc = void (*)(void* ctx, std::uint8_t* base);
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

std::filesystem::path g_dir;  // the mod folder
std::ofstream g_log;
std::mutex g_log_mutex;
std::uint8_t* g_base = nullptr;

void log(const std::string& s) {
    std::lock_guard lock(g_log_mutex);
    if (!g_log.is_open()) return;
    std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%H:%M:%S", std::localtime(&t));
    g_log << '[' << stamp << "] " << s << std::endl;
}

std::string hex32(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08X", v);
    return b;
}

// ---- guest memory (big-endian) ----
// skate3.exe's loads and stores add 0x1000 for guest addresses >= 0xE0000000 (`cmp edx,0E0000000h; setae r9b; shl r9d,0Ch`).
std::uint8_t* host(std::uint32_t a) { return g_base + a + (a >= 0xE0000000u ? 0x1000u : 0u); }
// Readability per 64 KB guest granule, cached: VirtualQuery walks the page tables of the whole (huge) committed guest
// region to size it and cost ~0.5 ms per call here, which slowed the game to ~35 ticks/s when it ran ~25 times a tick.
// 0 unknown, 1 readable, 2 not readable (2 is forgotten every few seconds by the worker). Stale entries are covered by
// the __try around every hot-path reader.
std::atomic<std::uint8_t> g_granule[0x10000];
bool granule_ok(std::uint32_t g) {
    const auto s = g_granule[g].load(std::memory_order_relaxed);
    if (s) return s == 1;
    const std::uint32_t a = g << 16;
    MEMORY_BASIC_INFORMATION mbi{};
    bool ok = VirtualQuery(host(a), &mbi, sizeof mbi) && mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
              reinterpret_cast<std::uintptr_t>(host(a)) + 0x10000u <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    g_granule[g].store(ok ? 1 : 2, std::memory_order_relaxed);
    return ok;
}
bool guest_ok(std::uint32_t a, std::uint32_t n = 4) {
    if (!g_base || a < 0x00010000u || a + n < a) return false;
    for (std::uint32_t g = a >> 16; g <= (a + n - 1) >> 16; ++g)
        if (!granule_ok(g)) return false;
    return true;
}
void forget_unreadable_granules() {
    for (auto& g : g_granule) {
        std::uint8_t two = 2;
        g.compare_exchange_strong(two, 0, std::memory_order_relaxed);
    }
}
// Uncached (VirtualQuery every call): only for the startup wait, where the answer changes while the runtime maps memory.
// (Cached, the first "not mapped yet" stuck and the worker never got past the wait: F8 did nothing, 2026-10-30.)
bool guest_committed(std::uint32_t a, std::uint32_t n) {
    if (!g_base || a < 0x00010000u || a + n < a) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(host(a), &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return reinterpret_cast<std::uintptr_t>(host(a)) + n <= reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}
std::uint32_t be32(std::uint32_t a) { return _byteswap_ulong(*reinterpret_cast<const std::uint32_t*>(host(a))); }
std::uint16_t be16(std::uint32_t a) { return _byteswap_ushort(*reinterpret_cast<const std::uint16_t*>(host(a))); }
float bef(std::uint32_t a) { const std::uint32_t u = be32(a); float f; std::memcpy(&f, &u, 4); return f; }
PPCFunc* table_slot(std::uint32_t guest) {
    return reinterpret_cast<PPCFunc*>(g_base + kImageEnd + static_cast<std::uint64_t>(guest - kCodeBase) * 2u);
}

// ---- address chains: "this +6B4 * +10" = r3 of the hook, add, dereference (u32 guest pointer), add ... ----
struct Chain {
    bool from_this = true;
    bool from_gm = false;  // "gm": the GameModule captured by the context hook
    std::uint32_t start = 0;
    std::vector<std::int64_t> ops;  // >= 0: add; -1: dereference
    bool valid = false;
};
Chain parse_chain(const std::string& text) {
    Chain c;
    std::istringstream in(text);
    std::string tok;
    if (!(in >> tok)) return c;
    if (tok == "this") c.from_this = true;
    else if (tok == "gm") { c.from_this = false; c.from_gm = true; }
    else { c.from_this = false; c.start = static_cast<std::uint32_t>(std::stoul(tok, nullptr, 16)); }
    while (in >> tok) {
        if (tok == "*") c.ops.push_back(-1);
        else if (tok[0] == '+') c.ops.push_back(static_cast<std::int64_t>(std::stoul(tok.substr(1), nullptr, 16)));
        else if (tok[0] == '-') c.ops.push_back(static_cast<std::int64_t>(0x100000000ll - std::stoll(tok.substr(1), nullptr, 16)));
        else return c;
    }
    c.valid = true;
    return c;
}
// GameModule (r3 of GameModule::Update 826D78B0, reached only through vtables 8230C764 / 823451B8), captured by the
// context hook: +4 SimController, +8 Simulation (+184 the gesture driver 82696030 runs on in SimUpdate1 82859EB4).
std::atomic<std::uint32_t> g_gm{0};
std::optional<std::uint32_t> resolve(const Chain& c, std::uint32_t self) {
    if (!c.valid) return std::nullopt;
    if (c.from_gm && !g_gm.load()) return std::nullopt;
    std::uint32_t a = c.from_this ? self : c.from_gm ? g_gm.load() : c.start;
    for (const auto op : c.ops) {
        if (op < 0) {
            if (!guest_ok(a)) return std::nullopt;
            a = be32(a);
        } else a = static_cast<std::uint32_t>(a + static_cast<std::uint32_t>(op));
    }
    return a;
}

struct Watch {
    std::string name, type;
    Chain chain;
};
// A raw guest memory block captured into the .blocks.bin file.
struct BlockCfg {
    std::string name, chain_text;
    std::uint32_t size = 0;
    std::uint32_t phases = 0xFFFFFFFFu;  // bit N: captured at phase N (0 = the tick hook, the end of the tick)
    Chain chain;
};
struct PhaseHook {
    std::uint32_t guest = 0;
    int phase = 0;  // 1..31
};
struct CallCfg {
    std::string name;
    std::uint32_t guest = 0;
};

// ---- configuration ----
struct Config {
    std::vector<BlockCfg> blocks;
    std::vector<PhaseHook> phase_hooks;      // Player functions (same vtable / filter as the tick hook), blocks captured after each
    std::vector<CallCfg> calls;              // indirectly called guest functions whose calls are logged
    bool blocks_enabled = true;
    bool copy_save = true;                   // copy the save's SKATER.P next to every recording
    std::uint32_t keyframe_ticks = 600;      // a full copy of every block at least this often
    std::uint32_t blocks_max_mb = 4000;      // block capture stops when a .blocks.bin reaches this size
    std::vector<std::uint32_t> tick_hooks;  // guest functions whose (indirect) calls mark a tick; r3 = this
    std::uint32_t tick_hook_filter_vtable = 0; // optional: only count calls whose *this == this vtable
    Chain filter;                            // optional: only count calls whose u32 at the chain == filter_value
    std::uint32_t filter_value = 0;
    std::uint32_t pad_hook = 0;              // optional: cXenonPadDevice::SampleButtons
    std::uint32_t context_hook = 0;          // optional: GameModule::Update 826D78B0, its r3 becomes the chain start "gm"
    Chain deck;                             // the deck body (position +16, velocity +32, rows +64 / +80 / +96)
    Chain phys;                              // u32 physics state id
    std::vector<Watch> watches;
    std::filesystem::path replay_script;
} g_cfg;

const char* kDefaultIni =
    "# tu3_trace.ini - TU3 trace / replay mod (see tools/recomp_trace_mod in the port repo).\n"
    "# Chains: 'this' (= r3 of the tick hook) or a guest hex address, then '+HEX' (add) and '*' (read a u32 guest pointer).\n"
    "# tick_hook=GUEST_HEX       a guest function reached through an indirect call, once per skater tick (repeatable)\n"
    "# tick_vtable=GUEST_HEX     optional: only calls whose this->vtable is this value count\n"
    "# filter=CHAIN VALUE        optional: only calls whose u32 at CHAIN equals VALUE (decimal) count\n"
    "# deck=CHAIN                the deck physics body (TU3 body: position +16, velocity +32, rotation rows +64/+80/+96)\n"
    "# phys=CHAIN                the current physical state object's vtable, written as its id (100 PhysicsGround ... 201 KnownAir)\n"
    "# watch=NAME TYPE CHAIN     extra column; TYPE u32 s32 f32 u16 u8 hex\n"
    "# pad_hook=GUEST_HEX        optional: cXenonPadDevice::SampleButtons (r3 device, user at +8; r4 float[24] out), logged per poll\n"
    "# replay=FILE               pad script for F8 (relative to this folder)\n"
    "#\n"
    "# Player = Sk8::Physics::PhysicalPlayerHiLOD (vtable 82328688). Slot 16 (+64) 82DB6CB0 = 'Post 5-Jobs', the last per-tick\n"
    "# call, reached from RunPhysicsJobs 8275F1E8 through the vcall thunk 829CC608 (bctr). Player+1796 current state object,\n"
    "# Player+1804 Processed (+2500 new state id, +2504 previous, +2528 physics mode, +2604 timestep), Player+8 Actor\n"
    "# (+1768 skater index), Player+1344 state time, Player+1880 Skateboard -> +12 SkateboardBody -> +24 parts container ->\n"
    "# +8 parts (96 B each) -> part 6 +76 = +652 deck body. (TU3 listing, 2026-10-30.)\n"
    "tick_hook=82DB6CB0\n"
    "tick_vtable=82328688\n"
    "filter=this +8 * +6E8 0\n"
    "deck=this +758 * +C * +18 * +8 * +28C *\n"
    "phys=this +704 * +0\n"
    "watch=prev_phys u32 this +70C * +9C8\n"
    "watch=state_vt hex this +704 *\n"
    "watch=state_time f32 this +540\n"
    "watch=dt f32 this +70C * +A2C\n"
    "watch=phys_mode hex this +70C * +9E0\n"
    "watch=actor_index u32 this +8 * +6E8\n"
    "# The selector's animated-board test 82BDC6C8 (Skeleton = Player+1884): mode Skeleton+16420 (2 = animated), else\n"
    "# |Z.y| of the animation board (lane 1 of the vector at Skeleton+12656 = +12660) > MaxDeckZAxisYForAnimatedDeck.\n"
    "watch=skel_mode u32 this +75C * +4024\n"
    "watch=skel_board_zy f32 this +75C * +3174\n"
    "# Processed flag words (Processed = Player+1804): 2468 (bit 20 = AnimOut stance byte, board flipped), 2472, 2476.\n"
    "watch=proc_2468 hex this +70C * +9A4\n"
    "watch=proc_2472 hex this +70C * +9A8\n"
    "watch=proc_2476 hex this +70C * +9AC\n"
    "# The skater animation service's transition-node pool (Actor+1804 = service+14960, Actor::UpdatePhase2 82593128;\n"
    "# SkaterAnim 82B97F50 sizes it 4 nodes / 3 blends): live nodes service+14172, live blends service+14428.\n"
    "watch=anim_nodes u32 this +8 * +70C * -314\n"
    "watch=anim_blends u32 this +8 * +70C * -214\n"
    "# The animated board target (UpdateAnimatedSkateboard 82BDDA38 stores it at Processed+0..63, 82BDDB5C): Z column.\n"
    "watch=target_zx f32 this +70C * +20\n"
    "watch=target_zy f32 this +70C * +24\n"
    "watch=target_zz f32 this +70C * +28\n"
    "# ... and its position row (Processed+48..56; during BipedAir the board hook target before the fast blend).\n"
    "watch=target_px f32 this +70C * +30\n"
    "watch=target_py f32 this +70C * +34\n"
    "watch=target_pz f32 this +70C * +38\n"
    "# CharacterGesture's publication (8258FB30 on the MotionGraph interface = *(actor +1800), actor = *(Player+8)): gesture\n"
    "# catalog id +3300, active byte +3304, down byte +3305; the busy-hand counts select_hands 82BAB258 reads (+3160 / +3164).\n"
    "watch=gesture_id u32 this +8 * +708 * +CE4\n"
    "watch=gesture_on u8 this +8 * +708 * +CE8\n"
    "watch=gesture_down u8 this +8 * +708 * +CE9\n"
    "watch=busy_hand0 u32 this +8 * +708 * +C58\n"
    "watch=busy_hand1 u32 this +8 * +708 * +C5C\n"
    "# The 24 physical skater parts the game renders (render pose job 82DB95E8 param+640 <- 82DB6AB4..6AC0: Skeleton\n"
    "# (Player+1884, Player vtable slot 31 82DB1670) +8016, 64 B per part): part i position = Skeleton +8064 +64*i.\n"
    "watch=part00_x f32 this +75C * +1F80\n"
    "watch=part00_y f32 this +75C * +1F84\n"
    "watch=part00_z f32 this +75C * +1F88\n"
    "watch=part01_x f32 this +75C * +1FC0\n"
    "watch=part01_y f32 this +75C * +1FC4\n"
    "watch=part01_z f32 this +75C * +1FC8\n"
    "watch=part02_x f32 this +75C * +2000\n"
    "watch=part02_y f32 this +75C * +2004\n"
    "watch=part02_z f32 this +75C * +2008\n"
    "watch=part03_x f32 this +75C * +2040\n"
    "watch=part03_y f32 this +75C * +2044\n"
    "watch=part03_z f32 this +75C * +2048\n"
    "watch=part04_x f32 this +75C * +2080\n"
    "watch=part04_y f32 this +75C * +2084\n"
    "watch=part04_z f32 this +75C * +2088\n"
    "watch=part05_x f32 this +75C * +20C0\n"
    "watch=part05_y f32 this +75C * +20C4\n"
    "watch=part05_z f32 this +75C * +20C8\n"
    "watch=part06_x f32 this +75C * +2100\n"
    "watch=part06_y f32 this +75C * +2104\n"
    "watch=part06_z f32 this +75C * +2108\n"
    "watch=part07_x f32 this +75C * +2140\n"
    "watch=part07_y f32 this +75C * +2144\n"
    "watch=part07_z f32 this +75C * +2148\n"
    "watch=part08_x f32 this +75C * +2180\n"
    "watch=part08_y f32 this +75C * +2184\n"
    "watch=part08_z f32 this +75C * +2188\n"
    "watch=part09_x f32 this +75C * +21C0\n"
    "watch=part09_y f32 this +75C * +21C4\n"
    "watch=part09_z f32 this +75C * +21C8\n"
    "watch=part10_x f32 this +75C * +2200\n"
    "watch=part10_y f32 this +75C * +2204\n"
    "watch=part10_z f32 this +75C * +2208\n"
    "watch=part11_x f32 this +75C * +2240\n"
    "watch=part11_y f32 this +75C * +2244\n"
    "watch=part11_z f32 this +75C * +2248\n"
    "watch=part12_x f32 this +75C * +2280\n"
    "watch=part12_y f32 this +75C * +2284\n"
    "watch=part12_z f32 this +75C * +2288\n"
    "watch=part13_x f32 this +75C * +22C0\n"
    "watch=part13_y f32 this +75C * +22C4\n"
    "watch=part13_z f32 this +75C * +22C8\n"
    "watch=part14_x f32 this +75C * +2300\n"
    "watch=part14_y f32 this +75C * +2304\n"
    "watch=part14_z f32 this +75C * +2308\n"
    "watch=part15_x f32 this +75C * +2340\n"
    "watch=part15_y f32 this +75C * +2344\n"
    "watch=part15_z f32 this +75C * +2348\n"
    "watch=part16_x f32 this +75C * +2380\n"
    "watch=part16_y f32 this +75C * +2384\n"
    "watch=part16_z f32 this +75C * +2388\n"
    "watch=part17_x f32 this +75C * +23C0\n"
    "watch=part17_y f32 this +75C * +23C4\n"
    "watch=part17_z f32 this +75C * +23C8\n"
    "watch=part18_x f32 this +75C * +2400\n"
    "watch=part18_y f32 this +75C * +2404\n"
    "watch=part18_z f32 this +75C * +2408\n"
    "watch=part19_x f32 this +75C * +2440\n"
    "watch=part19_y f32 this +75C * +2444\n"
    "watch=part19_z f32 this +75C * +2448\n"
    "watch=part20_x f32 this +75C * +2480\n"
    "watch=part20_y f32 this +75C * +2484\n"
    "watch=part20_z f32 this +75C * +2488\n"
    "watch=part21_x f32 this +75C * +24C0\n"
    "watch=part21_y f32 this +75C * +24C4\n"
    "watch=part21_z f32 this +75C * +24C8\n"
    "watch=part22_x f32 this +75C * +2500\n"
    "watch=part22_y f32 this +75C * +2504\n"
    "watch=part22_z f32 this +75C * +2508\n"
    "watch=part23_x f32 this +75C * +2540\n"
    "watch=part23_y f32 this +75C * +2544\n"
    "watch=part23_z f32 this +75C * +2548\n"
    "# The wipeout checks (CheckForAirWipeout 82D90358 -> bad landing 82D90D08; requests = current state object +12):\n"
    "# reason bytes at +20 + r (wo_r0_3 = reasons 0..3, byte 0 first), request values +56 + 4r (wo_v6 = reason 6, speed into\n"
    "# ground), cooldown +192, contact frames +196, request count +200, check mode +208. Their inputs: Processed+400 deck\n"
    "# velocity (SkateboardMotion 80), +592 / +608 COM position / velocity, +2736 landing angle, 2480 / 2484 flags; PhysOut\n"
    "# State (+1800 -> +28) +65 IsWipeout 82DB9100, +78 IsRunout (Fill 82DB6EC0 at 82DB7554..756C).\n"
    "watch=wo_r0_3 hex this +704 * +C * +14\n"
    "watch=wo_r4_7 hex this +704 * +C * +18\n"
    "watch=wo_r8_11 hex this +704 * +C * +1C\n"
    "watch=wo_r16_19 hex this +704 * +C * +24\n"
    "watch=wo_v6 f32 this +704 * +C * +50\n"
    "watch=wo_cool f32 this +704 * +C * +C0\n"
    "watch=wo_cframes u32 this +704 * +C * +C4\n"
    "watch=wo_count u32 this +704 * +C * +C8\n"
    "watch=wo_mode u32 this +704 * +C * +D0\n"
    "watch=p400_x f32 this +70C * +190\n"
    "watch=p400_y f32 this +70C * +194\n"
    "watch=p400_z f32 this +70C * +198\n"
    "watch=com_x f32 this +70C * +250\n"
    "watch=com_y f32 this +70C * +254\n"
    "watch=com_z f32 this +70C * +258\n"
    "watch=com_vx f32 this +70C * +260\n"
    "watch=com_vy f32 this +70C * +264\n"
    "watch=com_vz f32 this +70C * +268\n"
    "watch=landing_angle f32 this +70C * +AB0\n"
    "watch=proc_2480 hex this +70C * +9B0\n"
    "watch=proc_2484 hex this +70C * +9B4\n"
    "watch=is_wipeout u8 this +708 * +1C * +41\n"
    "watch=is_runout u8 this +708 * +1C * +4E\n"
    "# The physical skater (PhysOut +20 PhysOutSkeleton: +64 the physical COM, Skeleton 16144; +416 the root position) and the\n"
    "# board's released bit (SkateboardBody = Player+1880 -> +12, +8384 bit 7: set by LetGoOfSkateboard 82D75440, cleared by\n"
    "# SetStandard 82C03AF8 / TeleportPlayerNow 82DB8998).\n"
    "watch=pcom_x f32 this +708 * +14 * +40\n"
    "watch=pcom_y f32 this +708 * +14 * +44\n"
    "watch=pcom_z f32 this +708 * +14 * +48\n"
    "watch=root_x f32 this +708 * +14 * +1A0\n"
    "watch=root_y f32 this +708 * +14 * +1A4\n"
    "watch=root_z f32 this +708 * +14 * +1A8\n"
    "watch=board_8384 hex this +758 * +C * +20C0\n"
    "pad_hook=8296D3D0\n"
    "# The gesture recogniser's newest right-stick sample (what 82696030 fed the per-stick manager 826962D8 this tick,\n"
    "# after the 0.1 component deadzone, Y negated): GameModule +4 SimController +8 Simulation +184 gesture driver, +4 device\n"
    "# list -> device 0, +36 stick-1 history ring (82699738 push-front: head pointer +16 -> x +0, y +4).\n"
    "context_hook=826D78B0\n"
    "watch=gesture_rx f32 gm +4 * +8 * +B8 * +4 * * +24 * +10 * +0\n"
    "watch=gesture_ry f32 gm +4 * +8 * +B8 * +4 * * +24 * +10 * +4\n"
    "replay=replay.txt\n";

// The block section: appended to an ini that has no `blocks=` line yet (an install from before 2026-11-22 upgrades itself).
const char* kDefaultBlocksIni =
    "\n"
    "# ---- raw memory blocks (2026-11-22) ----\n"
    "# blocks=0|1                          master switch for recordings\\tu3-<time>.blocks.bin (read it with tu3_blocks.py)\n"
    "# keyframe_ticks=N                    a full copy of every block at least every N ticks (the rest are differences)\n"
    "# blocks_max_mb=N                     block capture stops when the file reaches N MB (about 50 MB a minute); F6 starts a new set\n"
    "# copy_save=0|1                       copy the save's SKATER.P next to every recording\n"
    "# phase_hook=GUEST_HEX N              a Player function reached through an indirect call; after it returns the blocks\n"
    "#                                     are captured as phase N (1..31). The tick hook is phase 0, the end of the tick.\n"
    "# block=NAME SIZE_HEX PHASES CHAIN    PHASES: all, end (= the tick hook only) or a list such as 1,5,0\n"
    "# call=NAME GUEST_HEX                 log every indirect call of a guest function (r3..r6, caller, result) into .calls.tsv\n"
    "blocks=1\n"
    "keyframe_ticks=600\n"
    "blocks_max_mb=4000\n"
    "copy_save=1\n"
    "# PhysicalPlayerHiLOD vtable 82328688, slots 7..16: the five update phases RunPhysicsJobs 8275F1E8 runs for every\n"
    "# physical each tick, each followed by its 'Post N-Jobs' call. Engine step: between phase 6 and phase 7.\n"
    "phase_hook=82DB4048 1\n"  // Update1_ProcessInput
    "phase_hook=82DB5588 2\n"  // post 1 (jump counter / jump reference into Processed)
    "phase_hook=82DB5FA8 3\n"  // Update2_SystemLogic
    "phase_hook=82DB6050 4\n"  // post 2
    "phase_hook=82DB6120 5\n"  // Update3_State
    "phase_hook=82DB62F8 6\n"  // post 3
    "phase_hook=82DB6CF0 7\n"  // Update4_PostEngineAdjust
    "phase_hook=82DB6698 8\n"  // post 4
    "phase_hook=82DB6EC0 9\n"  // Update5_ProcessOutput
    "# Player +1796 state object (PhysState: +4 Skateboard, +8 Skeleton, +0xC wipeout requests, +0x10 Processed, +0x14\n"
    "# Reckoning, +0x18 TrajectorySelector, +0x1C SkeletonController), +1800 PhysOut (+4 SkateboardMotion, +8 Air, +0x14\n"
    "# Skeleton, +0x1C State, +0x24 skeleton motion), +1804 Processed, +1880 Skateboard (+12 SkateboardBody -> +24 parts\n"
    "# container -> +8 parts, 96 B each, body pointer at +76), +1884 Skeleton, +8 Actor (+1800 MotionGraph interface,\n"
    "# +1804 skater animation interface: +0x28 posture index, +0x11C style name).\n"
    "block=player 800 all this\n"
    "block=processed C00 all this +70C *\n"
    "block=state 200 all this +704 *\n"
    "block=wipeout 100 all this +704 * +C *\n"
    "block=skeleton 4100 all this +75C *\n"
    "block=reckoning 800 all this +704 * +14 *\n"
    "block=selector 2800 all this +704 * +18 *\n"
    "block=skelctl 200 all this +704 * +1C *\n"
    "block=skateboard 400 all this +758 *\n"
    "block=boardbody 2100 all this +758 * +C *\n"
    "block=boardparts 400 all this +758 * +C * +18 * +8 *\n"
    "block=body0 100 all this +758 * +C * +18 * +8 * +4C *\n"
    "block=body1 100 all this +758 * +C * +18 * +8 * +AC *\n"
    "block=body2 100 all this +758 * +C * +18 * +8 * +10C *\n"
    "block=body3 100 all this +758 * +C * +18 * +8 * +16C *\n"
    "block=body4 100 all this +758 * +C * +18 * +8 * +1CC *\n"
    "block=body5 100 all this +758 * +C * +18 * +8 * +22C *\n"
    "block=deck 100 all this +758 * +C * +18 * +8 * +28C *\n"
    "block=physout 100 all this +708 *\n"
    "block=po_board 100 all this +708 * +4 *\n"
    "block=po_air 200 all this +708 * +8 *\n"
    "block=po_skel 200 all this +708 * +14 *\n"
    "block=po_state 80 all this +708 * +1C *\n"
    "block=po_motion 100 all this +708 * +24 *\n"
    "# The body softening after a landing out of PhysicsAir (research/NATE_POP_TIMING.md 13.3): Skeleton +0x1930 ->\n"
    "# +0xA0 = SkeletonCollision: +0xFB8 the timer, +0xFBC mUnrideableContact (1 = drives at full strength), +0xFE7 the byte\n"
    "# that becomes Processed2484 bit 26; Player +0x734 -> +0x1C0 is half of the request (Update4 82DB6D5C).\n"
    "block=skelcollision 1000 all this +75C * +1930 * +A0 *\n"
    "block=skelbody 400 end this +75C * +1930 *\n"
    "block=p734 200 all this +734 *\n"
    "block=actor 800 end this +8 *\n"
    "block=animiface 200 end this +8 * +70C *\n"
    "block=mgiface D00 end this +8 * +708 *\n"
    "# Who is skating: player table entry 0 (*83067068: +120 stance byte, +124 style, +128.. four gestures, +144 posture)\n"
    "# and the tail of Create-A-Skater record slot 0 (8309A800 +0x2000: truck +4, wheel +8, hat +C, stance +10, style +14,\n"
    "# posture +18, gestures +1C..).\n"
    "block=playertable A8 end 83067068 *\n"
    "block=cacrecord 80 end 8309A800 +2000\n"
    "# The stick gesture recogniser (needs context_hook; GameModule +4 SimController +8 Simulation +184 gesture driver, +4\n"
    "# device list -> device 0, +36 the right stick's history ring). Sizes are generous guesses: the tail of a block may\n"
    "# belong to a neighbour on the heap.\n"
    "block=gesturedrv 200 end gm +4 * +8 * +B8 *\n"
    "block=gesturedev 400 end gm +4 * +8 * +B8 * +4 * *\n"
    "block=stickring 200 end gm +4 * +8 * +B8 * +4 * * +24 *\n"
    "# State changes, to place them between the phases (PhysState vtable slots 4 / 5 = Enter / Exit).\n"
    "call=KnownAir_Enter 82D352D0\n"
    "call=KnownAir_Exit 82D35920\n"
    "call=PhysicsAir_Enter 82D34388\n"
    "call=PhysicsAir_Exit 82D346A0\n"
    "call=GroundAnimation_Enter 82D33BF8\n"
    "call=GroundAnimation_Exit 82D33C70\n"
    "call=PhysicsGround_Enter 82D37538\n";

void load_config() {
    const auto path = g_dir / "tu3_trace.ini";
    if (!std::filesystem::exists(path)) std::ofstream(path) << kDefaultIni;
    {
        // An ini written before the block section existed gets it appended once.
        std::ifstream probe(path);
        std::string l;
        bool has = false;
        while (std::getline(probe, l)) if (l.rfind("blocks=", 0) == 0) has = true;
        probe.close();
        if (!has) {
            std::ofstream(path, std::ios::app) << kDefaultBlocksIni;
            log("ini: block section appended");
        }
    }
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        while (!key.empty() && key.back() == ' ') key.pop_back();
        while (!value.empty() && (value.back() == ' ' || value.back() == '\r')) value.pop_back();
        while (!value.empty() && value.front() == ' ') value.erase(0, 1);
        try {
            if (key == "tick_hook") g_cfg.tick_hooks.push_back(static_cast<std::uint32_t>(std::stoul(value, nullptr, 16)));
            else if (key == "tick_vtable") g_cfg.tick_hook_filter_vtable = static_cast<std::uint32_t>(std::stoul(value, nullptr, 16));
            else if (key == "filter") {
                const auto sp = value.find_last_of(' ');
                if (sp == std::string::npos) throw std::runtime_error("filter");
                g_cfg.filter = parse_chain(value.substr(0, sp));
                g_cfg.filter_value = static_cast<std::uint32_t>(std::stoul(value.substr(sp + 1)));
            } else if (key == "pad_hook") g_cfg.pad_hook = static_cast<std::uint32_t>(std::stoul(value, nullptr, 16));
            else if (key == "context_hook") g_cfg.context_hook = static_cast<std::uint32_t>(std::stoul(value, nullptr, 16));
            else if (key == "deck") g_cfg.deck = parse_chain(value);
            else if (key == "phys") g_cfg.phys = parse_chain(value);
            else if (key == "replay") g_cfg.replay_script = g_dir / value;
            else if (key == "watch") {
                std::istringstream w(value);
                Watch watch;
                w >> watch.name >> watch.type;
                std::string rest;
                std::getline(w, rest);
                watch.chain = parse_chain(rest);
                if (!watch.chain.valid) log("bad watch chain: " + value);
                else g_cfg.watches.push_back(watch);
            } else if (key == "blocks") g_cfg.blocks_enabled = value != "0";
            else if (key == "copy_save") g_cfg.copy_save = value != "0";
            else if (key == "blocks_max_mb") g_cfg.blocks_max_mb = static_cast<std::uint32_t>(std::stoul(value));
            else if (key == "keyframe_ticks") g_cfg.keyframe_ticks = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(std::stoul(value)));
            else if (key == "phase_hook") {
                std::istringstream w(value);
                std::string guest;
                PhaseHook h;
                if (!(w >> guest >> h.phase) || h.phase < 1 || h.phase > 31) throw std::runtime_error("phase_hook");
                h.guest = static_cast<std::uint32_t>(std::stoul(guest, nullptr, 16));
                g_cfg.phase_hooks.push_back(h);
            } else if (key == "call") {
                std::istringstream w(value);
                std::string guest;
                CallCfg c;
                if (!(w >> c.name >> guest)) throw std::runtime_error("call");
                c.guest = static_cast<std::uint32_t>(std::stoul(guest, nullptr, 16));
                g_cfg.calls.push_back(c);
            } else if (key == "block") {
                std::istringstream w(value);
                std::string size, phases;
                BlockCfg b;
                if (!(w >> b.name >> size >> phases)) throw std::runtime_error("block");
                std::getline(w, b.chain_text);
                while (!b.chain_text.empty() && b.chain_text.front() == ' ') b.chain_text.erase(0, 1);
                b.size = static_cast<std::uint32_t>(std::stoul(size, nullptr, 16));
                if (phases == "all") b.phases = 0xFFFFFFFFu;
                else if (phases == "end") b.phases = 1u;
                else {
                    b.phases = 0;
                    std::istringstream list(phases);
                    std::string n;
                    while (std::getline(list, n, ',')) b.phases |= 1u << (std::stoul(n) & 31u);
                }
                b.chain = parse_chain(b.chain_text);
                if (!b.chain.valid || !b.size || b.size > 0x100000u || g_cfg.blocks.size() >= 250) log("bad block: " + value);
                else g_cfg.blocks.push_back(b);
            } else log("unknown ini key: " + key);
        } catch (...) { log("bad ini line: " + line); }
    }
    log("config: " + std::to_string(g_cfg.tick_hooks.size()) + " tick hook(s), " + std::to_string(g_cfg.watches.size()) + " watch(es), " +
        std::to_string(g_cfg.phase_hooks.size()) + " phase hook(s), " + std::to_string(g_cfg.blocks.size()) + " block(s)" + (g_cfg.blocks_enabled ? "" : " (off)") +
        ", " + std::to_string(g_cfg.calls.size()) + " call probe(s)");
}

// ---- pad: what the game last read for user 0, and the replay ----
struct Pad {
    std::uint16_t buttons = 0;
    std::uint8_t lt = 0, rt = 0;
    std::int16_t lx = 0, ly = 0, rx = 0, ry = 0;
    bool operator==(const Pad&) const = default;
};
XInputGetStateFn g_xinput_original = nullptr;
std::mutex g_pad_mutex;
Pad g_last_pad;             // the last state returned to the game for user 0
std::uint64_t g_pad_reads = 0;
std::vector<Pad> g_replay;   // per tick
std::atomic<bool> g_replay_armed{false};
std::atomic<std::int64_t> g_replay_tick{-1}; // index of the next replayed tick, -1 = off
DWORD g_packet = 1;

// HOST test switch (environment TU3_TRACE_NO_PAD=1): every pad reads as unplugged, so an unattended headless check of the
// mod cannot be driven by a controller somebody is using for something else.
bool g_no_pad = false;

// HOST test switch (environment TU3_TRACE_AUTO=FILE, with TU3_TRACE_NO_PAD=1): an unattended run that plays a pad script in
// the real game with nobody at the controller. User 0 then reads as a connected pad that only this file drives. FILE lines:
//   press TICK BUTTONS_HEX TICKS   a button held from session tick TICK for TICKS ticks (the menus)
//   line PATH                      the pad script to play once the skater stands still on the board
//   still TICKS                    ... for this many ticks in a row (state 100, no speed; default 150)
//   ymin Y / ymax Y                ... with the deck's height inside this range (tells the world from the front end)
//   after TICKS                    end the process this many ticks after the line ended (default 240)
//   poke ADDR_HEX VALUE_HEX        a 32-bit guest word kept at this value (written on every pad poll and tick)
//   pokeptr PTR_HEX OFFSET_HEX VALUE_HEX   the same at [PTR] + OFFSET (skipped while the pointer is not readable)
struct AutoPress {
    std::uint64_t tick = 0, count = 0;
    std::uint16_t buttons = 0;
};
struct AutoPoke {
    std::uint32_t address = 0, offset = 0, value = 0;
    bool pointer = false;
};
struct AutoRun {
    bool on = false;
    std::vector<AutoPress> presses;
    std::vector<AutoPoke> pokes;
    std::filesystem::path line;
    std::uint64_t still = 150, after = 240, still_count = 0, ended_at = 0;
    float ymin = -1.0e9f, ymax = 1.0e9f;
    int stage = 0; // 0 waiting for the standstill, 1 the line plays, 2 the line ended
};
AutoRun g_auto;
std::atomic<std::uint64_t> g_session_tick{0};
void auto_pokes() {
    __try {
        for (const auto& k : g_auto.pokes) {
            std::uint32_t a = k.address;
            if (k.pointer) {
                if (!guest_ok(a)) continue;
                a = be32(a) + k.offset;
            }
            if (!guest_ok(a)) continue;
            const std::uint32_t v = _byteswap_ulong(k.value);
            std::memcpy(host(a), &v, 4);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

DWORD WINAPI hooked_xinput_get_state(DWORD user, XINPUT_STATE* state) {
    if (g_no_pad) {
        if (state) *state = XINPUT_STATE{};
        if (user != 0) return ERROR_DEVICE_NOT_CONNECTED;
        std::lock_guard lock(g_pad_mutex);
        Pad p{};
        if (g_auto.on) {
            if (!g_auto.pokes.empty()) auto_pokes();
            const auto t = g_replay_tick.load();
            if (t >= 0 && t < static_cast<std::int64_t>(g_replay.size())) p = g_replay[static_cast<std::size_t>(t)];
            else {
                const auto now = g_session_tick.load();
                for (const auto& a : g_auto.presses)
                    if (now >= a.tick && now < a.tick + a.count) p.buttons = a.buttons;
            }
            if (state) {
                state->Gamepad.wButtons = p.buttons;
                state->Gamepad.bLeftTrigger = p.lt;
                state->Gamepad.bRightTrigger = p.rt;
                state->Gamepad.sThumbLX = p.lx;
                state->Gamepad.sThumbLY = p.ly;
                state->Gamepad.sThumbRX = p.rx;
                state->Gamepad.sThumbRY = p.ry;
                if (!(g_last_pad == p)) ++g_packet;
                state->dwPacketNumber = g_packet;
            }
        }
        g_last_pad = p;
        ++g_pad_reads;
        return g_auto.on ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
    }
    DWORD r = g_xinput_original ? g_xinput_original(user, state) : ERROR_DEVICE_NOT_CONNECTED;
    if (user != 0 || !state) return r;
    std::lock_guard lock(g_pad_mutex);
    const auto t = g_replay_tick.load();
    if (t >= 0 && t < static_cast<std::int64_t>(g_replay.size())) {
        const Pad& p = g_replay[static_cast<std::size_t>(t)];
        Pad old{state->Gamepad.wButtons, state->Gamepad.bLeftTrigger, state->Gamepad.bRightTrigger, state->Gamepad.sThumbLX,
                state->Gamepad.sThumbLY, state->Gamepad.sThumbRX, state->Gamepad.sThumbRY};
        state->Gamepad.wButtons = p.buttons;
        state->Gamepad.bLeftTrigger = p.lt;
        state->Gamepad.bRightTrigger = p.rt;
        state->Gamepad.sThumbLX = p.lx;
        state->Gamepad.sThumbLY = p.ly;
        state->Gamepad.sThumbRX = p.rx;
        state->Gamepad.sThumbRY = p.ry;
        if (!(old == p) || r != ERROR_SUCCESS) state->dwPacketNumber = ++g_packet;
        r = ERROR_SUCCESS;
    }
    if (r == ERROR_SUCCESS)
        g_last_pad = Pad{state->Gamepad.wButtons, state->Gamepad.bLeftTrigger, state->Gamepad.bRightTrigger, state->Gamepad.sThumbLX,
                         state->Gamepad.sThumbLY, state->Gamepad.sThumbRX, state->Gamepad.sThumbRY};
    else g_last_pad = Pad{};
    ++g_pad_reads;
    return r;
}

// The proxy's XInputGetState keeps the real function in a function-local static and ends in `jmp rax`:
//   +0x33  48 8B 05 disp32   mov rax,[rip+disp32]   (the slot)
//   +0x3A  48 85 C0 74 12    test rax,rax / je
// Swapping that slot reroutes every caller of the proxy export without patching code.
bool install_xinput_hook() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const auto proxy_path = std::filesystem::path(exe).parent_path() / L"XInput1_4.dll";
    HMODULE proxy = GetModuleHandleW(proxy_path.c_str());
    if (!proxy) proxy = LoadLibraryW(proxy_path.c_str());
    if (!proxy) { log("xinput: proxy not loaded"); return false; }
    auto* fn = reinterpret_cast<std::uint8_t*>(GetProcAddress(proxy, "XInputGetState"));
    if (!fn) { log("xinput: no XInputGetState export"); return false; }
    static const std::uint8_t expect[] = {0x48, 0x8B, 0x05};
    static const std::uint8_t expect2[] = {0x48, 0x85, 0xC0, 0x74, 0x12};
    if (std::memcmp(fn + 0x33, expect, 3) != 0 || std::memcmp(fn + 0x3A, expect2, 5) != 0) {
        log("xinput: unexpected proxy code, replay disabled");
        return false;
    }
    std::int32_t disp;
    std::memcpy(&disp, fn + 0x36, 4);
    auto** slot = reinterpret_cast<XInputGetStateFn*>(fn + 0x3A + disp);
    XINPUT_STATE dummy{};
    reinterpret_cast<XInputGetStateFn>(fn)(0, &dummy); // runs the static's initialisation if nobody has yet
    if (!*slot) { log("xinput: slot empty after init"); return false; }
    g_xinput_original = *slot;
    *slot = &hooked_xinput_get_state;
    log("xinput: hooked the proxy slot");
    return true;
}

// HOST test switch (TU3_TRACE_NO_PAD with TU3_TRACE_AUTO): the runtime asks XInputGetCapabilities whether a pad is there and,
// while none is, reads XInputGetState only about once a second (2026-11-23: 9 reads per 10 s with no controller switched on,
// so the auto run's presses and line were sampled every ~60 ticks). User 0 answers as a connected gamepad, the others as
// unplugged. rexruntime.dll loads XInput at run time (GetProcAddress on the proxy), so the proxy export's function-local slot
// is swapped, as for XInputGetState. Without TU3_TRACE_NO_PAD nothing changes.
using XInputGetCapabilitiesFn = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
DWORD WINAPI hooked_xinput_get_capabilities(DWORD user, DWORD, XINPUT_CAPABILITIES* caps) {
    if (user != 0 || !g_auto.on) return ERROR_DEVICE_NOT_CONNECTED;
    if (caps) {
        *caps = XINPUT_CAPABILITIES{};
        caps->Type = XINPUT_DEVTYPE_GAMEPAD;
        caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        caps->Gamepad.wButtons = 0xF3FF;
        caps->Gamepad.bLeftTrigger = caps->Gamepad.bRightTrigger = 0xFF;
        caps->Gamepad.sThumbLX = caps->Gamepad.sThumbLY = caps->Gamepad.sThumbRX = caps->Gamepad.sThumbRY = static_cast<SHORT>(0xFFC0);
        caps->Vibration.wLeftMotorSpeed = caps->Vibration.wRightMotorSpeed = 0xFF;
    }
    return ERROR_SUCCESS;
}
// The keystroke and battery queries answer for the same connected pad (no keystrokes queued, a wired pad).
DWORD WINAPI hooked_xinput_get_keystroke(DWORD user, DWORD, XINPUT_KEYSTROKE* key) {
    if (key) *key = XINPUT_KEYSTROKE{};
    return (user == 0 || user == XUSER_INDEX_ANY) && g_auto.on ? ERROR_EMPTY : ERROR_DEVICE_NOT_CONNECTED;
}
DWORD WINAPI hooked_xinput_get_battery(DWORD user, BYTE, XINPUT_BATTERY_INFORMATION* info) {
    if (info) *info = XINPUT_BATTERY_INFORMATION{BATTERY_TYPE_WIRED, BATTERY_LEVEL_FULL};
    return user == 0 && g_auto.on ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}
// Swap the function-local static slot of a proxy export (`mov rax,[rip+disp32]` / `test rax,rax` in its first 0x80
// bytes); `init` runs the export once so the static is filled.
template <class Fn, class Init>
bool swap_proxy_slot(HMODULE proxy, const char* name, Fn replacement, Init init) {
    auto* fn = reinterpret_cast<std::uint8_t*>(GetProcAddress(proxy, name));
    if (!fn) { log(std::string("xinput: no export ") + name); return false; }
    for (int at = 0; at < 0x80; ++at) {
        if (fn[at] != 0x48 || fn[at + 1] != 0x8B || fn[at + 2] != 0x05 || fn[at + 7] != 0x48 || fn[at + 8] != 0x85 || fn[at + 9] != 0xC0) continue;
        std::int32_t disp;
        std::memcpy(&disp, fn + at + 3, 4);
        auto** slot = reinterpret_cast<Fn*>(fn + at + 7 + disp);
        init(reinterpret_cast<Fn>(fn));
        if (!*slot) { log(std::string("xinput: slot of ") + name + " empty after init"); return false; }
        *slot = replacement;
        return true;
    }
    log(std::string("xinput: unexpected proxy code in ") + name);
    return false;
}
bool install_capabilities_hook() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    HMODULE proxy = GetModuleHandleW((std::filesystem::path(exe).parent_path() / L"XInput1_4.dll").c_str());
    if (!proxy) { log("xinput caps: proxy not loaded"); return false; }
    using KeystrokeFn = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_KEYSTROKE*);
    using BatteryFn = DWORD(WINAPI*)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);
    const bool caps = swap_proxy_slot<XInputGetCapabilitiesFn>(proxy, "XInputGetCapabilities", &hooked_xinput_get_capabilities,
                                                               [](XInputGetCapabilitiesFn f) { XINPUT_CAPABILITIES d{}; f(0, 0, &d); });
    const bool keys = swap_proxy_slot<KeystrokeFn>(proxy, "XInputGetKeystroke", &hooked_xinput_get_keystroke,
                                                   [](KeystrokeFn f) { XINPUT_KEYSTROKE d{}; f(0, 0, &d); });
    const bool battery = swap_proxy_slot<BatteryFn>(proxy, "XInputGetBatteryInformation", &hooked_xinput_get_battery,
                                                    [](BatteryFn f) { XINPUT_BATTERY_INFORMATION d{}; f(0, 0, &d); });
    log(std::string("xinput caps: user 0 answers as a connected pad (TU3_TRACE_NO_PAD): capabilities ") + (caps ? "on" : "FAILED") +
        ", keystroke " + (keys ? "on" : "FAILED") + ", battery " + (battery ? "on" : "FAILED"));
    return caps;
}

bool load_replay(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) { log("replay: cannot read " + path.string()); return false; }
    std::vector<Pad> pads;
    std::optional<std::uint64_t> end;
    std::string line;
    while (std::getline(in, line)) {
        if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream row(line);
        std::uint64_t tick;
        std::string cmd;
        if (!(row >> tick >> cmd)) continue;
        if (cmd == "end") { end = tick; continue; }
        if (cmd != "pad") { log("replay: only 'pad' and 'end' lines are supported, skipped: " + line); continue; }
        std::string buttons;
        long lt, rt, lx, ly, rx, ry;
        std::uint64_t count = 1;
        if (!(row >> buttons >> lt >> rt >> lx >> ly >> rx >> ry)) { log("replay: bad line " + line); continue; }
        row >> count;
        if (tick + count > 1000000) continue;
        if (pads.size() < tick + count) pads.resize(static_cast<std::size_t>(tick + count));
        const Pad p{static_cast<std::uint16_t>(std::stoul(buttons, nullptr, 16)), static_cast<std::uint8_t>(lt), static_cast<std::uint8_t>(rt),
                    static_cast<std::int16_t>(lx), static_cast<std::int16_t>(ly), static_cast<std::int16_t>(rx), static_cast<std::int16_t>(ry)};
        for (std::uint64_t k = 0; k < count; ++k) pads[static_cast<std::size_t>(tick + k)] = p;
    }
    if (end) pads.resize(static_cast<std::size_t>(*end));
    std::lock_guard lock(g_pad_mutex);
    g_replay = std::move(pads);
    log("replay: " + std::to_string(g_replay.size()) + " ticks from " + path.string());
    return !g_replay.empty();
}

std::string pad_floats_column(); // the pad sampler's last 24 floats for user 0 (defined with the hook below)

// Physical state vtable -> id: each vtable's slot +28 (GetId) is `li r3,N; blr` (all 26 read from the TU3 image). The
// `phys` chain points at the current state object's vtable (Player+1796 -> +0); Processed+2500 is only set on the tick a
// state is entered.
std::uint32_t state_id(std::uint32_t vtable) {
    static const std::pair<std::uint32_t, std::uint32_t> kIds[] = {
        {0x82327244u, 100}, {0x823285B4u, 101}, {0x82327330u, 102}, {0x823271A8u, 103}, {0x82327398u, 104}, {0x82328650u, 105},
        {0x823271DCu, 200}, {0x82327210u, 201}, {0x82327174u, 202}, {0x82327278u, 300}, {0x82328380u, 400}, {0x823283D0u, 401},
        {0x82328420u, 402}, {0x82328470u, 403}, {0x823284C0u, 404}, {0x82328330u, 405}, {0x82327140u, 500}, {0x8232710Cu, 501},
        {0x82327364u, 502}, {0x82327468u, 503}, {0x823273CCu, 600}, {0x82327400u, 601}, {0x82327434u, 602}, {0x823285E8u, 700},
        {0x8232861Cu, 701}, {0x823272FCu, 702}};
    for (const auto& [vt, id] : kIds) if (vt == vtable) return id;
    return 0;
}

// ---- recording ----
// One captured block: the last content written (the base of the next difference) and where it was.
struct BlockState {
    std::vector<std::uint8_t> prev;
    std::uint32_t addr = 0;
    bool have = false, missing_noted = false;
    std::uint64_t key_tick = 0;
};
struct Recorder {
    std::ofstream trace, script, blocks, calls;
    std::uint64_t count = 0, start_ms = 0, block_bytes = 0, call_seq = 0;
    std::string base;
    std::vector<BlockState> block_state;
    bool skater_noted = false, blocks_capped = false;
} g_rec;
std::mutex g_rec_mutex;
std::atomic<int> g_marker{0};
std::atomic<bool> g_new_pair{false};
std::filesystem::path g_save_path;  // the save's SKATER.P, found once at startup
std::vector<char> g_blocks_buffer(1u << 20);

// .blocks.bin: "TU3BLK01", u32 header length, header text, then records. Every multi-byte field of a record header is
// little-endian (host); a payload is guest memory as it is (big-endian values).
//   type 1 = block: flags bit 0 = full copy (payload = the block), bit 1 = missing (chain not resolvable / not readable, no
//            payload), neither = difference against the block's previous record: repeated { u16 skip, u16 count, count
//            bytes } - skip unchanged bytes, then `count` new bytes. A block that did not change writes no record.
//   type 2 = phase marker (no payload): phase N of tick T was captured; addr = the Player.
#pragma pack(push, 1)
struct BlockRecord {
    std::uint8_t type, block, phase, flags;
    std::uint32_t tick, addr, len;
};
#pragma pack(pop)
constexpr std::uint8_t kRecordBlock = 1, kRecordPhase = 2;
constexpr std::uint8_t kFlagFull = 1, kFlagMissing = 2;

void write_record(std::uint8_t type, std::size_t block, int phase, std::uint8_t flags, std::uint64_t tick, std::uint32_t addr, const std::uint8_t* payload,
                  std::size_t len) {
    const BlockRecord r{type, static_cast<std::uint8_t>(block), static_cast<std::uint8_t>(phase), flags, static_cast<std::uint32_t>(tick), addr,
                        static_cast<std::uint32_t>(len)};
    g_rec.blocks.write(reinterpret_cast<const char*>(&r), sizeof r);
    if (len) g_rec.blocks.write(reinterpret_cast<const char*>(payload), static_cast<std::streamsize>(len));
    g_rec.block_bytes += sizeof r + len;
}

// Differences of `cur` against `prev` as { u16 skip, u16 count, bytes }; runs closer than 8 unchanged bytes are joined.
void encode_delta(const std::uint8_t* cur, const std::uint8_t* prev, std::size_t n, std::vector<std::uint8_t>& out) {
    out.clear();
    const auto put16 = [&out](std::size_t v) { out.push_back(static_cast<std::uint8_t>(v & 0xFF)); out.push_back(static_cast<std::uint8_t>(v >> 8)); };
    std::size_t i = 0, last = 0;  // last = the end of the previous run
    while (i < n) {
        while (i < n && cur[i] == prev[i]) ++i;
        if (i >= n) break;
        const std::size_t start = i;
        std::size_t end = i + 1, equal = 0;
        for (std::size_t j = i + 1; j < n; ++j) {
            if (cur[j] == prev[j]) { if (++equal >= 8) break; }
            else { equal = 0; end = j + 1; }
        }
        std::size_t skip = start - last, pos = start;
        while (skip > 0xFFFF) { put16(0xFFFF); put16(0); skip -= 0xFFFF; }
        while (pos < end) {
            const std::size_t count = std::min<std::size_t>(end - pos, 0xFFFF);
            put16(skip); put16(count);
            out.insert(out.end(), cur + pos, cur + pos + count);
            skip = 0;
            pos += count;
        }
        last = end;
        i = end;
    }
}

std::vector<std::uint8_t> g_block_scratch, g_block_delta;

// Called with g_rec_mutex held, inside the hook's fault guard.
void capture_blocks(std::uint32_t self, int phase, std::uint64_t tick) {
    if (!g_rec.blocks.is_open()) return;
    if (g_rec.block_bytes >> 20 >= g_cfg.blocks_max_mb) {
        if (!g_rec.blocks_capped) {
            g_rec.blocks_capped = true;
            g_rec.script << "# tick " << tick << ": the blocks file reached blocks_max_mb, block capture stopped (F6 starts a new set)\n";
            log("blocks file reached " + std::to_string(g_cfg.blocks_max_mb) + " MB: block capture stopped for this recording");
        }
        return;
    }
    write_record(kRecordPhase, 0, phase, 0, tick, self, nullptr, 0);
    for (std::size_t i = 0; i < g_cfg.blocks.size(); ++i) {
        const BlockCfg& b = g_cfg.blocks[i];
        if (!((b.phases >> phase) & 1u)) continue;
        BlockState& st = g_rec.block_state[i];
        const auto a = resolve(b.chain, self);
        if (!a || !guest_ok(*a, b.size)) {
            if (st.have || !st.missing_noted) write_record(kRecordBlock, i, phase, kFlagMissing, tick, a ? *a : 0u, nullptr, 0);
            st.have = false;
            st.missing_noted = true;
            continue;
        }
        st.missing_noted = false;
        const std::uint8_t* src = host(*a);
        if (!st.have || st.addr != *a || tick - st.key_tick >= g_cfg.keyframe_ticks) {
            st.prev.assign(src, src + b.size);
            st.have = true;
            st.addr = *a;
            st.key_tick = tick;
            write_record(kRecordBlock, i, phase, kFlagFull, tick, *a, st.prev.data(), b.size);
            continue;
        }
        g_block_scratch.assign(src, src + b.size);  // one consistent copy: other game threads may still write the object
        encode_delta(g_block_scratch.data(), st.prev.data(), b.size, g_block_delta);
        if (g_block_delta.empty()) continue;
        write_record(kRecordBlock, i, phase, 0, tick, *a, g_block_delta.data(), g_block_delta.size());
        st.prev.swap(g_block_scratch);
    }
}

// Who is skating, as a comment in the script and the log: the player table entry the game applied (*83067068, entry 0) and
// Create-A-Skater record slot 0 (8309A800). A recording is only comparable with a port run that uses the same skater.
void note_skater() {
    std::string s = "skater:";
    char b[160];
    if (guest_ok(0x83067068u)) {
        const std::uint32_t t = be32(0x83067068u);
        if (guest_ok(t, 168)) {
            std::snprintf(b, sizeof b, " player table stance %u style %u posture %u gestures %u %u %u %u |", *host(t + 120), be32(t + 124), be32(t + 144), be32(t + 128),
                          be32(t + 132), be32(t + 136), be32(t + 140));
            s += b;
        }
    }
    if (guest_ok(0x8309A800u + 0x2000u, 0x40)) {
        const std::uint32_t r = 0x8309A800u + 0x2000u;
        std::snprintf(b, sizeof b, " record slot 0 truck %.3g wheel %.3g stance %u style %u posture %u gestures %u %u %u %u", bef(r + 4), bef(r + 8), be32(r + 0x10),
                      be32(r + 0x14), be32(r + 0x18), be32(r + 0x1C), be32(r + 0x20), be32(r + 0x24), be32(r + 0x28));
        s += b;
    }
    g_rec.script << "# " << s << " (style 0 Normal, 1 Loose, 2 Gonzo, 3 Aggressive; posture 0 none, 1 stiff, 2 slouch, 3 buff)\n";
    log(s);
}

std::filesystem::path find_save();

void open_pair() {
    if (g_rec.script.is_open()) g_rec.script << g_rec.count << " end\n";
    g_rec.trace.close();
    g_rec.script.close();
    g_rec.blocks.close();
    g_rec.calls.close();
    std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));
    std::filesystem::create_directories(g_dir / "recordings");
    g_rec.base = (g_dir / "recordings" / (std::string("tu3-") + stamp)).string();
    g_rec.trace.open(g_rec.base + ".trace.tsv");
    g_rec.script.open(g_rec.base + ".script.txt");
    g_rec.count = 0;
    g_rec.start_ms = GetTickCount64();
    g_rec.script << "# Skate 3 TU3 (ReXGlue recomp) pad recording " << stamp
                 << ": the pad the game last read before each tick hook call. Replay in the port with --script-input (different world / start).\n";
    g_rec.trace << "tick\tbuttons\tlt\trt\tlx\tly\trx\try\tphys\tphase\ttrick_active\tstate\ttree\taction\ttrick\tx\ty\tz\tvx\tvy\tvz\tspeed\tpitch_deg\troll_deg\tyaw_deg"
                   "\tthis\tpad_reads\treplay_tick\tms";
    for (const auto& w : g_cfg.watches) g_rec.trace << '\t' << w.name;
    if (g_cfg.pad_hook) g_rec.trace << "\tpad_polls\tpad_floats";
    g_rec.trace << '\n';
    g_rec.block_state.assign(g_cfg.blocks.size(), BlockState{});
    g_rec.block_bytes = 0;
    g_rec.call_seq = 0;
    g_rec.skater_noted = false;
    g_rec.blocks_capped = false;
    if (g_cfg.blocks_enabled && !g_cfg.blocks.empty()) {
        g_rec.blocks.rdbuf()->pubsetbuf(g_blocks_buffer.data(), static_cast<std::streamsize>(g_blocks_buffer.size()));
        g_rec.blocks.open(g_rec.base + ".blocks.bin", std::ios::binary);
        std::string h = "tu3_trace blocks v1\n";
        char line[64];
        for (std::size_t i = 0; i < g_cfg.blocks.size(); ++i) {
            const BlockCfg& b = g_cfg.blocks[i];
            std::snprintf(line, sizeof line, "block %zu %s %X %08X ", i, b.name.c_str(), b.size, b.phases);
            h += line + b.chain_text + '\n';
        }
        h += "phase 0 tick\n";
        for (const auto& p : g_cfg.phase_hooks) h += "phase " + std::to_string(p.phase) + ' ' + hex32(p.guest) + '\n';
        const auto n = static_cast<std::uint32_t>(h.size());
        g_rec.blocks.write("TU3BLK01", 8);
        g_rec.blocks.write(reinterpret_cast<const char*>(&n), 4);
        g_rec.blocks.write(h.data(), n);
    }
    if (!g_cfg.calls.empty()) {
        g_rec.calls.open(g_rec.base + ".calls.tsv");
        g_rec.calls << "tick\tseq\tafter_phase\tname\tr3\tr4\tr5\tr6\tcaller\tresult\tmine\n";
    }
    if (g_cfg.copy_save && g_save_path.empty()) g_save_path = find_save();  // a first run creates the save after startup
    if (g_cfg.copy_save && !g_save_path.empty()) {
        std::error_code ec;
        std::filesystem::copy_file(g_save_path, g_rec.base + ".SKATER.P", std::filesystem::copy_options::overwrite_existing, ec);
        g_rec.script << "# save copied from " << g_save_path.string() << (ec ? " FAILED: " + ec.message() : std::string()) << '\n';
    }
    log("recording " + g_rec.base);
}

std::string watch_value(const Watch& w, std::uint32_t self) {
    const auto a = resolve(w.chain, self);
    if (!a) return "-";
    const std::uint32_t n = w.type == "u8" ? 1u : w.type == "u16" ? 2u : 4u;
    if (!guest_ok(*a, n)) return "-";
    char b[32];
    if (w.type == "f32") std::snprintf(b, sizeof b, "%.6g", bef(*a));
    else if (w.type == "s32") std::snprintf(b, sizeof b, "%d", static_cast<std::int32_t>(be32(*a)));
    else if (w.type == "u16") std::snprintf(b, sizeof b, "%u", be16(*a));
    else if (w.type == "u8") std::snprintf(b, sizeof b, "%u", *host(*a));
    else if (w.type == "hex") std::snprintf(b, sizeof b, "%08X", be32(*a));
    else std::snprintf(b, sizeof b, "%u", be32(*a));
    return b;
}

// The local Player and its Processed block, for the call probes' `mine` column, and the last phase captured.
std::atomic<std::uint32_t> g_local_player{0}, g_local_processed{0};
std::atomic<int> g_last_phase{-1};

// A phase hook returned for the local Player: capture the blocks as phase N of the tick whose row comes at the tick hook.
void on_phase(std::uint32_t self, int phase) {
    std::lock_guard lock(g_rec_mutex);
    if (!g_rec.trace.is_open()) open_pair();
    g_local_player.store(self, std::memory_order_relaxed);
    if (guest_ok(self + 0x70Cu)) g_local_processed.store(be32(self + 0x70Cu), std::memory_order_relaxed);
    capture_blocks(self, phase, g_rec.count);
    g_last_phase.store(phase, std::memory_order_relaxed);
}

void on_tick(std::uint32_t self) {
    std::lock_guard lock(g_rec_mutex);
    if (!g_rec.trace.is_open()) open_pair();
    g_local_player.store(self, std::memory_order_relaxed);
    if (guest_ok(self + 0x70Cu)) g_local_processed.store(be32(self + 0x70Cu), std::memory_order_relaxed);
    if (!g_rec.skater_noted) { g_rec.skater_noted = true; note_skater(); }
    Pad pad;
    std::uint64_t reads;
    std::int64_t replay_tick;
    {
        std::lock_guard pl(g_pad_mutex);
        pad = g_last_pad;
        reads = g_pad_reads;
        replay_tick = g_replay_tick.load();
        // The replay advances per tick: the next pad read serves the next scripted tick.
        if (g_replay_armed.exchange(false)) { g_replay_tick = 0; replay_tick = -1; g_rec.script << "# tick " << g_rec.count << ": replay starts\n"; }
        else if (replay_tick >= 0) {
            if (replay_tick + 1 >= static_cast<std::int64_t>(g_replay.size())) { g_replay_tick = -1; g_rec.script << "# tick " << g_rec.count << ": replay ended\n"; }
            else g_replay_tick = replay_tick + 1;
        }
    }
    if (g_marker.exchange(0)) g_rec.script << "# tick " << g_rec.count << ": marker (F7)\n";
    const auto t = g_rec.count++;
    if (pad.buttons || pad.lt || pad.rt || pad.lx || pad.ly || pad.rx || pad.ry)
        g_rec.script << t << " pad " << std::hex << pad.buttons << std::dec << ' ' << int(pad.lt) << ' ' << int(pad.rt) << ' ' << pad.lx << ' ' << pad.ly
                     << ' ' << pad.rx << ' ' << pad.ry << '\n';
    std::string phys = "-";
    if (const auto a = resolve(g_cfg.phys, self); a && guest_ok(*a)) phys = std::to_string(state_id(be32(*a)));
    char deck[256] = "-\t-\t-\t-\t-\t-\t-\t-\t-\t-";
    bool deck_known = false;
    float deck_y = 0.f, deck_speed = 0.f;
    if (const auto b = resolve(g_cfg.deck, self); b && guest_ok(*b, 112)) {
        const float x = bef(*b + 16), y = bef(*b + 20), z = bef(*b + 24), vx = bef(*b + 32), vy = bef(*b + 36), vz = bef(*b + 40);
        deck_known = true;
        deck_y = y;
        deck_speed = std::sqrt(vx * vx + vy * vy + vz * vz);
        const auto clamp1 = [](float v) { return v < -1.f ? -1.f : v > 1.f ? 1.f : v; };
        const float pitch = std::asin(clamp1(bef(*b + 100))) * 57.29578f, roll = std::asin(clamp1(bef(*b + 68))) * 57.29578f;
        const float yaw = std::atan2(bef(*b + 96), bef(*b + 104)) * 57.29578f;
        std::snprintf(deck, sizeof deck, "%g\t%g\t%g\t%g\t%g\t%g\t%g\t%g\t%g\t%g", x, y, z, vx, vy, vz, std::hypot(vx, vz), pitch, roll, yaw);
    }
    g_rec.trace << t << '\t' << std::hex << pad.buttons << std::dec << '\t' << int(pad.lt) << '\t' << int(pad.rt) << '\t' << pad.lx << '\t' << pad.ly << '\t'
                << pad.rx << '\t' << pad.ry << '\t' << phys << "\t-\t-\t-\t-\t-\t-\t" << deck << '\t' << hex32(self) << '\t' << reads << '\t' << replay_tick
                << '\t' << (GetTickCount64() - g_rec.start_ms);
    for (const auto& w : g_cfg.watches) g_rec.trace << '\t' << watch_value(w, self);
    if (g_cfg.pad_hook) g_rec.trace << '\t' << pad_floats_column();
    g_rec.trace << '\n';
    capture_blocks(self, 0, t);
    g_last_phase.store(0, std::memory_order_relaxed);
    if (g_auto.on) { // HOST test switch TU3_TRACE_AUTO
        g_session_tick.store(t + 1, std::memory_order_relaxed);
        if (g_auto.stage == 0) {
            const bool standing = deck_known && phys == "100" && deck_speed < 0.01f && deck_y >= g_auto.ymin && deck_y <= g_auto.ymax;
            g_auto.still_count = standing ? g_auto.still_count + 1 : 0;
            if (g_auto.still_count >= g_auto.still && load_replay(g_auto.line)) {
                note_skater();
                g_replay_armed = true;
                g_auto.stage = 1;
                log("auto: the line starts on tick " + std::to_string(t + 1));
            }
        } else if (g_auto.stage == 1) {
            if (g_replay_tick.load() < 0 && !g_replay_armed.load()) {
                g_auto.stage = 2;
                g_auto.ended_at = t;
                log("auto: the line ended on tick " + std::to_string(t));
            }
        } else if (t >= g_auto.ended_at + g_auto.after) {
            g_rec.trace.flush();
            g_rec.script.flush();
            if (g_rec.blocks.is_open()) g_rec.blocks.flush();
            if (g_rec.calls.is_open()) g_rec.calls.flush();
            log("auto: done, ending the process");
            TerminateProcess(GetCurrentProcess(), 0);
        }
    }
    if (t % 60 == 0) {
        g_rec.trace.flush();
        g_rec.script.flush();
        if (g_rec.blocks.is_open()) g_rec.blocks.flush();
        if (g_rec.calls.is_open()) g_rec.calls.flush();
    }
    if (g_new_pair.exchange(false)) open_pair();  // F6: the next tick starts a new set of files
}

// A call probe fired (any thread, any object): one line, if a recording is open.
void on_call(std::size_t index, std::uint32_t r3, std::uint32_t r4, std::uint32_t r5, std::uint32_t r6, std::uint32_t caller, std::uint32_t result) {
    std::lock_guard lock(g_rec_mutex);
    if (!g_rec.calls.is_open()) return;
    const std::uint32_t player = g_local_player.load(std::memory_order_relaxed), processed = g_local_processed.load(std::memory_order_relaxed);
    // PhysState objects keep their Processed pointer at +0x10.
    const bool mine = r3 == player || (processed && guest_ok(r3 + 0x10u) && be32(r3 + 0x10u) == processed);
    g_rec.calls << g_rec.count << '\t' << g_rec.call_seq++ << '\t' << g_last_phase.load(std::memory_order_relaxed) << '\t' << g_cfg.calls[index].name << '\t'
                << hex32(r3) << '\t' << hex32(r4) << '\t' << hex32(r5) << '\t' << hex32(r6) << '\t' << hex32(caller) << '\t' << hex32(result) << '\t'
                << (mine ? 1 : 0) << '\n';
}

// ---- tick hooks: one thunk per slot, swapped into the function table ----
constexpr int kMaxHooks = 40;
enum class HookKind { none, tick, phase, call };
struct HookSlot {
    PPCFunc original = nullptr;
    HookKind kind = HookKind::none;
    int arg = 0;  // phase: its number; call: index into g_cfg.calls
    std::uint32_t guest = 0;
};
HookSlot g_hooks[kMaxHooks];
std::atomic<std::uint64_t> g_hook_calls[kMaxHooks]{};

// The recording runs on the game's thread: a fault in it (a bad read) must not take the game down. Built with /EHa so the
// unwinding releases on_tick's locks; after 3 faults recording stops.
// Distinct objects seen by the tick hook (vtable-matched), with their filter value, for the log.
std::mutex g_seen_mutex;
std::vector<std::pair<std::uint32_t, std::uint32_t>> g_seen;
std::uint64_t g_filtered_out = 0;

// After the original call: is this the local Player, and record it (phase 0 = the tick hook: the row; else a phase hook).
void process_tick(std::uint32_t self, int phase) {
    if (g_cfg.tick_hook_filter_vtable && (!guest_ok(self) || be32(self) != g_cfg.tick_hook_filter_vtable)) return;
    std::uint32_t fv = 0xFFFFFFFFu;
    if (g_cfg.filter.valid) if (const auto a = resolve(g_cfg.filter, self); a && guest_ok(*a)) fv = be32(*a);
    if (phase != 0) {
        if (g_cfg.filter.valid && fv != g_cfg.filter_value) return;
        on_phase(self, phase);
        return;
    }
    {
        std::lock_guard lock(g_seen_mutex);
        bool known = false;
        for (auto& s : g_seen) if (s.first == self) { s.second = fv; known = true; }
        if (!known && g_seen.size() < 64) g_seen.emplace_back(self, fv);
        if (g_cfg.filter.valid && fv != g_cfg.filter_value) { ++g_filtered_out; return; }
    }
    on_tick(self);
}

std::atomic<int> g_tick_faults{0};
void note_tick_fault() {
    if (++g_tick_faults >= 3) log("recording stopped after 3 faults");
    else log("fault while recording a tick (ignored)");
}
void guarded_tick(std::uint32_t self, int phase) {
    if (g_tick_faults.load() >= 3) return;
    __try {
        process_tick(self, phase);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        note_tick_fault();
    }
}
void guarded_call(std::size_t index, std::uint32_t r3, std::uint32_t r4, std::uint32_t r5, std::uint32_t r6, std::uint32_t caller, std::uint32_t result) {
    if (g_tick_faults.load() >= 3) return;
    __try {
        on_call(index, r3, r4, r5, r6, caller, result);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        note_tick_fault();
    }
}

// The mod's own cost on the game thread (QueryPerformanceCounter ticks), reported every 10 s.
std::atomic<std::uint64_t> g_cost_total{0}, g_cost_max{0}, g_cost_calls{0};

// PPCContext: r3 +0, r4 +0x20, r5 +0x28, r6 +0x30, LR +0x100 (see the README); 8-byte slots.
template <int I>
void hook_thunk(void* ctx, std::uint8_t* base) {
    auto* c = static_cast<std::uint64_t*>(ctx);
    const HookSlot& h = g_hooks[I];
    const auto r3 = static_cast<std::uint32_t>(c[0]);
    if (h.kind == HookKind::call) {
        const auto r4 = static_cast<std::uint32_t>(c[4]), r5 = static_cast<std::uint32_t>(c[5]), r6 = static_cast<std::uint32_t>(c[6]);
        const auto caller = static_cast<std::uint32_t>(c[32]);
        h.original(ctx, base);
        ++g_hook_calls[I];
        guarded_call(static_cast<std::size_t>(h.arg), r3, r4, r5, r6, caller, static_cast<std::uint32_t>(c[0]));
        return;
    }
    h.original(ctx, base);
    ++g_hook_calls[I];
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    guarded_tick(r3, h.kind == HookKind::tick ? 0 : h.arg);
    QueryPerformanceCounter(&t1);
    const auto cost = static_cast<std::uint64_t>(t1.QuadPart - t0.QuadPart);
    g_cost_total += cost;
    ++g_cost_calls;
    for (auto m = g_cost_max.load(); cost > m && !g_cost_max.compare_exchange_weak(m, cost);) {}
}

// ---- pad sampler hook (cXenonPadDevice::SampleButtons): the 24 floats the game made of user 0's pad ----
// PPCContext layout, read from skate3.exe's code for 82D33168 / 82D33178 (host 0x143767960..): `lis r11` -> [rcx+58h],
// `mflr r12` -> [rcx+60h] <- [rcx+100h] (LR), `lis r5` -> [rdi+28h], `lis r4` -> [rdi+20h], r1 read from [rdi+10h], r3 at +0.
// (A runtime probe that called `mr r3,r4` with every slot filled, r1 and LR included, crashed the game: never do that.)
constexpr std::size_t g_r4_offset = 0x20;
PPCFunc g_pad_original = nullptr;
std::mutex g_floats_mutex;
float g_pad_floats[24]{};
std::atomic<std::uint64_t> g_pad_polls{0};
void copy_pad_floats(std::uint32_t device, std::uint32_t out) {
    if (!guest_ok(device + 8) || be32(device + 8) != 0 || !guest_ok(out, 96)) return;
    std::lock_guard lock(g_floats_mutex);
    for (int i = 0; i < 24; ++i) g_pad_floats[i] = bef(out + 4u * static_cast<std::uint32_t>(i));
    ++g_pad_polls;
}
void pad_thunk(void* ctx, std::uint8_t* base) {
    auto* c = static_cast<std::uint8_t*>(ctx);
    const auto device = static_cast<std::uint32_t>(*reinterpret_cast<std::uint64_t*>(c));
    const auto out = static_cast<std::uint32_t>(*reinterpret_cast<std::uint64_t*>(c + g_r4_offset));
    g_pad_original(ctx, base);
    if (g_tick_faults.load() >= 3) return;
    __try {
        copy_pad_floats(device, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        note_tick_fault();
    }
}
std::string pad_floats_column() {
    std::lock_guard lock(g_floats_mutex);
    std::string s = std::to_string(g_pad_polls.load()) + '\t';
    char b[24];
    for (int i = 0; i < 24; ++i) { std::snprintf(b, sizeof b, i ? ",%.4g" : "%.4g", g_pad_floats[i]); s += b; }
    return s;
}
template <int... I>
constexpr std::array<PPCFunc, sizeof...(I)> make_thunks(std::integer_sequence<int, I...>) { return {&hook_thunk<I>...}; }
constexpr auto kThunks = make_thunks(std::make_integer_sequence<int, kMaxHooks>{});

bool self_test() {
    // The table entry of a known `li r3,202; blr` must be a host function inside skate3.exe that writes 202 to PPCContext+0.
    PPCFunc f = *table_slot(kGetIdGrindTrick);
    HMODULE exe = GetModuleHandleW(nullptr);
    const auto lo = reinterpret_cast<std::uintptr_t>(exe);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const std::uint8_t*>(exe) + reinterpret_cast<const IMAGE_DOS_HEADER*>(exe)->e_lfanew);
    const auto hi = lo + nt->OptionalHeader.SizeOfImage;
    const auto fa = reinterpret_cast<std::uintptr_t>(f);
    if (!f || fa < lo || fa >= hi) { log("self test: table entry for 82D33160 not in skate3.exe"); return false; }
    alignas(16) static std::uint8_t ctx[0x1000];
    std::memset(ctx, 0, sizeof ctx);
    f(ctx, g_base);
    const auto r3 = *reinterpret_cast<std::uint64_t*>(ctx);
    if (r3 != 202) { log("self test: GetId wrote " + std::to_string(r3) + " to PPCContext+0, expected 202"); return false; }
    log("self test passed (function table + PPCContext.r3)");
    return true;
}

// Startup diagnostics: where the table points for the hook targets and the input path, and the guest code there.
void log_function(std::uint32_t guest, const char* what) {
    const PPCFunc f = *table_slot(guest);
    std::string s = std::string(what) + " " + hex32(guest) + ": guest " + (guest_ok(guest) ? hex32(be32(guest)) : std::string("?")) + ", host ";
    char b[32];
    std::snprintf(b, sizeof b, "%p", reinterpret_cast<void*>(f));
    s += b;
    if (f) {
        HMODULE m = nullptr;
        wchar_t name[MAX_PATH] = L"?";
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(f), &m))
            GetModuleFileNameW(m, name, MAX_PATH);
        s += " (" + std::filesystem::path(name).filename().string() + "+" + hex32(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(f) - reinterpret_cast<std::uintptr_t>(m))) + ") bytes";
        const auto* p = reinterpret_cast<const std::uint8_t*>(f);
        for (int i = 0; i < 48; ++i) { std::snprintf(b, sizeof b, " %02X", p[i]); s += b; }
    }
    log(s);
}

PPCFunc g_context_original = nullptr;
void context_thunk(void* ctx, std::uint8_t* base) {
    g_gm.store(static_cast<std::uint32_t>(*static_cast<std::uint64_t*>(ctx)), std::memory_order_relaxed); // PPCContext.r3
    g_context_original(ctx, base);
}
bool install_context_hook() {
    if (!g_cfg.context_hook) return false;
    PPCFunc* slot = table_slot(g_cfg.context_hook);
    if (!*slot) { log("context hook " + hex32(g_cfg.context_hook) + ": no function"); return false; }
    g_context_original = *slot;
    *slot = &context_thunk;
    log("context hook " + hex32(g_cfg.context_hook) + " installed (chain start \"gm\")");
    return true;
}

bool install_pad_hook() {
    if (!g_cfg.pad_hook) return false;
    PPCFunc* slot = table_slot(g_cfg.pad_hook);
    if (!*slot) { log("pad hook " + hex32(g_cfg.pad_hook) + ": no function"); return false; }
    g_pad_original = *slot;
    *slot = &pad_thunk;
    log("pad hook " + hex32(g_cfg.pad_hook) + " installed");
    return true;
}

int g_hook_count = 0;
bool install_hook(std::uint32_t guest, HookKind kind, int arg, const std::string& what) {
    if (g_hook_count >= kMaxHooks) { log(what + ' ' + hex32(guest) + ": no free hook slot"); return false; }
    if (guest < kCodeBase || guest >= kCodeBase + kCodeSize || (guest & 3)) { log(what + " out of range: " + hex32(guest)); return false; }
    PPCFunc* slot = table_slot(guest);
    if (!*slot) { log(what + ' ' + hex32(guest) + ": no function at this address"); return false; }
    HookSlot& h = g_hooks[g_hook_count];
    h.original = *slot;
    h.kind = kind;
    h.arg = arg;
    h.guest = guest;
    *slot = kThunks[static_cast<std::size_t>(g_hook_count)];
    log(what + ' ' + hex32(guest) + " installed (slot " + std::to_string(g_hook_count) + ")");
    ++g_hook_count;
    return true;
}
bool install_tick_hooks() {
    int n = 0;
    // Phase hooks and call probes first, so the tick hook is only live once everything it relies on is.
    for (const auto& p : g_cfg.phase_hooks) install_hook(p.guest, HookKind::phase, p.phase, "phase " + std::to_string(p.phase) + " hook");
    for (std::size_t i = 0; i < g_cfg.calls.size(); ++i) install_hook(g_cfg.calls[i].guest, HookKind::call, static_cast<int>(i), "call probe " + g_cfg.calls[i].name);
    for (const auto guest : g_cfg.tick_hooks) n += install_hook(guest, HookKind::tick, 0, "tick hook") ? 1 : 0;
    return n > 0;
}

// The save's SKATER.P under the recomp's user data folder (%APPDATA%\skate3\<profile>\<title>\...\ALIAS_SKATER\SKATER.P), the
// newest one; TU3_TRACE_USER_DATA names another user data root (a run started with --user_data_root).
std::filesystem::path find_save() {
    std::filesystem::path root;
    if (const char* e = std::getenv("TU3_TRACE_USER_DATA"); e && *e) root = e;
    else if (const char* a = std::getenv("APPDATA"); a && *a) root = std::filesystem::path(a) / "skate3";
    std::error_code ec;
    if (root.empty() || !std::filesystem::is_directory(root, ec)) return {};
    std::filesystem::path best;
    std::filesystem::file_time_type best_time{};
    for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name == "cache" || name == "dlc" || it.depth() > 6) it.disable_recursion_pending();
            continue;
        }
        if (_stricmp(name.c_str(), "SKATER.P") != 0) continue;
        const auto t = it->last_write_time(ec);
        if (best.empty() || t > best_time) { best = it->path(); best_time = t; }
    }
    return best;
}

bool focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

DWORD WINAPI worker(void*) {
    // Wait for the runtime and the populated function table.
    HMODULE rex = nullptr;
    for (int i = 0; i < 6000 && !(rex = GetModuleHandleW(L"rexruntime.dll")); ++i) Sleep(10);
    if (!rex) { log("rexruntime.dll not loaded"); return 0; }
    using InstanceFn = void* (*)();
    using MembaseFn = std::uint8_t* (*)(const void*);
    auto instance = reinterpret_cast<InstanceFn>(GetProcAddress(rex, "?instance@Runtime@rex@@SAPEAV12@XZ"));
    auto membase = reinterpret_cast<MembaseFn>(GetProcAddress(rex, "?virtual_membase@Runtime@rex@@QEBAPEAEXZ"));
    if (!instance || !membase) { log("rexruntime exports not found"); return 0; }
    for (int i = 0; i < 60000; ++i) {
        if (void* rt = instance()) {
            if (std::uint8_t* b = membase(rt)) {
                g_base = b;
                if (guest_committed(kImageEnd + (kGetIdGrindTrick - kCodeBase) * 2u, 8) && *table_slot(kGetIdGrindTrick)) break;
            }
        }
        Sleep(10);
    }
    if (!guest_committed(kImageEnd + (kGetIdGrindTrick - kCodeBase) * 2u, 8) || !*table_slot(kGetIdGrindTrick)) {
        log("guest memory / function table not ready");
        return 0;
    }
    forget_unreadable_granules(); // nothing cached before the runtime finished mapping counts
    char b[64];
    std::snprintf(b, sizeof b, "membase %p", static_cast<void*>(g_base));
    log(b);
    if (!self_test()) return 0;
    log_function(0x82DB6CB0u, "Player slot 16 Post 5-Jobs");
    log_function(0x8296D3D0u, "cXenonPadDevice::SampleButtons");
    log_function(0x82EE22C0u, "XInputGetState wrapper");
    log_function(0x82F9CB14u, "XamInputGetState import thunk");
    if (const char* e = std::getenv("TU3_TRACE_AUTO"); e && *e) {
        std::ifstream in{std::filesystem::path(e)};
        std::string line;
        while (std::getline(in, line)) {
            if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
            std::istringstream row(line);
            std::string key;
            if (!(row >> key)) continue;
            if (key == "press") {
                AutoPress a;
                std::string buttons;
                if (row >> a.tick >> buttons >> a.count) { a.buttons = static_cast<std::uint16_t>(std::stoul(buttons, nullptr, 16)); g_auto.presses.push_back(a); }
            } else if (key == "line") {
                std::string rest;
                std::getline(row, rest);
                const auto b = rest.find_first_not_of(" \t");
                if (b != std::string::npos) g_auto.line = std::filesystem::path(rest.substr(b));
            } else if (key == "poke" || key == "pokeptr") {
                AutoPoke k;
                std::string a, o, v;
                k.pointer = key == "pokeptr";
                if (row >> a && (!k.pointer || row >> o) && row >> v) {
                    k.address = static_cast<std::uint32_t>(std::stoul(a, nullptr, 16));
                    if (k.pointer) k.offset = static_cast<std::uint32_t>(std::stoul(o, nullptr, 16));
                    k.value = static_cast<std::uint32_t>(std::stoul(v, nullptr, 16));
                    g_auto.pokes.push_back(k);
                }
            } else if (key == "still") row >> g_auto.still;
            else if (key == "after") row >> g_auto.after;
            else if (key == "ymin") row >> g_auto.ymin;
            else if (key == "ymax") row >> g_auto.ymax;
        }
        g_auto.on = !g_auto.line.empty();
        log("TEST SWITCH TU3_TRACE_AUTO: " + std::to_string(g_auto.presses.size()) + " presses, line " + g_auto.line.string() +
            (g_auto.on ? "" : " (no line: off)"));
    }
    if (const char* e = std::getenv("TU3_TRACE_NO_PAD"); e && *e == '1') {
        g_no_pad = true;
        log("TEST SWITCH TU3_TRACE_NO_PAD: every pad reads as unplugged");
    }
    g_save_path = find_save();
    log(g_save_path.empty() ? std::string("save: no SKATER.P found") : "save: " + g_save_path.string());
    install_xinput_hook();
    if (g_no_pad) install_capabilities_hook();
    install_pad_hook();
    install_context_hook();
    if (!install_tick_hooks()) log("no tick hook installed: nothing will be recorded");
    bool f6 = false, f7 = false, f8 = false;
    std::uint64_t last_report = GetTickCount64();
    for (;;) {
        Sleep(5);
        const bool k6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0, k7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0, k8 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (focused()) {
            if (k6 && !f6) { g_new_pair = true; log("F6: new recording pair"); }
            if (k7 && !f7) { g_marker = 1; log("F7: marker"); }
            if (k8 && !f8 && !g_cfg.replay_script.empty() && load_replay(g_cfg.replay_script)) { g_replay_armed = true; log("F8: replay armed"); }
        }
        f6 = k6; f7 = k7; f8 = k8;
        if (GetTickCount64() - last_report > 10000) {
            last_report = GetTickCount64();
            forget_unreadable_granules();
            std::string s = "hook calls:";
            for (int i = 0; i < kMaxHooks; ++i) {
                const HookSlot& h = g_hooks[i];
                if (!h.original) continue;
                s += h.kind == HookKind::tick ? " tick=" : h.kind == HookKind::phase ? " p" + std::to_string(h.arg) + "=" : " " + g_cfg.calls[static_cast<std::size_t>(h.arg)].name + "=";
                s += std::to_string(g_hook_calls[i].load());
            }
            s += " | xinput reads " + std::to_string(g_pad_reads) + " | sampler polls (user 0) " + std::to_string(g_pad_polls.load());
            s += " | rows " + std::to_string(g_rec.count) + ", filtered out " + std::to_string(g_filtered_out);
            s += " | blocks file " + std::to_string(g_rec.block_bytes / 1024) + " KB";
            {
                LARGE_INTEGER f;
                QueryPerformanceFrequency(&f);
                const auto calls = g_cost_calls.exchange(0), total = g_cost_total.exchange(0), max = g_cost_max.exchange(0);
                char cost[96];
                std::snprintf(cost, sizeof cost, " | mod cost per hook call: avg %.1f us, max %.1f us (%llu calls)", calls ? 1e6 * total / calls / f.QuadPart : 0.0,
                              1e6 * max / f.QuadPart, static_cast<unsigned long long>(calls));
                s += cost;
            }
            s += " | players:";
            {
                std::lock_guard lock(g_seen_mutex);
                for (const auto& [obj, fv] : g_seen) s += ' ' + hex32(obj) + "=" + std::to_string(static_cast<std::int32_t>(fv));
            }
            log(s);
        }
    }
}

#ifdef TU3_TRACE_SELFTEST
// ---- offline self test of the recorder (no game): tu3_trace_selftest.exe OUT_DIR ----
// A fake guest address space holds a Player and the objects its chains reach. A few thousand ticks change them in known
// ways (state object swaps, a missing object, a block larger than 64 KB rewritten at once, quiet ticks, an F6 split) and
// expected.tsv gets a hash of every block at every captured phase; `tu3_blocks.py verify` rebuilds the blocks from the
// .blocks.bin files and compares.
void put32(std::uint32_t a, std::uint32_t v) { *reinterpret_cast<std::uint32_t*>(host(a)) = _byteswap_ulong(v); }
void putf(std::uint32_t a, float f) { std::uint32_t u; std::memcpy(&u, &f, 4); put32(a, u); }
std::uint32_t fnv(const std::uint8_t* p, std::size_t n) {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
    return h;
}
int selftest(const std::filesystem::path& out, const char* max_mb) {
    g_dir = out;
    std::filesystem::create_directories(g_dir);
    g_log.open(g_dir / "tu3_trace.log", std::ios::app);
    g_base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x100002000ull, MEM_RESERVE, PAGE_NOACCESS));
    if (!g_base) return 3;
    const auto commit = [](std::uint32_t a, std::uint32_t n) { return VirtualAlloc(host(a), n, MEM_COMMIT, PAGE_READWRITE) != nullptr; };
    if (!commit(0x40400000u, 0x100000u) || !commit(0x83060000u, 0x50000u)) return 3;
    {
        std::ofstream ini(g_dir / "tu3_trace.ini");
        ini << "tick_hook=82DB6CB0\ntick_vtable=82328688\nfilter=this +8 * +6E8 0\ndeck=this +758 * +C * +18 * +8 * +28C *\nphys=this +704 * +0\n"
               "watch=com_y f32 this +70C * +254\n"
               "blocks=1\nkeyframe_ticks=97\ncopy_save=0\nblocks_max_mb=" << (max_mb ? max_mb : "4000") << "\nphase_hook=82DB4048 1\nphase_hook=82DB6120 5\nphase_hook=82DB6CF0 7\n"
               "block=player 800 all this\nblock=processed C00 all this +70C *\nblock=state 200 all this +704 *\nblock=wipeout 100 5,7,0 this +704 * +C *\n"
               "block=skeleton 4100 all this +75C *\nblock=selector 2800 all this +704 * +18 *\nblock=boardbody 2100 all this +758 * +C *\n"
               "block=deck 100 all this +758 * +C * +18 * +8 * +28C *\nblock=big 20000 all 40480000\nblock=actor 800 end this +8 *\n"
               "block=playertable A8 end 83067068 *\nblock=cacrecord 80 end 8309A800 +2000\nblock=nowhere 40 all this +7F0 *\n";
    }
    load_config();
    const std::uint32_t P = 0x40410020u, A = 0x40420000u, S1 = 0x40430000u, S2 = 0x40431000u, PR = 0x40440000u, SB = 0x40450000u, BB = 0x40451000u,
                        PC = 0x40454000u, PA = 0x40455000u, SK = 0x40460000u, T = 0x40470000u;
    put32(P, 0x82328688u); put32(P + 8, A); put32(P + 0x704, S1); put32(P + 0x70C, PR); put32(P + 0x758, SB); put32(P + 0x75C, SK);
    put32(A + 0x6E8, 0);
    for (const std::uint32_t s : {S1, S2}) { put32(s + 0xC, 0x40432000u); put32(s + 0x10, PR); put32(s + 0x18, 0x40434000u); }
    put32(S1, 0x82327210u); put32(S2, 0x823271DCu);
    put32(SB + 0xC, BB); put32(BB + 0x18, PC); put32(PC + 8, PA);
    for (std::uint32_t i = 0; i < 7; ++i) put32(PA + 96 * i + 76, 0x40456000u + 0x100u * i);
    put32(0x83067068u, T); put32(T + 124, 0); put32(T + 144, 2); put32(T + 128, 18); put32(T + 132, 7); put32(T + 136, 12); put32(T + 140, 10);
    putf(0x8309A800u + 0x2004u, 0.3f); putf(0x8309A800u + 0x2008u, 0.3f); put32(0x8309A800u + 0x2018u, 2);
    // Data areas the test may scribble on (no pointer the chains use lies inside).
    const std::pair<std::uint32_t, std::uint32_t> areas[] = {{PR + 0x100, 0xB00}, {SK + 0x100, 0x3F00}, {0x40434000u, 0x2800}, {BB + 0x100, 0x1F00},
                                                            {0x40456600u + 0x10, 0xF0}, {S1 + 0x20, 0x1E0}, {S2 + 0x20, 0x1E0}, {0x40480000u, 0x20000},
                                                            {0x40432000u, 0x100}, {A + 0x800, 0x100}};
    std::ofstream expected(g_dir / "expected.tsv");
    std::uint32_t seed = 12345u;
    const auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    const int phases[] = {1, 5, 7, 0};
    std::uint64_t captures = 0;
    for (int tick = 0; tick < 1500; ++tick) {
        put32(P + 0x704, tick >= 300 && tick < 306 ? 0u : (tick / 50) % 2 ? S2 : S1);  // state swaps; six ticks with no state object
        if (tick == 700) {
            g_new_pair = true;  // F6: the row of tick 700 is the last of the first file set
            Sleep(1100);        // the next file set needs another name (names carry seconds)
        }
        for (const int phase : phases) {
            if (!(tick >= 900 && tick < 950)) {  // fifty quiet ticks
                const int writes = tick == 500 && phase == 5 ? 0 : 1 + static_cast<int>(rnd() % 60);
                for (int w = 0; w < writes; ++w) {
                    const auto& [base, size] = areas[rnd() % std::size(areas)];
                    const std::uint32_t at = base + rnd() % size;
                    if (rnd() % 3 == 0) *host(at) = static_cast<std::uint8_t>(rnd());
                    else if (at + 4 <= base + size) putf(at & ~3u, static_cast<float>(rnd() % 100000) * 0.001f);
                }
                if (tick == 500 && phase == 5)
                    for (std::uint32_t i = 0; i < 0x20000u; ++i) *host(0x40480000u + i) = static_cast<std::uint8_t>(i * 7u + 3u);  // one 128 KB rewrite
            }
            putf(PR + 0x254, static_cast<float>(tick) + 0.1f * static_cast<float>(phase));
            if (!g_rec.trace.is_open()) { std::lock_guard lock(g_rec_mutex); open_pair(); }
            const std::string file = std::filesystem::path(g_rec.base).filename().string();
            const std::uint64_t row = g_rec.count;
            for (const BlockCfg& b : g_cfg.blocks) {
                if (!((b.phases >> phase) & 1u)) continue;
                const auto a = resolve(b.chain, P);
                expected << file << '\t' << row << '\t' << phase << '\t' << b.name << '\t';
                if (!a || !guest_ok(*a, b.size)) expected << "-\tmissing\n";
                else expected << hex32(*a) << '\t' << hex32(fnv(host(*a), b.size)) << '\n';
                ++captures;
            }
            guarded_tick(P, phase);
        }
    }
    {
        std::lock_guard lock(g_rec_mutex);
        g_rec.script << g_rec.count << " end\n";
        g_rec.trace.close(); g_rec.script.close(); g_rec.blocks.close();
    }
    expected.close();
    std::printf("selftest: %llu block captures, faults %d, last blocks file %llu KB\n", static_cast<unsigned long long>(captures), g_tick_faults.load(),
                static_cast<unsigned long long>(g_rec.block_bytes / 1024));
    return g_tick_faults.load() ? 1 : 0;
}
#endif

} // namespace

#ifdef TU3_TRACE_SELFTEST
int main(int argc, char** argv) {
    if (argc < 2) { std::puts("usage: tu3_trace_selftest OUT_DIR [BLOCKS_MAX_MB]"); return 2; }
    return selftest(argv[1], argc > 2 ? argv[2] : nullptr);
}
#else
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(module, path, MAX_PATH);
        g_dir = std::filesystem::path(path).parent_path();
        g_log.open(g_dir / "tu3_trace.log", std::ios::app);
        log("========== tu3_trace loaded");
        load_config();
        if (HANDLE h = CreateThread(nullptr, 0, &worker, nullptr, 0, nullptr)) CloseHandle(h);
    } else if (reason == DLL_PROCESS_DETACH) {
        std::lock_guard lock(g_rec_mutex);
        if (g_rec.script.is_open()) g_rec.script << g_rec.count << " end\n";
    }
    return TRUE;
}
#endif
