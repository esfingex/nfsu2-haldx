// SPDX-License-Identifier: MIT
#include <initializer_list>
#include <set>
#include <condition_variable>
#include <dlfcn.h>
#include "guest_runtime.h"
#include "render_resolution.h"
#include "resolution_persistence.h"
#include "guest_memory.h"
#include "guest_heap.h"
#include "guest_bridge_arena.h"
#include "runtime_log.h"
#include "haldx/diag.h"
#include <haldx/port/sdl_audio.h>
#include "frame_pacer.h"
#include "graphics_cache.h"
#include "thunk_code_guard.h"
#include "performance_tuner.h"
#include "guest_profile.h"
#include "registry_override.h"
#include "mods.h"
#include "music_telemetry.h"
#include "perf_window.h"
#include "nfs_widescreen.h"
#include "audio_watchdog.h"
#include "audio_mixer.h"
#include <haldx/runtime/game_profile.h>
#ifdef NFS_D3D9_BACKEND
#include <haldx/player/d3d9_bridge.h>
#endif
#include <array>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include <fstream>
#include <iterator>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <chrono>
#include <ctime>
#include <thread>
#include <atomic>
#include <unistd.h>
#include <pthread.h>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <cerrno>
#include <deque>
#include <strings.h>
#include "platform_headers.h"
#include "guest_runtime_platform.inc"

// Local diagnostics/telemetry is opt-in (config `telemetry = 1` or
// NFSU2_TELEMETRY=1). Off by default: no work/action.log, no perf rows, no
// crash-summary files. It never sends anything off the machine.
inline bool runtimeTelemetryRequested(){
    static const bool enabled=[]{
        const char* value=std::getenv("NFSU2_TELEMETRY");
        if(!value||!*value)return false;
        std::string text(value);
        std::transform(text.begin(),text.end(),text.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        return !(text=="0"||text=="false"||text=="off"||text=="no"||text=="quiet");
    }();
    return enabled;
}
inline bool& runtimeTelemetryActive(){
    static bool active=false;
    return active;
}
std::atomic<uint64_t> thunkTelemetryNs{0}, thunkTelemetryCalls{0};
// Process-wide diagnostics (haldx/diag.h): when enabled, work/action.log keeps
// the historical timestamp-first action.log rows (now
// "<epoch_ms> [LEVEL] category: message"), and a fatal signal leaves
// crash-<pid>.txt under work/crash before re-raising. Register the guest
// reservation so faults translate to guest addresses.
inline void initRuntimeDiagnostics(){
    if(!runtimeTelemetryRequested())return;
    std::error_code error;
    const bool hasWork=std::filesystem::is_directory("work",error);
    const std::string prefix=hasWork?"work/":"";
    const std::string logPath=prefix+"action.log";
    const std::string crashDir=prefix+"crash";
    haldx_diag_config config{};
    config.struct_size=static_cast<uint32_t>(sizeof(config));
    config.log_path=logPath.c_str();
    config.crash_dir=crashDir.c_str();
    config.ring_events=128;
    config.flags=HALDX_DIAG_FLAG_INSTALL_SIGNALS;
    if(haldx_diag_init(&config)!=HALDX_OK){
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Diagnostics initialization failed; action.log and crash summaries disabled");
        return;
    }
    runtimeTelemetryActive()=true;
}
// Lightweight performance telemetry appended to work/action.log (same sink as
// the input diagnostics) only when telemetry is enabled. Keeps a short
// FPS/frame-time window so an opt-in QA run leaves measurable numbers without
// attaching a profiler.
inline void runtimeTelemetryLog(const char* format,...){
    if(!runtimeTelemetryActive())return;
    char buffer[512];va_list args;va_start(args,format);
    std::vsnprintf(buffer,sizeof(buffer),format,args);va_end(args);
    haldx_diag_emit(HALDX_LOG_INFO,"telemetry",buffer);
}

extern "C" uint32_t g_cur_func;
// Lightweight sampling profiler for the guest thread. It records g_cur_func
// every ~1 ms in a ring so a long load frame can report its hottest lifted
// functions without instrumentation overhead on the hot path.
struct GuestProfileSample {
    uint64_t ts_ns = 0;
    uint32_t func = 0;
};
constexpr size_t kGuestProfileSamples = 1u << 16;
std::array<GuestProfileSample, kGuestProfileSamples> g_guest_profile_ring{};
std::mutex g_guest_profile_mutex;
uint64_t g_guest_profile_total = 0;
std::mutex g_guest_profile_state_mutex;
std::thread g_guest_profile_thread;
std::atomic<bool> g_guest_profile_stop{false};

uint64_t guestProfileNowNs(){
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

inline bool guestProfilerRequested(){
    if(const char* env=std::getenv("NFSU2_PROFILE_GUEST");env&&*env){
        std::string value(env);
        std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
        if(value=="0"||value=="false"||value=="off"||value=="no")return false;
        if(value=="1"||value=="true"||value=="on"||value=="yes")return true;
    }
    return runtimeTelemetryRequested();
}

inline uint64_t guestProfilerIntervalNs(){
    if(const char* env=std::getenv("NFSU2_PROFILE_INTERVAL_US");env&&*env){
        const long long us=std::atoll(env);
        if(us>=100&&us<=100000)return uint64_t(us)*1000ull;
    }
    return 1000ull*1000ull;
}

inline void startGuestProfiler(){
    if(!guestProfilerRequested())return;
    std::lock_guard<std::mutex> lock(g_guest_profile_state_mutex);
    if(g_guest_profile_thread.joinable())return;
    g_guest_profile_stop.store(false,std::memory_order_relaxed);
    const uint64_t intervalNs=guestProfilerIntervalNs();
    g_guest_profile_thread=std::thread([intervalNs]{
        const auto interval=std::chrono::nanoseconds(intervalNs);
        while(!g_guest_profile_stop.load(std::memory_order_relaxed)){
            std::this_thread::sleep_for(interval);
            if(g_guest_profile_stop.load(std::memory_order_relaxed))break;
            uint32_t func=__atomic_load_n(&g_cur_func,__ATOMIC_RELAXED);
            if(!func)continue;
            const uint64_t now=guestProfileNowNs();
            std::lock_guard<std::mutex> lock(g_guest_profile_mutex);
            g_guest_profile_ring[g_guest_profile_total%kGuestProfileSamples]={now,func};
            ++g_guest_profile_total;
        }
    });
}

inline void stopGuestProfiler(){
    std::lock_guard<std::mutex> lock(g_guest_profile_state_mutex);
    g_guest_profile_stop.store(true,std::memory_order_relaxed);
    if(g_guest_profile_thread.joinable())g_guest_profile_thread.join();
}

struct GuestProfileReport {
    const char* scope="spike";
    double spanMs=0.0,avgMs=0.0,fps=0.0,maxMs=0.0;
    uint32_t slow16=0,slow33=0,flow=0,gm=0,rt=0;
    const char* music="music=game trk=- flc=0 st=- fb=0 muted=0";
};

void logGuestProfile(uint64_t startNs,uint64_t endNs,const GuestProfileReport& report){
    if(!runtimeTelemetryActive()||!startNs||!endNs||endNs<startNs)return;
    std::map<uint32_t,uint64_t> counts;
    uint64_t total=0;
    {
        std::lock_guard<std::mutex> lock(g_guest_profile_mutex);
        total=g_guest_profile_total;
        const uint64_t available=total<kGuestProfileSamples?total:kGuestProfileSamples;
        for(uint64_t i=total-available;i<total;++i){
            const GuestProfileSample& sample=g_guest_profile_ring[i%kGuestProfileSamples];
            if(sample.ts_ns<startNs||sample.ts_ns>endNs||!sample.func)continue;
            ++counts[sample.func];
        }
    }
    if(counts.empty())return;
    std::vector<std::pair<uint64_t,uint32_t>> ranked;
    ranked.reserve(counts.size());
    for(const auto& item:counts)ranked.push_back({item.second,item.first});
    std::sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){
        if(a.first!=b.first)return a.first>b.first;
        return a.second<b.second;
    });
    uint64_t sampled=0;
    for(const auto& item:ranked)sampled+=item.first;
    auto get=[&](size_t i)->uint64_t{return i<ranked.size()?ranked[i].first:0;};
    auto func=[&](size_t i)->uint32_t{return i<ranked.size()?ranked[i].second:0;};
    runtimeTelemetryLog("guest_prof ms=%.0f samples=%llu top=%08x:%llu,%08x:%llu,%08x:%llu,%08x:%llu,%08x:%llu scope=%s avg_ms=%.2f fps=%.1f max_ms=%.1f slow16=%u slow33=%u flow=%u gm=%u rt=%u %s",
        report.spanMs,(unsigned long long)sampled,
        func(0),(unsigned long long)get(0),func(1),(unsigned long long)get(1),
        func(2),(unsigned long long)get(2),func(3),(unsigned long long)get(3),
        func(4),(unsigned long long)get(4),report.scope,report.avgMs,report.fps,report.maxMs,
        report.slow16,report.slow33,report.flow,report.gm,report.rt,report.music);
}

extern "C" {
#include "recomp_types.h"
#include "pe_format.h"
#include "nfs_runtime.h"

uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
#ifndef RECOMP_X87_WINDOW
double g_st[8];
#endif
int g_fp_top;
uint16_t g_fpu_cw = 0x027f;
uint16_t g_seg_cs, g_seg_ds, g_seg_es, g_seg_fs, g_seg_gs, g_seg_ss;
uint64_t g_mm[8];
V128 g_xmm[8];
uint32_t g_mxcsr = 0x1f80;
uint32_t g_fs_base, g_gs_base, g_cur_func;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE];
uint32_t g_icall_trace_idx, g_icall_count;
}

void notifyHaltToHost(const char* message);

// Fast-start phase published by the input HLE (see guest_input.inc). External
// linkage on purpose: sdl3_host.cpp polls both to fire the recipe keys.
// inputMapPhase: 0 = none, 1 = short map, 2 = frontend menu map, 3 = driving.
// inputMapEpoch: counts every real SetActionMap install (one per screen).
std::atomic<unsigned> inputMapPhase{0};
std::atomic<unsigned> inputMapEpoch{0};
// Guest overlay (pause/map/messages) state shared with the host loop.
// kind: 0 none, 1 pause, 2 world map, 3 SMS mailbox.
std::atomic<int> guestOverlayKind{0};
std::atomic<bool> guestOverlayFreezeRequest{false};
// True while the pause overlay is owned by the game's native coordinator
// (0x5F4230) rather than the legacy manual screen/FNGObject bridge.
std::atomic<bool> guestOverlayNativePause{false};
// True while the live pause overlay has a native submenu/dialog above the
// main pause screen; Escape then goes back through the native menu (return to
// the parent menu) instead of closing the whole pause from the host.
std::atomic<bool> guestOverlaySubmenu{false};
// Published by the guest thread (guest_input.inc) so the host only intercepts
// Enter for Engage at an actual free-roam marker, and only opens the
// free-roam pause/map/SMS hotkeys while the world is in career free roam and
// no cutscene/movie is playing. During an entry NIS or a dyno-shop menu the
// key must reach the guest so the game's own skip/back handling runs.
std::atomic<bool> g_guestEngageEnterReady{false};
std::atomic<bool> g_guestFreeRoamHotkeysAllowed{false};
// Screen-activation request from the host key-control channel ("s<i>" lines):
// the guest thread consumes it on the next buffered delivery and writes the
// screen's mode at 0x874F7C + i*0x370 (the sub_004ACE00 field). -1 = none.
std::atomic<int> screenActivateRequest{-1};
// Hot-testing command queue: the host key-control FIFO
// pushes raw lines ("call <fn> [a1] [a2] [cleanup]", "w <addr> <val>"); the
// guest thread drains and executes them on the next buffered delivery, so
// callGuest/write32 run on the thread that owns the machine. Results log to
// work/action.log ("hotcall"/"hotwrite").
std::mutex hotCmdMutex;
std::deque<std::string> hotCmdQueue;
void hotPushCommand(const std::string& line){
    std::lock_guard<std::mutex> lock(hotCmdMutex);
    hotCmdQueue.push_back(line);
}

namespace {
std::atomic<uint32_t> displayWidth{1280},displayHeight{720};
std::atomic<uint32_t> renderWidth{0},renderHeight{0};
std::atomic<unsigned> frameLimit{0};
std::string hex(uint32_t va) {
    std::ostringstream out; out << "0x" << std::hex << std::setw(8) << std::setfill('0') << va;
    return out.str();
}
struct GuestStop : std::runtime_error { using std::runtime_error::runtime_error; };
struct State {
    uint32_t eax{}, ecx{}, edx{}, esp{}, ebx{}, esi{}, edi{}, ebp{}, fs{}, gs{}, cur{};
    uint32_t flags[4]{}, mxcsr{0x1f80};
    uint16_t segments[6]{}, cw{0x027f};
    double st[8]{}; int top{};
    uint64_t mm[8]{}; V128 xmm[8]{};
    void save() {
        eax=g_eax; ecx=g_ecx; edx=g_edx; esp=g_esp; ebx=g_ebx; esi=g_esi; edi=g_edi; ebp=g_ebp;
        fs=g_fs_base; gs=g_gs_base; cur=g_cur_func; mxcsr=g_mxcsr;
        flags[0]=g_flag_k; flags[1]=g_flag_a; flags[2]=g_flag_b; flags[3]=g_flag_cf;
        segments[0]=g_seg_cs; segments[1]=g_seg_ds; segments[2]=g_seg_es;
        segments[3]=g_seg_fs; segments[4]=g_seg_gs; segments[5]=g_seg_ss;
        std::memcpy(st,g_st,sizeof st); top=g_fp_top; cw=g_fpu_cw;
        std::memcpy(mm,g_mm,sizeof mm); std::memcpy(xmm,g_xmm,sizeof xmm);
    }
    void load() const {
        g_eax=eax; g_ecx=ecx; g_edx=edx; g_esp=esp; g_ebx=ebx; g_esi=esi; g_edi=edi; g_ebp=ebp;
        g_fs_base=fs; g_gs_base=gs; g_cur_func=cur; g_mxcsr=mxcsr;
        g_flag_k=flags[0]; g_flag_a=flags[1]; g_flag_b=flags[2]; g_flag_cf=flags[3];
        g_seg_cs=segments[0]; g_seg_ds=segments[1]; g_seg_es=segments[2];
        g_seg_fs=segments[3]; g_seg_gs=segments[4]; g_seg_ss=segments[5];
        std::memcpy(g_st,st,sizeof st); g_fp_top=top; g_fpu_cw=cw;
        std::memcpy(g_mm,mm,sizeof mm); std::memcpy(g_xmm,xmm,sizeof xmm);
    }
};
struct Import { std::string name; recomp_func_t function{}; uint64_t calls{}; };
std::unique_ptr<GuestMemory> memory;
std::unique_ptr<GuestHeaps> heaps;
#ifdef NFS_D3D9_BACKEND
std::unique_ptr<GuestBridgeArena> d3dBridgeArena;
#endif
// The guest machine lock: FIFO by ticket and recursive per thread, with the
// std::recursive_mutex interface the scheduler code already uses.
//
// std::recursive_mutex is not fair. The game thread releases the machine
// around imports and every 500 us, then asks for it again at once and usually
// wins; the guest audio mixer thread waited behind it, filled its DirectSound
// ring too late, and the mixer replayed stale data ("the sound loops"). The
// same starvation made the Windows build stutter until native32 got a ticket
// lock. Here every unlock hands the machine to the longest waiter.
class MachineMutex {
    std::mutex m_;
    std::condition_variable cv_;
    uint64_t next_=0,serving_=0;
    std::thread::id owner_{};
    unsigned depth_=0;
public:
    void lock(){
        const auto me=std::this_thread::get_id();
        std::unique_lock<std::mutex> l(m_);
        if(owner_==me){++depth_;return;}
        const uint64_t ticket=next_++;
        cv_.wait(l,[&]{return serving_==ticket;});
        owner_=me;depth_=1;acquired=std::chrono::steady_clock::now();
    }
    // When the current owner got the machine; only the owner reads it.
    std::chrono::steady_clock::time_point acquired{};
    bool try_lock(){
        const auto me=std::this_thread::get_id();
        std::lock_guard<std::mutex> l(m_);
        if(owner_==me){++depth_;return true;}
        if(next_!=serving_)return false;
        ++next_;owner_=me;depth_=1;acquired=std::chrono::steady_clock::now();return true;
    }
    bool hasWaiters(){
        std::lock_guard<std::mutex> lock(m_);
        return next_>serving_+1; // the current owner already holds one ticket
    }
    void unlock(){
        {
            std::lock_guard<std::mutex> l(m_);
            if(--depth_)return;
            owner_={};++serving_;
            if(next_==serving_)return;          // nobody waiting
        }
        cv_.notify_all();
    }
};
MachineMutex machine;
thread_local std::unique_lock<MachineMutex>* machineLease=nullptr;
thread_local uint32_t guestThreadId=1;
std::vector<Import> imports;
std::map<std::string,uint32_t> modules;
thread_local uint32_t lastError=0;
uint32_t imageBase{}, imageSize{}, entry{};
uint32_t resourceRva{},resourceSize{};
// Set and read under the machine lock with no yield in between (lookup -> call):
// plain globals, not thread_local, which cost a TLS descriptor call per COM call.
uint32_t lastImport{};
std::string hostGameRoot;
std::string guestLanguage="English UK";
bool guestWidescreen=true;
int guestScreenMode=0;  /* 0=widescreen, 1=4:3 original, 2=4:3 stretched (default: 4:3) */
bool guestHudSafeArea=false;
std::atomic<bool> stopRequested{false};
std::atomic<bool> guestPaused{false};
std::chrono::steady_clock::time_point bootDeadline;
std::string guestThreadFault;
bool timerTestActive=false;std::vector<uint32_t> timerTestCalls;
constexpr uint32_t timerTestAddress=0x7b000010u;
bool generatedTestActive=false;unsigned generatedTestCalls=0;
constexpr uint32_t generatedTestTarget=0x7b000020u;
uint32_t read32(uint32_t va);
// Stall diagnostics: where each guest thread last handed the machine over and
// what it was waiting for, dumped when the game stops presenting frames.
struct GuestThreadTrace {
    std::atomic<uint32_t> func{0},handle{0},esp{0};std::atomic<const char*> wait{nullptr};
    std::array<std::atomic<uint32_t>,8> held{};  // critical sections this thread owns (outermost entries)
    void hold(uint32_t cs){for(auto& slot:held){uint32_t empty=0;if(slot.compare_exchange_strong(empty,cs))return;}}
    void release(uint32_t cs){for(auto& slot:held){uint32_t value=cs;if(slot.compare_exchange_strong(value,0))return;}}
};
std::mutex threadTracesMutex;
std::map<uint32_t,std::shared_ptr<GuestThreadTrace>> threadTraces;
thread_local std::shared_ptr<GuestThreadTrace> threadTrace;
GuestThreadTrace& currentTrace(){
    if(!threadTrace){threadTrace=std::make_shared<GuestThreadTrace>();std::lock_guard<std::mutex> lock(threadTracesMutex);threadTraces[guestThreadId]=threadTrace;}
    return *threadTrace;
}
void forgetThreadTrace(){std::lock_guard<std::mutex> lock(threadTracesMutex);threadTraces.erase(guestThreadId);threadTrace.reset();}
std::map<uint32_t,std::vector<uint32_t>> bypassedCriticals;
struct WaitScope {
    WaitScope(const char* what,uint32_t handle){auto& trace=currentTrace();trace.wait=what;trace.handle=handle;}
    ~WaitScope(){currentTrace().wait=nullptr;}
};
std::atomic<int64_t> lastPresentMs{0};
int64_t steadyMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
void startStallWatch();
void stopStallWatch();
static void updateDumbAIState();
void yieldGuestMachine(unsigned milliseconds=0,std::chrono::steady_clock::time_point deadline={}) {
    if(!machineLease||!machineLease->owns_lock())throw GuestStop("Guest scheduler ownership missing");
    {auto& trace=currentTrace();trace.func=g_cur_func;trace.esp=g_esp;}
    State saved;saved.save();machineLease->unlock();
    if(deadline!=std::chrono::steady_clock::time_point{}) {
        auto now = std::chrono::steady_clock::now();
        if (deadline > now) {
            auto remaining = deadline - now;
            // High-throughput gaming pacing: only sleep if remaining is substantial (> 6ms).
            // For smaller remaining intervals (<= 6ms), active spin-yield with ARM yield.
            // This prevents kernel sleep overshoots (which drop FPS from 60 down to 54)
            // and forces the Linux kernel CPU frequency governor to maintain peak CPU clocks!
            if (remaining > std::chrono::microseconds(8000)) {
                std::this_thread::sleep_for(remaining - std::chrono::microseconds(4000));
            }
            while (std::chrono::steady_clock::now() < deadline) {
#if defined(__aarch64__)
                asm volatile("yield" ::: "memory");
#else
                std::this_thread::yield();
#endif
            }
        }
    }
    else if(milliseconds)std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));else std::this_thread::yield();
    machineLease->lock();saved.load();
}
thread_local bool renderThread=false;
// Render-thread slice handovers and the time spent getting the machine back.
[[maybe_unused]] uint64_t renderYields=0;std::chrono::nanoseconds renderWait{};
void checkGuestProgressInternal() {
    while(guestPaused.load()&&!stopRequested.load())yieldGuestMachine(1);
    if(stopRequested.load())throw GuestStop("Guest execution cancelled");
    // Imports and lifted back edges can reach this hook many times per frame.
    // Keep cancellation immediate, but amortize full register saves and native
    // scheduler handovers over a short time slice rather than every call.
    // One time slice for whichever guest thread holds the machine.
    //
    // The render thread (the one that presents) gets 3 ms slices, the others
    // 500 us. Every handover wakes the queued threads one after another; on the
    // Redmi Note 8 profile the render thread spent 56% of its wall time waiting
    // to get the machine back after 500 us slices, while the other guest
    // threads used ~10% of a CPU. It also yields once after each Present.
    // Slices count from when this thread acquired the machine: a shared
    // deadline left the incoming thread an expired slice, so it handed the
    // machine straight back after a few checkpoints (ping-pong).
    static unsigned checkpoints=0;
    if((++checkpoints&63u)==0){
        auto now=std::chrono::steady_clock::now();
        if(now>bootDeadline){
            if(lastPresentMs.load(std::memory_order_relaxed)!=0)bootDeadline=std::chrono::steady_clock::time_point::max();
            else throw GuestStop("CRT bring-up time budget reached at "+hex(g_cur_func));
        }
        auto slice=renderThread?std::chrono::microseconds(50000):std::chrono::microseconds(2000);
        if(now-machine.acquired>=slice&&machine.hasWaiters()){
            yieldGuestMachine();
            if(renderThread){++renderYields;renderWait+=std::chrono::steady_clock::now()-now;}
        }
    }
    if(!guestThreadFault.empty())throw GuestStop(guestThreadFault);
}
constexpr uint32_t importBase = 0x7f000000u;
constexpr uint32_t stackBase = 0x20000000u, stackSize = 16u << 20, tib = 0x21000000u;

void* ptr(uint32_t va, uint64_t bytes) { return memory->address(va, bytes); }
uint32_t read32(uint32_t va) { uint32_t v; std::memcpy(&v, ptr(va,4),4); return v; }
void write32(uint32_t va, uint32_t v) { std::memcpy(ptr(va,4),&v,4); }
[[maybe_unused]] inline uint16_t read16(uint32_t va) { uint16_t v; std::memcpy(&v, ptr(va,2),2); return v; }
inline void write16(uint32_t va, uint16_t v) { std::memcpy(ptr(va,2),&v,2); }
[[maybe_unused]] inline uint8_t read8(uint32_t va) { uint8_t v; std::memcpy(&v, ptr(va,1),1); return v; }
inline void write8(uint32_t va, uint8_t v) { std::memcpy(ptr(va,1),&v,1); }
extern "C" void nfs_native_tick(void);
uint32_t arg(uint32_t index) { return read32(g_esp + 4 + index*4); }
void guestNativeModsTick(){if(!memory)return;static auto last=std::chrono::steady_clock::now();const auto now=std::chrono::steady_clock::now();double dt=std::chrono::duration<double>(now-last).count();last=now;if(dt<0.0)dt=0.0;if(dt>0.25)dt=0.25;
    if(nfsu2::modsNo2RegenEnabled()){
        if(!memory->readable(0x008900ACu,4))return;const uint32_t player=read32(0x008900ACu);if(!player||!memory->readable(player+4u,4))return;
        const uint32_t car=read32(player+4u);if(!car)return;const uint32_t base=car+0x454u;if(!memory->readable(base,16)||!memory->writable(base,16))return;
        const uint32_t full=read32(base),left=read32(base+8u);if(!full||full==0x7fffffffu||left==0x7fffffffu||left>=full)return;
        static double accumulated=0.0;accumulated+=double(full)*(double(nfsu2::modsNo2RegenRate())/100.0)*dt;
        if(accumulated>=1.0){const uint32_t add=static_cast<uint32_t>(accumulated);accumulated-=double(add);uint32_t updated=left+add;if(updated>full||updated<left)updated=full;write32(base+8u,updated);}
    }
}
void ret(uint32_t value, uint32_t argc) { g_eax=value; g_esp+=4+argc*4; }
std::string guestString(uint32_t address) {
    if(!address) return {};
    std::string s;
    for(uint32_t i=0;i<32768;++i) {
        char c=*static_cast<char*>(ptr(address+i,1));
        if(!c) return s;
        s.push_back(c);
    }
    throw GuestStop("Unterminated guest string at "+hex(address));
}
std::string lower(std::string s) {
    std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return char(std::tolower(c));}); return s;
}
uint32_t allocate(uint32_t bytes) {
    uint32_t result=heaps->alloc(GuestHeaps::process,8,bytes);
    if(!result) throw GuestStop("Guest allocator exhausted");
    return result;
}
void unsupported() {
    uint32_t index = (lastImport-importBase)/16;
    throw GuestStop("HLE pending: " + imports.at(index).name + " from " + hex(g_cur_func));
}
void getVersion() {
    uint32_t out = arg(0), bytes=read32(out);
    if (bytes != 148 && bytes != 156) { ret(0,1); return; }
    std::memset(ptr(out+4,bytes-4),0,bytes-4);
    write32(out+4,5); write32(out+8,1); write32(out+12,2600); write32(out+16,2);
    if (bytes==156) { auto* p=static_cast<unsigned char*>(ptr(out+148,8)); p[6]=1; }
    ret(1,1);
}
// guest_modules.inc (game DLLs run as lifted code) needs callGuest, so it comes later.
uint32_t loadGuestModule(const std::string& name);
bool freeGuestModule(uint32_t handle);
uint32_t guestModuleHandle(const std::string& name);
bool guestModuleExport(uint32_t handle,const std::string& name,uint32_t& va);
bool isGuestModule(uint32_t handle);
void moduleHandle() {
    if(!arg(0)) { ret(imageBase,1); return; }
    static auto s_rust_mod = reinterpret_cast<uint32_t(*)(const char*)>(
        dlsym(RTLD_DEFAULT, "rust_shim_get_module_handle_a")
    );
    if(s_rust_mod) {
        const char* nameStr = static_cast<const char*>(ptr(arg(0), 1));
        uint32_t r = s_rust_mod(nameStr);
        if(r != 0) { ret(r, 1); return; }
    }
    auto name=lower(guestString(arg(0)));
    auto separator=name.find_last_of("/\\"); if(separator!=std::string::npos) name=name.substr(separator+1);
    if(name=="speed2.exe") { ret(imageBase,1); return; }
    if(name.find('.')==std::string::npos) name+=".dll";
    if(uint32_t loaded=guestModuleHandle(name)) { ret(loaded,1); return; }
    auto module=modules.find(name);
    static std::set<std::string> loggedLookups;
    if(loggedLookups.insert(name).second)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Module lookup %s",name.c_str());
    if(module==modules.end()) lastError=126;
    ret(module==modules.end()?0:module->second,1);
}
void heapCreate() {
    ret(heaps->create(arg(0),arg(1),arg(2)),3);
}
void heapAlloc() { ret(heaps->alloc(arg(0),arg(1),arg(2)),3); }
void heapFree() { ret(heaps->free(arg(0),arg(2)),3); }
void heapRealloc() { ret(heaps->realloc(arg(0),arg(1),arg(2),arg(3)),4); }
void heapSize() { ret(heaps->size(arg(0),arg(2)),3); }
void heapDestroy() { ret(heaps->destroy(arg(0)),1); }
void getProcessHeap() { ret(GuestHeaps::process,0); }
void getProcAddress();
#ifdef NFS_D3D9_BACKEND
uint32_t d3dToken{};
void direct3DCreate(){ret(createGuestD3D9(arg(0)),1);}
uint32_t allocateD3DGuest(uint32_t bytes){
    if(!d3dBridgeArena)throw GuestStop("D3D9 guest bridge arena missing");
    const uint32_t address=d3dBridgeArena->alloc(bytes);
    if(!address)throw GuestStop("D3D9 guest bridge arena exhausted");
    return address;
}
void freeD3DGuest(uint32_t address){
    if(d3dBridgeArena&&address&&!d3dBridgeArena->free(address))
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","D3D9 guest bridge free ignored unknown address %08x",address);
}
void serviceGuestSound();
void d3dDispatch(){
    // The arguments are read in place on the guest stack (one bounds check)
    // instead of copying 128 bytes for each of the ~40k calls of a race frame.
    const uint32_t* args=static_cast<const uint32_t*>(ptr(g_esp+4,128));uint32_t count=0;uint32_t token=d3dToken;
    static uint64_t bridgeCalls=0;static std::chrono::nanoseconds bridgeTime{},presentTime{};
    // Time one call in 64 (and every Present) so the statistic does not cost
    // two clock reads on each of the ~40k calls in a race frame.
    bool timed=(++bridgeCalls&63u)==0||token==0x7e002110u;
    std::chrono::steady_clock::time_point bridgeStart;if(timed)bridgeStart=std::chrono::steady_clock::now();uint32_t result;
    try{result=dispatchGuestD3D9(token,args,&count);}catch(...){
        NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","D3D9 guest caller=%08x stack=%08x token=%08x self=%08x",g_cur_func,g_esp,token,args[0]);throw;}
    // Per method (kind*256+method), to name the calls that block the frame.
    static std::array<std::chrono::nanoseconds,4096> methodTime{};
    if(timed){auto spent=std::chrono::steady_clock::now()-bridgeStart;bridgeTime+=token==0x7e002110u?spent:spent*64;presentTime+=token==0x7e002110u?spent:std::chrono::nanoseconds{};
        methodTime[((token-0x7e000000u)/16u)&4095u]+=token==0x7e002110u?spent:spent*64;}
    if(token==0x7e002110u){
        static bool s_adpf_inited=false;
        if(!s_adpf_inited){
            s_adpf_inited=true;
            platformAdpfInit(frameLimit.load(std::memory_order_relaxed));
        }
        platformAdpfEndFrame();
        nfs_widescreen_apply_frame_rate();
        static void (*s_roam_tick)()=nullptr;
        static bool s_roam_checked = false;
        if(!s_roam_checked){
            s_roam_checked = true;
            s_roam_tick=reinterpret_cast<void(*)()>(dlsym(RTLD_DEFAULT,"nfs_roam_frame_tick"));
            if(!s_roam_tick){
                void* h=dlopen("libgame_core.so",RTLD_NOLOAD);
                if(h) s_roam_tick=reinterpret_cast<void(*)()>(dlsym(h,"nfs_roam_frame_tick"));
            }
        }
        if(s_roam_tick)s_roam_tick();
        static uint64_t s_last_token_ns = 0;
        struct timespec ts_t;
        clock_gettime(CLOCK_MONOTONIC, &ts_t);
        uint64_t now_token_ns = (uint64_t)ts_t.tv_sec * 1000000000ULL + (uint64_t)ts_t.tv_nsec;
        if (s_last_token_ns > 0 && now_token_ns > s_last_token_ns) {
            uint64_t dur_ns = now_token_ns - s_last_token_ns;
            static void(*s_metrics_tok)(uint64_t) = nullptr;
            if(!s_metrics_tok) s_metrics_tok = reinterpret_cast<void(*)(uint64_t)>(dlsym(RTLD_DEFAULT, "nfs_metrics_record_frame"));
            if(s_metrics_tok) s_metrics_tok(dur_ns);
        }
        s_last_token_ns = now_token_ns;
        updateDumbAIState();
        guestNativeModsTick();
        nfs_native_tick();
        serviceGuestSound();
        lastPresentMs=steadyMs();
        // The boot watchdog only covers CRT bring-up. Once a frame is
        // presented the game is running; a long menu/idle session must not
        // be aborted by the 5-minute boot budget.
        bootDeadline=std::chrono::steady_clock::time_point::max();
        startStallWatch();
    }
    if(token==0x7e002110u){
        if(result==0){
            {
                static auto perfWindowStart=std::chrono::steady_clock::now();
                static uint32_t perfFrames=0,perfSlow16=0,perfSlow33=0;
                static double perfMaxMs=0;
                static auto perfLastFrame=std::chrono::steady_clock::now();
                static std::chrono::nanoseconds perfLastBridge=bridgeTime,perfLastPresent=presentTime;
                static uint64_t perfLastCalls=bridgeCalls;
                static uint64_t perfLastCpuNs=0;
                static uint64_t perfLastThunkNs=0,perfLastThunkCalls=0;
                static haldx::port::SdlAudioStats perfLastAudio{};
                static nfsu2::ModPerfStats perfLastMods{};
                static NfsFileReadStats perfLastFile{};
                static uint64_t perfSpikeStartNs=0,perfSpikeEndNs=0;
                struct timespec perfTs{};
                clock_gettime(CLOCK_THREAD_CPUTIME_ID,&perfTs);
                const uint64_t perfCpuNs=uint64_t(perfTs.tv_sec)*1000000000ull+uint64_t(perfTs.tv_nsec);
                if(perfLastCpuNs==0)perfLastCpuNs=perfCpuNs;
                const auto nowFrame=std::chrono::steady_clock::now();
                const double frameMs=std::chrono::duration<double,std::milli>(nowFrame-perfLastFrame).count();
                perfLastFrame=nowFrame;
                ++perfFrames;
                if(frameMs>perfMaxMs){
                    perfMaxMs=frameMs;
                    if(frameMs>=200.0){
                        const uint64_t endNs=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(nowFrame.time_since_epoch()).count());
                        perfSpikeEndNs=endNs;
                        perfSpikeStartNs=endNs-uint64_t(frameMs*1000000.0);
                    }
                }
                if(frameMs>16.7)++perfSlow16;
                if(frameMs>33.4)++perfSlow33;
                const double elapsedMs=std::chrono::duration<double,std::milli>(nowFrame-perfWindowStart).count();
                if(elapsedMs>=3000.0){
                    const uint64_t windowEndNs=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(nowFrame.time_since_epoch()).count());
                    const uint64_t windowStartNs=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(perfWindowStart.time_since_epoch()).count());
                    const double avgFrameMs=elapsedMs/perfFrames;
                    const double fps=perfFrames*1000.0/elapsedMs;
                    const double bridgeMs=std::chrono::duration<double,std::milli>(bridgeTime-perfLastBridge).count()/perfFrames;
                    const double presentMs=std::chrono::duration<double,std::milli>(presentTime-perfLastPresent).count()/perfFrames;
                    const double callsPerFrame=double(bridgeCalls-perfLastCalls)/perfFrames;
                    const double cpuMs=double(perfCpuNs-perfLastCpuNs)/1e6/perfFrames;
                    const uint64_t thunkNs=thunkTelemetryNs.load(std::memory_order_relaxed);
                    const uint64_t thunkCallsNow=thunkTelemetryCalls.load(std::memory_order_relaxed);
                    const double thunkMs=double(thunkNs-perfLastThunkNs)/1e6/perfFrames;
                    const double thunkCallsPerFrame=double(thunkCallsNow-perfLastThunkCalls)/perfFrames;
                    const haldx::port::SdlAudioStats audioStats=haldx::port::sdlAudioStats();
                    const double audioMs=double(audioStats.render_ns-perfLastAudio.render_ns)/1e6/perfFrames;
                    const double audioCalls=double(audioStats.callbacks-perfLastAudio.callbacks)/perfFrames;
                    const nfs_perf::ThreadPolicy tunePolicy=nfs_perf::autotuneStep(avgFrameMs,cpuMs);
                    const int tuneRunning=nfs_perf::autotuneRunning()?1:0;
                    uint32_t flow=0,gm=0,rt=0;
                    if(memory&&memory->readable(0x008654A4u,4))flow=read32(0x008654A4u);
                    if(memory&&memory->readable(0x00850078u,4))gm=read32(0x00850078u);
                    if(memory&&memory->readable(0x0089E7B0u,4))rt=read32(0x0089E7B0u);
                    char musicText[128];
                    nfs_ea_trax_status eaStatus{};
                    nfs_ea_trax_get_status(&eaStatus);
                    const nfsu2::MusicPlayerStatus playerStatus=nfsu2::musicModStatus();
                    nfsu2::formatMusicTelemetry(eaStatus,playerStatus,musicText,sizeof musicText);
                    runtimeTelemetryLog("perf fps=%.1f frames=%u avg_ms=%.2f cpu_ms=%.2f max_ms=%.2f slow16=%u slow33=%u render=%ux%u display=%ux%u d3d_ms=%.2f present_ms=%.2f calls=%.0f thunk_ms=%.2f thunk_calls=%.0f audio_ms=%.2f audio_calls=%.1f flow=%u gm=%u rt=%u overlay=%d policy=%s tune=%d %s",
                        fps,perfFrames,avgFrameMs,cpuMs,perfMaxMs,perfSlow16,perfSlow33,
                        renderWidth.load(),renderHeight.load(),displayWidth.load(),displayHeight.load(),
                        bridgeMs,presentMs,callsPerFrame,thunkMs,thunkCallsPerFrame,audioMs,audioCalls,flow,gm,rt,guestOverlayKind.load(std::memory_order_relaxed),nfs_perf::threadPolicyName(tunePolicy),tuneRunning,musicText);
                    const nfsu2::ModPerfStats modsNow=nfsu2::modsPerfStats();
                    const NfsFileReadStats fileNow=nfsFileReadStats();
                    const nfsu2::PerfWindowMetrics metrics{avgFrameMs,fps,perfMaxMs,perfSlow16,perfSlow33};
                    GuestProfileReport profile;
                    profile.avgMs=avgFrameMs;profile.fps=fps;profile.maxMs=perfMaxMs;
                    profile.slow16=perfSlow16;profile.slow33=perfSlow33;
                    profile.flow=flow;profile.gm=gm;profile.rt=rt;profile.music=musicText;
                    const bool spike=nfsu2::perfWindowHasSpike(metrics);
                    if(spike){
                        const double hashMs=double(modsNow.texture_hash_ns-perfLastMods.texture_hash_ns)/1e6;
                        const double tpfMs=double(modsNow.texture_decode_ns-perfLastMods.texture_decode_ns)/1e6;
                        const double cbMs=double(modsNow.texture_callback_ns-perfLastMods.texture_callback_ns)/1e6;
                        const double readMs=double(fileNow.read_ns-perfLastFile.read_ns)/1e6;
                        const double openMs=double(fileNow.open_ns-perfLastFile.open_ns)/1e6;
                        runtimeTelemetryLog("spike max_ms=%.0f hash_ms=%.1f tpf_ms=%.1f cb_ms=%.1f dec=%llu hit=%llu ev=%llu cache_mb=%.1f file_kb=%.0f read_ms=%.0f open_ms=%.0f reads=%llu opens=%llu",
                            perfMaxMs,hashMs,tpfMs,cbMs,
                            (unsigned long long)(modsNow.texture_decodes-perfLastMods.texture_decodes),
                            (unsigned long long)(modsNow.cache_hits-perfLastMods.cache_hits),
                            (unsigned long long)(modsNow.cache_evictions-perfLastMods.cache_evictions),
                            double(modsNow.cache_bytes)/(1024.0*1024.0),
                            double(fileNow.bytes-perfLastFile.bytes)/1024.0,
                            readMs,openMs,
                            (unsigned long long)(fileNow.reads-perfLastFile.reads),
                            (unsigned long long)(fileNow.opens-perfLastFile.opens));
                        GuestProfileReport spikeProfile=profile;
                        spikeProfile.scope="spike";
                        spikeProfile.spanMs=perfMaxMs;
                        logGuestProfile(perfSpikeStartNs,perfSpikeEndNs,spikeProfile);
                    }
                    if(nfsu2::perfWindowIsSlow(metrics)&&!(spike&&perfFrames<=1)){
                        GuestProfileReport slowProfile=profile;
                        slowProfile.scope="slow";
                        slowProfile.spanMs=elapsedMs;
                        logGuestProfile(windowStartNs,windowEndNs,slowProfile);
                    }
                    perfSpikeStartNs=0;perfSpikeEndNs=0;
                    perfLastMods=modsNow;
                    perfLastFile=fileNow;
                    perfWindowStart=nowFrame;perfFrames=0;perfSlow16=0;perfSlow33=0;perfMaxMs=0;
                    perfLastBridge=bridgeTime;perfLastPresent=presentTime;perfLastCalls=bridgeCalls;
                    perfLastCpuNs=perfCpuNs;perfLastThunkNs=thunkNs;perfLastThunkCalls=thunkCallsNow;
                    perfLastAudio=audioStats;
                }
            }
            static FramePacer pacer;
            auto now=std::chrono::steady_clock::now();
            unsigned limit = frameLimit.load(std::memory_order_relaxed);
            renderThread=true;
            if(limit > 0){
                auto deadline=pacer.deadline(now,limit);
                if(deadline>now)yieldGuestMachine(0,deadline);
                else if(machine.hasWaiters())yieldGuestMachine(0);
            } else {
                // Uncapped / maximum throughput mode:
                // No deadline sleep. Immediately proceed to next frame at 100% duty cycle.
                if(machine.hasWaiters())yieldGuestMachine(0);
            }
        } else {
            // Window temporarily unavailable or device lost during incoming call / backgrounding.
            // Sleep 16ms so the guest doesn't spin at 100% CPU starving audio/compositor threads.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            lastPresentMs=steadyMs();
            serviceGuestSound();
        }
        platformAdpfBeginFrame();
        static int s_profile_bridge = -1;
        if(s_profile_bridge < 0){
            s_profile_bridge = (std::getenv("NFSU2_PROFILE_BRIDGE") != nullptr) ? 1 : 0;
        }
        static unsigned frames=0;static auto since=std::chrono::steady_clock::now();
        if(s_profile_bridge && ++frames==120){serviceGuestSound();auto now=std::chrono::steady_clock::now();double seconds=std::chrono::duration<double>(now-since).count();
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest D3D9 presentation %.1f FPS over %.2f seconds; bridge ~%.2f ms/frame (present %.2f), %.0f calls/frame",
                frames/seconds,seconds,double(bridgeTime.count())/1e6/frames,double(presentTime.count())/1e6/frames,double(bridgeCalls)/frames);
            std::array<unsigned,5> top{};
            for(unsigned slot=0;slot<4096u;++slot)for(unsigned rank=0;rank<top.size();++rank)
                if(methodTime[slot]>methodTime[top[rank]]){std::copy_backward(top.begin()+rank,top.end()-1,top.end());top[rank]=slot;break;}
            char detail[256];int used=0;
            for(unsigned slot:top)if(methodTime[slot].count()>0&&used<200)
                used+=std::snprintf(detail+used,sizeof detail-used," %u.%u=%.2f",slot/256u,slot%256u,double(methodTime[slot].count())/1e6/frames);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Bridge ms/frame by kind.method:%s; render handovers %.1f/frame, waiting %.2f ms/frame",used?detail:" none",
                double(renderYields)/frames,double(renderWait.count())/1e6/frames);
            renderYields=0;renderWait=std::chrono::nanoseconds{};
            methodTime.fill(std::chrono::nanoseconds{});
            frames=0;since=now;bridgeTime=presentTime=std::chrono::nanoseconds{};bridgeCalls=0;}
    }ret(result,count);}
#endif
// threadStart: a thread procedure may be stdcall or cdecl; Windows exits the thread right after either.
uint32_t callGuest(uint32_t va,const uint32_t* args,size_t count,uint32_t cleanup,bool threadStart);
// Braced argument lists stay on the host stack: audio and timer callbacks run
// many times a frame and a std::vector per call cost a malloc/free pair.
inline uint32_t callGuest(uint32_t va,std::initializer_list<uint32_t> args,uint32_t cleanup=0,bool threadStart=false){return callGuest(va,args.begin(),args.size(),cleanup,threadStart);}
inline uint32_t callGuest(uint32_t va,const std::vector<uint32_t>& args,uint32_t cleanup=0,bool threadStart=false){return callGuest(va,args.data(),args.size(),cleanup,threadStart);}

inline void syncPreTimestepPacing() {
    static auto s_last_phys_time = std::chrono::steady_clock::now();
    static uint32_t s_last_frame_counter = 0;
    if (!memory || !memory->writable(0x00865154u, 4) || !memory->writable(0x00865198u, 4) || !memory->writable(0x00865140u, 4)) return;

    static bool s_high_fps_patched = false;
    if (!s_high_fps_patched && memory->writable(0x0057a084u, 1)) {
        uint8_t op = 0;
        std::memcpy(&op, ptr(0x0057a084u, 1), 1);
        if (op == 0x75) {
            uint8_t jmp_op = 0xEB;
            std::memcpy(ptr(0x0057a084u, 1), &jmp_op, 1);
        }
        s_high_fps_patched = true;
    }

    uint32_t frame_cnt = 0;
    if (memory->readable(0x00870818u, 4)) frame_cnt = read32(0x00870818u);
    if (frame_cnt && frame_cnt == s_last_frame_counter) return;
    s_last_frame_counter = frame_cnt;

    auto now = std::chrono::steady_clock::now();
    float real_elapsed = std::chrono::duration<float>(now - s_last_phys_time).count();
    s_last_phys_time = now;

    if (memory->readable(0x008654a4u, 4) && read32(0x008654a4u) == 6u) {
        if (real_elapsed > 0.004f && real_elapsed < 0.200f) {
            float current_wdt = 0.0f, current_realdt = 0.0f;
            std::memcpy(&current_wdt, ptr(0x00865154u, 4), 4);
            std::memcpy(&current_realdt, ptr(0x00865198u, 4), 4);
            float effective_dt = (current_wdt > 0.0f) ? current_wdt : current_realdt;
            if (effective_dt > 0.0f && effective_dt < real_elapsed * 0.90f) {
                std::memcpy(ptr(0x00865154u, 4), &real_elapsed, 4);
                std::memcpy(ptr(0x00865198u, 4), &real_elapsed, 4);
                write32(0x00865140u, static_cast<uint32_t>(real_elapsed * 3600.0f));
            }
        }
    }
}

#include <haldx/runtime/hle/guest_threads.inc>
#include <haldx/runtime/hle/guest_files.inc>
#include <haldx/runtime/hle/guest_kernel.inc>
#include "guest_registry.inc"
#include "guest_input.inc"
#include <haldx/runtime/hle/guest_audio.inc>
#include "guest_network.inc"
#include <haldx/runtime/hle/guest_win32_compat.inc>
#include <haldx/runtime/hle/guest_win32_core.inc>
#include <haldx/runtime/hle/guest_win32_comm.inc>
#include <haldx/runtime/hle/guest_win32_tapi.inc>
#include <haldx/runtime/hle/guest_win32_gdi.inc>
#include "guest_extra_options.inc"
#include "guest_hle_generated.inc"

static void writeNativeHaltLog(const std::string& dump) {
    const char* targets[] = {
        "/sdcard/NFSU2/halt_log.txt",
        "/sdcard/nfsu2/halt_log.txt",
        "/storage/emulated/0/NFSU2/halt_log.txt",
        "/storage/emulated/0/nfsu2/halt_log.txt"
    };
    for (const char* target : targets) {
        FILE* fp = std::fopen(target, "a");
        if (fp) {
            std::fputs(dump.c_str(), fp);
            std::fflush(fp);
            std::fclose(fp);
        }
    }
}

std::mutex g_stall_watch_mutex;
std::condition_variable g_stall_watch_cv;
std::thread g_stall_watch_thread;
std::atomic<bool> g_stall_watch_started{false};

[[maybe_unused]] void startStallWatch(){
    if(g_stall_watch_started.load(std::memory_order_acquire))return;
    std::lock_guard<std::mutex> lock(g_stall_watch_mutex);
    if(g_stall_watch_started.exchange(true,std::memory_order_acq_rel))return;
    g_stall_watch_thread=std::thread([]{
        int64_t reportedFor=0;
        while(!stopRequested.load()){
            {
                std::unique_lock<std::mutex> wait_lock(g_stall_watch_mutex);
                if(g_stall_watch_cv.wait_for(wait_lock,std::chrono::milliseconds(500),[&]{
                    return stopRequested.load();
                }))break;
            }
            if(stopRequested.load())break;
            // Keep synthetic clock alive if audio stream is running so DirectSound calls don't block
            if(!guestPaused.load(std::memory_order_relaxed)){
                nfs_audio_watchdog::serviceSyntheticClock(soundMixer);
                platformAudioStallTick(guestPaused.load(std::memory_order_relaxed));
            }
            int64_t last=lastPresentMs.load(),idle=steadyMs()-last;
            static const int64_t stallLimit = [] {
                const char* env = std::getenv("NFSU2_STALL_MS");
                if (env != nullptr && env[0] != '\0') {
                    return static_cast<int64_t>(std::strtoll(env, nullptr, 10));
                }
                return platformStallLimitMs();
            }();
            if(guestPaused.load()||idle<stallLimit||reportedFor==last)continue;
            reportedFor=last;
            std::ostringstream ss;
            ss << "\n==================== GAME STALL HALT ====================\n";
            ss << "Idle: " << (idle / 1000) << " seconds without D3D9 present\n";
            ss << "Guest Threads:\n";
            {
                std::lock_guard<std::mutex> lock(threadTracesMutex);
                for(auto& [id,trace]:threadTraces){
                    const char* wait=trace->wait.load();uint32_t handle=trace->handle.load();
                    std::string detail,held,callers;
                    if(wait&&!std::strcmp(wait,"EnterCriticalSection")&&memory&&memory->readable(handle,24))
                        detail=" (owner thread "+std::to_string(read32(handle+12))+", count "+std::to_string(read32(handle+8))+")";
                    for(auto& slot:trace->held)if(uint32_t cs=slot.load())held+=" "+hex(cs);
                    uint32_t esp=trace->esp.load();
                    for(unsigned i=0,found=0;memory&&i<256&&found<10;++i){
                        if(!memory->readable(esp+i*4,4))break;
                        uint32_t value=read32(esp+i*4);
                        if(value>=0x401000u&&value<0x75d000u&&recomp_lookup(value)==nullptr){callers+=" "+hex(value);++found;}
                    }
                    ss << "  thread " << id << " at " << hex(trace->func.load()) << " " << (wait?wait:"running")
                       << " " << hex(wait?handle:0u) << detail << "; holds:" << (held.empty()?" none":held)
                       << "; stack:" << callers << "\n";
                }
            }
            ss << "==========================================================\n";
            std::string dump = ss.str();
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","%s",dump.c_str());
            writeNativeHaltLog(dump);
            {
                std::string one = dump;
                std::replace(one.begin(), one.end(), '\n', ' ');
                runtimeTelemetryLog("stall idle=%llds %s", static_cast<long long>(idle/1000), one.c_str());
            }
            notifyHaltToHost(("Guest stall detected: " + std::to_string(idle/1000) + "s idle\n" + dump).c_str());
        }
    });
}
void stopStallWatch(){
    stopRequested.store(true);
    std::thread thread;
    {
        std::lock_guard<std::mutex> lock(g_stall_watch_mutex);
        if(!g_stall_watch_started.exchange(false,std::memory_order_acq_rel))return;
        g_stall_watch_cv.notify_all();
        thread=std::move(g_stall_watch_thread);
    }
    if(thread.joinable())thread.join();
}
void testGuestScheduling(){
    State original;original.save();uint32_t savedError=lastError,savedTLS=tlsValues[1087];
    g_eax=0x11223344;g_fs_base=0x21000000;g_st[0]=123.5;g_xmm[7].u64[0]=0x123456789abcdef0ull;
    lastError=111;tlsValues[1087]=0x55;
    bool done=false;std::string failure;
    std::thread worker([&]{
        std::unique_lock<MachineMutex> lease(machine);machineLease=&lease;guestThreadId=9000;
        State fresh;fresh.eax=0xaabbccdd;fresh.fs=0xdead1000;fresh.st[0]=-456.25;fresh.xmm[7].u64[0]=0xfedcba9876543210ull;fresh.load();
        lastError=222;tlsValues[1087]=0xaa;
        try{for(unsigned i=0;i<100;++i){checkGuestProgress();yieldGuestMachine();
            if(g_eax!=0xaabbccdd||g_fs_base!=0xdead1000||g_st[0]!=-456.25||g_xmm[7].u64[0]!=0xfedcba9876543210ull||lastError!=222||tlsValues[1087]!=0xaa)
                throw GuestStop("Guest worker context was not isolated");}}
        catch(const std::exception& error){failure=error.what();}
        forgetThreadTrace();done=true;machineLease=nullptr;
    });
    try{while(!done){checkGuestProgress();yieldGuestMachine(0,std::chrono::steady_clock::now()+std::chrono::milliseconds(1));
        if(g_eax!=0x11223344||g_fs_base!=0x21000000||g_st[0]!=123.5||g_xmm[7].u64[0]!=0x123456789abcdef0ull||lastError!=111||tlsValues[1087]!=0x55)
            failure="Main guest context was not preserved during handover";
    }}catch(const std::exception& error){failure=error.what();}
    machineLease->unlock();worker.join();machineLease->lock();original.load();lastError=savedError;tlsValues[1087]=savedTLS;
    if(!failure.empty())throw GuestStop(failure);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest scheduler passed 100 handovers with separate integer, FS, x87, XMM, TLS and last-error state");
}
void testGuestSoundCaps(){
    State saved;saved.save();
    uint32_t output=allocate(96),device=createSoundObject(1);
    write32(output,96);
    uint32_t result=callGuest(soundMethodBase+0x1000+4*16,{device,output});
    bool ok=result==0&&read32(output)==96&&read32(output+4)==0xf1f&&read32(output+8)==100&&
        read32(output+12)==200000&&read32(output+16)==1&&read32(output+20)==0;
    callGuest(soundMethodBase+0x1000+2*16,{device});heaps->free(GuestHeaps::process,output);saved.load();
    if(!ok)throw GuestStop("DirectSound PCM capabilities regression");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSMW","DirectSound caps passed: mono/stereo, 8/16-bit, continuous rates, software buffers and guest ABI");
}
recomp_func_t resolveFunction(const std::string& dll, const std::string& name) {
    if (auto compat = resolveWin32CompatFunction(dll, name)) return compat;
    if (auto core = resolveCoreWin32Function(dll, name)) return core;
    if (auto comm = resolveWin32CommFunction(dll, name)) return comm;
    if (auto tapi = resolveWin32TapiFunction(dll, name)) return tapi;
    if (auto gdi = resolveWin32GdiFunction(dll, name)) return gdi;
    if((dll=="shfolder.dll"||dll=="shell32.dll")&&name=="SHGetFolderPathA")return shellFolderPath;
    if(dll=="dsound.dll"&&(name=="#1"||name=="DirectSoundCreate"))return directSoundCreate;
    if(dll=="dinput8.dll"&&name=="DirectInput8Create")return directInputCreate;
    if(dll=="gdi32.dll"&&name=="DeleteObject")return deleteGdiObject;
#ifdef NFS_D3D9_BACKEND
    if(dll=="d3d9.dll"&&name=="Direct3DCreate9")return direct3DCreate;
#endif
    if(dll=="advapi32.dll"&&name=="RegOpenKeyA")return regOpenKeyA;
    if(dll=="advapi32.dll"&&name=="RegOpenKeyExA")return regOpenKeyExA;
    if(dll=="advapi32.dll"&&name=="RegCloseKey")return regCloseKey;
    if(dll=="advapi32.dll"&&name=="RegQueryValueExA")return regQueryValueExA;
    if(dll=="advapi32.dll"&&name=="RegSetValueExA")return regSetValueExA;
    if(dll=="ws2_32.dll"||dll=="wsock32.dll"){auto found=networkFunctions.find(name);if(found!=networkFunctions.end())return found->second;}
    if(dll=="netapi32.dll"&&name=="Netbios")return netbios;
    if(dll=="tapi32.dll"&&name=="lineInitialize")return lineInitialize;
    if(dll=="tapi32.dll"&&name=="lineShutdown")return lineShutdown;
    if(dll=="user32.dll") {auto found=windowFunctions.find(name);if(found!=windowFunctions.end())return found->second;}
    if(dll=="winmm.dll") {auto found=timerFunctions.find(name);if(found!=timerFunctions.end())return found->second;}
    if (dll == "kernel32.dll") {
        auto resource=resourceFunctions.find(name);if(resource!=resourceFunctions.end())return resource->second;
        auto file=fileFunctions.find(name);if(file!=fileFunctions.end())return file->second;
        auto kernel=kernelFunctions.find(name); if(kernel!=kernelFunctions.end()) return kernel->second;
        if (name=="GetVersionExA") return getVersion;
        if (name=="GetModuleHandleA") return moduleHandle;
        if (name=="HeapCreate") return heapCreate;
        if (name=="HeapAlloc") return heapAlloc;
        if (name=="HeapFree") return heapFree;
        if (name=="HeapReAlloc") return heapRealloc;
        if (name=="HeapSize") return heapSize;
        if (name=="HeapDestroy") return heapDestroy;
        if (name=="GetProcessHeap") return getProcessHeap;
    }
    if (auto generated = resolveGeneratedHle(dll, name)) return generated;
    return unsupported;
}
void getProcAddress() {
    uint32_t module=arg(0),namePointer=arg(1);
    auto found=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m.second==module;});
    auto name=namePointer<=0xffff?"#"+std::to_string(namePointer):guestString(namePointer);
    if(uint32_t va;found==modules.end()&&guestModuleExport(module,name,va)) { ret(va,2); return; }
    if(found==modules.end()) { lastError=isGuestModule(module)?127:126; ret(0,2); return; }
    auto full=found->first+"!"+name;
    for(uint32_t i=0;i<imports.size();++i) if(imports[i].name==full) { ret(importBase+i*16,2); return; }
    // Only advertise exports that are actually implemented, not permissive stubs.
    auto fn=resolveFunction(found->first,name);
    if(fn==unsupported) { lastError=127; ret(0,2); return; }
    uint32_t va=importBase+uint32_t(imports.size())*16;
    imports.push_back({full,fn}); ret(va,2);
}

template<class T> T fileStruct(const std::vector<unsigned char>& file, uint64_t offset) {
    if (offset > file.size() || sizeof(T) > file.size()-offset) throw GuestStop("Truncated PE structure");
    T value{}; std::memcpy(&value,file.data()+offset,sizeof value); return value;
}
void moduleRange(uint32_t size, uint32_t rva, uint64_t bytes) {
    if (rva > size || bytes > uint64_t(size)-rva) throw GuestStop("PE image range invalid");
}
std::string moduleString(uint32_t base, uint32_t size, uint32_t rva) {
    moduleRange(size,rva,1); std::string value;
    for (uint32_t i=rva; i<size && value.size()<512; ++i) {
        char c = *static_cast<char*>(ptr(base+i,1)); if (!c) return value; value.push_back(c);
    }
    throw GuestStop("Unterminated PE import name");
}
void imageRange(uint32_t rva, uint64_t bytes) { moduleRange(imageSize,rva,bytes); }
// Writes an import token into every IAT slot of a mapped image (SPEED2.EXE or a game DLL).
void bindImports(uint32_t base, uint32_t size, uint32_t directoryRva, uint32_t directorySize) {
    moduleRange(size,directoryRva,directorySize);
    bool terminated=false;
    for (uint32_t offset=0; uint64_t(offset)+sizeof(pe_import_descriptor)<=directorySize; offset+=sizeof(pe_import_descriptor)) {
        pe_import_descriptor descriptor{};
        std::memcpy(&descriptor,ptr(base+directoryRva+offset,sizeof descriptor),sizeof descriptor);
        if (!descriptor.Name && !descriptor.FirstThunk) { terminated=true; break; }
        auto dll=moduleString(base,size,descriptor.Name);
        std::transform(dll.begin(),dll.end(),dll.begin(),[](unsigned char c){return char(std::tolower(c));});
        if(!modules.count(dll)) modules[dll]=0x71000000u+uint32_t(modules.size())*0x10000u;
        uint32_t names=descriptor.OriginalFirstThunk ? descriptor.OriginalFirstThunk : descriptor.FirstThunk;
        for (uint32_t i=0;;++i) {
            uint64_t nameRva=uint64_t(names)+i*4ull, iatRva=uint64_t(descriptor.FirstThunk)+i*4ull;
            if (nameRva>UINT32_MAX || iatRva>UINT32_MAX) throw GuestStop("PE thunk overflow");
            moduleRange(size,uint32_t(nameRva),4); moduleRange(size,uint32_t(iatRva),4);
            uint32_t thunk=read32(base+uint32_t(nameRva)); if (!thunk) break;
            std::string name;
            if (thunk&PE_ORDINAL_FLAG) name="#"+std::to_string(thunk&0xffff);
            else { moduleRange(size,thunk,3); name=moduleString(base,size,thunk+2); }
            if (imports.size()>=4096) throw GuestStop("Too many PE imports");
            uint32_t va=importBase+uint32_t(imports.size())*16;
            imports.push_back({dll+"!"+name,resolveFunction(dll,name)});
            write32(base+uint32_t(iatRva),va);
        }
    }
    if (!terminated) throw GuestStop("Unterminated PE import descriptors");
}
void loadImage(const char* path) {
    std::ifstream stream(path,std::ios::binary);
    if (!stream) throw GuestStop("Cannot open game PE");
    std::vector<unsigned char> file((std::istreambuf_iterator<char>(stream)),{});
    auto dos=fileStruct<pe_dos_header>(file,0);
    if (dos.e_magic!=0x5a4d || dos.e_lfanew<0) throw GuestStop("Invalid DOS header");
    auto nt=fileStruct<pe_nt_headers32>(file,dos.e_lfanew);
    if (nt.Signature!=0x4550 || nt.FileHeader.Machine!=0x14c || nt.OptionalHeader.Magic!=0x10b ||
        nt.FileHeader.SizeOfOptionalHeader<sizeof(pe_opt_header32)) throw GuestStop("Expected x86 PE32");
    auto opt=nt.OptionalHeader; imageBase=opt.ImageBase; imageSize=opt.SizeOfImage;
    resourceRva=opt.DataDirectory[2].VirtualAddress;resourceSize=opt.DataDirectory[2].Size;
    if (imageBase!=0x400000 || imageSize!=0x532000 || opt.AddressOfEntryPoint!=0x35bcc7)
        throw GuestStop("PE layout does not match generated NFSU2 code");
    memory->commit(imageBase,imageSize);
    imageRange(0,opt.SizeOfHeaders);
    if (opt.SizeOfHeaders>file.size()) throw GuestStop("Truncated PE headers");
    std::memcpy(ptr(imageBase,opt.SizeOfHeaders),file.data(),opt.SizeOfHeaders);
    uint64_t sections=uint64_t(dos.e_lfanew)+24+nt.FileHeader.SizeOfOptionalHeader;
    for (uint32_t i=0;i<nt.FileHeader.NumberOfSections;++i) {
        auto sec=fileStruct<pe_section_header>(file,sections+i*sizeof(pe_section_header));
        imageRange(sec.VirtualAddress,std::max(sec.VirtualSize,sec.SizeOfRawData));
        if (uint64_t(sec.PointerToRawData)+sec.SizeOfRawData>file.size()) throw GuestStop("Truncated PE section");
        std::memcpy(ptr(imageBase+sec.VirtualAddress,sec.SizeOfRawData),file.data()+sec.PointerToRawData,sec.SizeOfRawData);
    }
    entry=imageBase+opt.AddressOfEntryPoint;
    // Guest VAs stay fixed; the 64-bit host base is ADDR's offset. No PE
    // relocation toward the host address and no executable x86 mapping.
    auto directory=opt.DataDirectory[PE_DIR_IMPORT];
    bindImports(imageBase,imageSize,directory.VirtualAddress,directory.Size);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest PE mapped: base=%08x size=%08x entry=%08x; %zu imports bound; %u lifted functions",
        imageBase,imageSize,entry,imports.size(),recomp_dispatch_count);
    if(memory&&memory->readable(0x007fa9d4u,12)){
        for(int i=0;i<3;++i){
            uint32_t addr=0x007fa9d4u+i*4u;
            if(read32(addr)<48000)write32(addr,48000);
        }
        if(memory->readable(0x0061c744u,1)&&*static_cast<const uint8_t*>(ptr(0x0061c744u,1))==0x16){
            *static_cast<uint8_t*>(ptr(0x0061c744u,1))=0x7f;
        }
        if(memory->writable(0x007f6de8u,8)&&read32(0x007f6de8u)==0x5b9d88b9u){
            if(read32(0x007f6decu)<524288u) write32(0x007f6decu,524288u);
        }
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Patched guest CarPool memory (48MB, ride slots 127, lang pool headroom 512KB)");
    }
}
uint32_t callGuest(uint32_t va, const uint32_t* args, size_t count, uint32_t cleanup, bool threadStart) {
    State saved; saved.save();
    try {
        recomp_func_t fn=recomp_lookup(va);if(!fn)fn=recomp_lookup_manual(va);
        if (!fn) fn=recomp_lookup_import(va);
        if (!fn) throw GuestStop("No guest function at " + hex(va));
        for (size_t i=count;i--;) { g_esp-=4; write32(g_esp,args[i]); }
        g_esp-=4; write32(g_esp,RECOMP_RETADDR);
        fn(); g_esp+=cleanup;
        if (g_esp!=saved.esp&&!(threadStart&&g_esp+4u*uint32_t(count)==saved.esp)) {
            std::ostringstream stack;
            for (unsigned i=0;i<16&&memory&&memory->readable(g_esp+i*4,4);++i)
                stack<<' '<<hex(read32(g_esp+i*4));
            std::ostringstream argumentList;
            for (size_t i=0;i<count;++i) argumentList<<' '<<hex(args[i]);
            throw GuestStop("Guest call stack imbalance at " + hex(va) + " (delta " + std::to_string(int64_t(g_esp)-int64_t(saved.esp)) + " count=" + std::to_string(count) + " cleanup=" + std::to_string(cleanup) + " threadStart=" + std::to_string(threadStart) + " args:" + argumentList.str() + " guest stack after callee:" + stack.str() + ")");
        }
        uint32_t result=g_eax; saved.load(); return result;
    } catch (...) { saved.load(); throw; }
}
#include <haldx/runtime/hle/guest_modules.inc>
void testLiftedCopy() {
    uint32_t source=allocate(128), dest=allocate(128);
    for (unsigned i=0;i<128;++i) static_cast<unsigned char*>(ptr(source,128))[i]=static_cast<unsigned char>(i^0xa5);
    g_esi=0x11111111; g_edi=0x22222222; g_xmm[7].u64[0]=0xfedcba9876543210ull;
    auto stack=g_esp;
    for (uint32_t length : {0u,1u,3u,4u,7u,63u,127u}) {
        std::memset(ptr(dest,128),0xcc,128);
        auto result=callGuest(0x401000,{dest,source,length},12);
        if (result!=length || std::memcmp(ptr(dest,length),ptr(source,length),length) ||
            static_cast<unsigned char*>(ptr(dest,128))[length]!=0xcc || g_esp!=stack ||
            g_esi!=0x11111111 || g_edi!=0x22222222 || g_xmm[7].u64[0]!=0xfedcba9876543210ull)
            throw GuestStop("Lifted copy/callback state validation failed");
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Real lifted sub_00401000 passed 7 copy/cdecl stack cases on a 64-bit host");
}
void timerTestCallback(){timerTestCalls.push_back(arg(0));ret(0,5);}
void testGuestTimers(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name==name)return importBase+i*16;throw GuestStop("Timer test import unavailable");};
    uint32_t set=imported("winmm.dll!timeSetEvent"),kill=imported("winmm.dll!timeKillEvent");
    auto wait=[&](unsigned count){auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);while(timerTestCalls.size()<count){if(std::chrono::steady_clock::now()>until)throw GuestStop("Timer callback deadline failed");checkGuestProgress();yieldGuestMachine(1);}};
    timerTestActive=true;timerTestCalls.clear();
    try{
        auto first=callGuest(set,{2,0,timerTestAddress,0,0x100});if(!first)throw GuestStop("Timer creation failed");wait(1);
        if(timerTestCalls[0]!=first||timerHandles.count(first))throw GuestStop("One-shot timer retirement failed");
        auto worker=timerWorker->id;
        auto periodic=callGuest(set,{2,0,timerTestAddress,0,0x101});wait(3);
        if(callGuest(kill,{periodic})||timerHandles.count(periodic))throw GuestStop("Periodic timer cancellation failed");
        size_t after=timerTestCalls.size();auto cancelled=callGuest(set,{20,0,timerTestAddress,0,0x100});
        if(callGuest(kill,{cancelled}))throw GuestStop("Pending timer cancellation failed");
        auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(25);while(std::chrono::steady_clock::now()<until){checkGuestProgress();yieldGuestMachine(1);}
        if(timerTestCalls.size()!=after||!timerHandles.empty()||timerWorker->id!=worker||guestThreads.size()!=1)throw GuestStop("Timer cancellation/worker reuse failed");
        timerTestActive=false;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Timer worker passed: one-shot, periodic, synchronous cancel, pending cancel, retirement and single-thread reuse");
    }catch(...){timerTestActive=false;for(auto& timer:timerHandles)timer.second->cancelled=true;timerHandles.clear();throw;}
}
void testGuestFileTime(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name==name)return importBase+i*16;throw GuestStop("File-time import unavailable");};
    uint32_t local=imported("kernel32.dll!FileTimeToLocalFileTime"),system=imported("kernel32.dll!FileTimeToSystemTime");
    uint32_t data=allocate(48);uint64_t epoch=116444736000000000ull+1234ull*10000ull;
    std::memset(ptr(data,48),0xa5,48);std::memcpy(ptr(data,8),&epoch,8);
    bool okay=callGuest(local,{data,data+8})==1&&read32(data+8)==uint32_t(epoch)&&read32(data+12)==uint32_t(epoch>>32)
        &&callGuest(system,{data+8,data+16})==1;
    const uint16_t expected[]={1970,1,4,1,0,0,1,234};
    okay=okay&&!std::memcmp(ptr(data+16,16),expected,16)&&read32(data+32)==0xa5a5a5a5u;
    okay=okay&&callGuest(local,{data,data})==0;
    uint64_t invalid=0x8000000000000000ull;std::memcpy(ptr(data,8),&invalid,8);
    okay=okay&&callGuest(system,{data,data+16})==0;
    heaps->free(GuestHeaps::process,data);
    if(!okay)throw GuestStop("Guest file-time conversion self-check failed");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest UTC FILETIME conversions passed: epoch, milliseconds, guards and invalid input");
}
void testGuestCriticalSections(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name=="kernel32.dll!"+name)return importBase+i*16;throw GuestStop("Critical-section import unavailable");};
    uint32_t initialize=imported("InitializeCriticalSection"),enter=imported("EnterCriticalSection"),leave=imported("LeaveCriticalSection"),remove=imported("DeleteCriticalSection");
    uint32_t data=allocate(32);std::memset(ptr(data,32),0xa5,32);
    callGuest(initialize,{data});callGuest(enter,{data});callGuest(enter,{data});
    bool okay=read32(data+8)==2&&read32(data+12)==guestThreadId&&read32(data+24)==0xa5a5a5a5u;
    callGuest(remove,{data});okay=okay&&criticalSections.count(data)&&pendingCriticalDeletes.count(data);
    callGuest(leave,{data});okay=okay&&read32(data+8)==1&&criticalSections.count(data);
    callGuest(leave,{data});okay=okay&&!criticalSections.count(data)&&!pendingCriticalDeletes.count(data)&&read32(data+8)==0;
    callGuest(initialize,{data});callGuest(remove,{data});okay=okay&&!criticalSections.count(data);
    heaps->free(GuestHeaps::process,data);
    if(!okay)throw GuestStop("Guest critical-section retirement self-check failed");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest critical sections passed recursion, owner, guards, deferred retirement and reinitialization");
}
uint32_t dynamicThunkAddress{};
struct ThunkTelemetryScope {
    bool active = runtimeTelemetryActive();
    std::chrono::steady_clock::time_point start{};
    ThunkTelemetryScope() { if (active) start = std::chrono::steady_clock::now(); }
    ~ThunkTelemetryScope() {
        if (!active) return;
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start).count();
        thunkTelemetryNs.fetch_add(static_cast<uint64_t>(ns), std::memory_order_relaxed);
        thunkTelemetryCalls.fetch_add(1, std::memory_order_relaxed);
    }
};
void generatedTestCallback(){++generatedTestCalls;ret(read32(arg(0)),0);}
static uint32_t callLiftedThunkWrapper(size_t fn_ptr, uint32_t esi_val) {
    uint32_t caller=g_cur_func,stack=g_esp;
    g_esp-=4;write32(g_esp,esi_val);g_esp-=4;write32(g_esp,RECOMP_RETADDR);
    auto fn=reinterpret_cast<recomp_func_t>(fn_ptr);
    fn();g_esp+=4;g_cur_func=caller;
    if(g_esp!=stack)throw GuestStop("Generated callback stack imbalance in fast thunk");
    return g_eax;
}
static size_t recompLookupThunkWrapper(uint32_t target) {
    if(generatedTestActive&&target==generatedTestTarget)return reinterpret_cast<size_t>(generatedTestCallback);
    return reinterpret_cast<size_t>(recomp_lookup(target));
}
// Capability probe exported by the patched Rust thunk cache. Older
// libgraphics_cache.so builds lack it and need the C++ byte-snapshot guard.
static bool rustThunkCacheValidatesCode(){
    static const bool validated=[]{
        auto probe=reinterpret_cast<int(*)()>(dlsym(RTLD_DEFAULT,"nfs_dynamic_thunk_cache_checks_code"));
        return probe&&probe()==1;
    }();
    return validated;
}
static ThunkCodeGuard thunkCodeGuard;
void dynamicThunk(){
    ThunkTelemetryScope thunkTelemetry;
    uint32_t start=dynamicThunkAddress;
    static auto s_fast_thunk = reinterpret_cast<int(*)(ThunkContext*)>(dlsym(RTLD_DEFAULT,"nfs_dynamic_thunk_run"));
    const bool rustValidates=rustThunkCacheValidatesCode();
    bool useFast=false;
    if(s_fast_thunk && memory){
        if(rustValidates){
            useFast=true;
        }else{
            auto decision=thunkCodeGuard.beforeCall(start,[&](uint32_t address,size_t length)->const uint8_t*{
                if(!memory->readable(address,length))return nullptr;
                return static_cast<const uint8_t*>(memory->address(address,length));
            });
            if(decision.codeChanged){
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2",
                    "Generated callback %08x code changed in place; using interpreter (not stale Rust cache)",start);
            }
            useFast=decision.decision==ThunkCodeGuard::Decision::UseFast;
        }
    }
    if(s_fast_thunk && memory && useFast){
        ThunkContext ctx{};
        ctx.start_addr=start;
        ctx.eax=g_eax;
        ctx.ecx=g_ecx;
        ctx.esi=g_esi;
        ctx.esp=g_esp;
        ctx.cur_func=g_cur_func;
        ctx.mem_ptr=static_cast<uint8_t*>(memory->base());
        ctx.mem_size=GuestMemory::size;
        ctx.lookup_fn=recompLookupThunkWrapper;
        ctx.call_fn=callLiftedThunkWrapper;
        if(s_fast_thunk(&ctx)==0){
            g_eax=ctx.eax;
            g_ecx=ctx.ecx;
            g_esi=ctx.esi;
            g_esp=ctx.esp;
            return;
        }
        if(!rustValidates)thunkCodeGuard.fastFailed(start);
    }
    uint32_t pc=start;
    if(!memory->readable(start,5)||read32(start)!=0x24748b56u||*static_cast<uint8_t*>(ptr(start+4,1))!=8)
        throw GuestStop("Invalid generated callback at "+hex(start));
    uint32_t originalEsi=g_esi,esi=0,eax=g_eax,ecx=g_ecx,originalEsp=g_esp,maxPc=start;
    unsigned saved=0,arguments=0,totalArguments=0;bool pending=false,stackCleared=false,popped=false,compared=false;int comparison=0;
    auto byte=[&](){uint8_t value=*static_cast<const uint8_t*>(ptr(pc++,1));if(pc>maxPc)maxPc=pc;return value;};
    auto word=[&](){uint32_t value=read32(pc);pc+=4;if(pc>maxPc)maxPc=pc;return value;};
    for(unsigned steps=0;steps<4096&&pc-start<65536;++steps){
        uint32_t instruction=pc;uint8_t op=byte();
        if(op==0x56){if(!saved){saved=1;}else{++arguments;++totalArguments;pending=true;stackCleared=false;}continue;}
        if(op==0xe8&&pending){int32_t delta=static_cast<int32_t>(word());uint32_t target=pc+delta;
            recomp_func_t fn=generatedTestActive&&target==generatedTestTarget?generatedTestCallback:recomp_lookup(target);
            if(!fn)throw GuestStop("Generated callback calls unlifted "+hex(target));
            // A plain cdecl call, as the x86 code does: the lifted callee keeps
            // ebx/esi/edi/ebp itself. callGuest's full register/x87/SSE save and
            // restore around each of these ~100 calls per mix dominated the
            // audio thread, which holds the guest machine the renderer waits on.
            uint32_t caller=g_cur_func,stack=g_esp;
            g_esp-=4;write32(g_esp,esi);g_esp-=4;write32(g_esp,RECOMP_RETADDR);
            fn();g_esp+=4;g_cur_func=caller;
            if(g_esp!=stack)throw GuestStop("Generated callback stack imbalance calling "+hex(target));
            eax=g_eax;pending=false;continue;}
        if(op==0x83){uint8_t form=byte(),delta=byte();
            if(form==0xc6){esi+=int8_t(delta);compared=false;continue;}
            if(form==0xc4&&uint32_t(int32_t(int8_t(delta)))==arguments*4&&!pending){stackCleared=true;arguments=0;compared=false;continue;}
        }
        if(op==0x81){uint8_t form=byte();uint32_t delta=word();
            if(form==0xc6){esi+=delta;compared=false;continue;}
            if(form==0xc4&&delta==arguments*4&&!pending){stackCleared=true;arguments=0;compared=false;continue;}
        }
        if(op==0x89){uint8_t form=byte();uint32_t offset;
            if(form==0x86)offset=word();else if(form==0x46)offset=byte();else throw GuestStop("Generated callback store form pending");
            write32(esi+offset,eax);continue;}
        if(op==0x8b){uint8_t form=byte();
            if(form==0x74||form==0xb4){uint8_t sib=byte();uint32_t offset=form==0x74?uint32_t(int32_t(int8_t(byte()))):word();
                if(sib==0x24&&saved&&offset==4*(saved+arguments)+4){esi=read32(originalEsp+4);continue;}}
            if(form==0x46){eax=read32(esi+byte());continue;}
            if(form==0x06){eax=read32(esi);continue;}
            if(form==0x4e){ecx=read32(esi+uint32_t(int32_t(int8_t(byte()))));continue;}
            if(form==0x8e){ecx=read32(esi+word());continue;}
            if(form==0x0e){ecx=read32(esi);continue;}
            if(form==0xc1){eax=ecx;continue;}
        }
        if(op==0x3b&&byte()==0xc1){comparison=int32_t(eax)<int32_t(ecx)?-1:int32_t(eax)>int32_t(ecx)?1:0;compared=true;continue;}
        if(op==0x0f&&byte()==0xaf){uint8_t form=byte();
            if(form==0x46){eax*=read32(esi+uint32_t(int32_t(int8_t(byte()))));compared=false;continue;}
            if(form==0x86){eax*=read32(esi+word());compared=false;continue;}
            if(form==0x06){eax*=read32(esi);compared=false;continue;}
        }
        if(op>=0x7c&&op<=0x7f&&compared){int8_t delta=int8_t(byte());bool taken=op==0x7c?comparison<0:op==0x7d?comparison>=0:op==0x7e?comparison<=0:comparison>0;
            if(taken){uint32_t target=pc+int32_t(delta);if(target<start||target-start>=65536)throw GuestStop("Generated callback branch outside budget");pc=target;if(pc>maxPc)maxPc=pc;}continue;}
        if(op==0xc6&&byte()==0x46&&byte()==0&&byte()==0){*static_cast<uint8_t*>(ptr(esi,1))=0;continue;}
        if(op==0x03||op==0x2b){uint8_t form=byte();uint32_t offset;
            if(form==0x46)offset=uint32_t(int32_t(int8_t(byte())));else if(form==0x86)offset=word();else if(form==0x06)offset=0;else throw GuestStop("Generated callback arithmetic form pending");
            if(op==0x03)eax+=read32(esi+offset);else eax-=read32(esi+offset);compared=false;continue;}
        if(op==0x5e&&stackCleared&&!pending){popped=true;continue;}
        if(op==0xc3&&popped&&saved&&totalArguments>0&&!arguments){g_eax=eax;g_ecx=ecx;g_esi=originalEsi;g_esp=originalEsp+4;
            if(!rustValidates&&memory&&maxPc>start&&memory->readable(start,maxPc-start))
                thunkCodeGuard.remember(start,static_cast<const uint8_t*>(memory->address(start,maxPc-start)),maxPc-start);
            static unsigned completed=0;if(++completed<=3)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Generated x86 callback translated: %08x, %u operations",start,steps+1);
            return;}
        uint32_t fault=instruction;
        if(memory->readable(fault,32)){
            const auto* raw=static_cast<const uint8_t*>(ptr(fault,32));std::ostringstream dump;
            for(unsigned i=0;i<32;++i)dump<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(raw[i]);
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Generated callback start=%08x offset=%03x bytes=%s",start,fault-start,dump.str().c_str());
        }
        throw GuestStop("Generated callback opcode pending at "+hex(fault));
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Generated callback budget reached start=%08x pc=%08x arguments=%u",start,pc,arguments);
    throw GuestStop("Generated callback did not return at "+hex(start));
}
void testGeneratedCallbacks(){
    uint32_t code=allocate(2048),data=allocate(840);std::vector<uint8_t> bytes;
    auto emit=[&](std::initializer_list<uint8_t> values){bytes.insert(bytes.end(),values.begin(),values.end());};
    auto word=[&](uint32_t value){for(unsigned i=0;i<4;++i)bytes.push_back(uint8_t(value>>(i*8)));};
    emit({0x56,0x8b,0x74,0x24,0x08});
    for(unsigned i=0;i<100;++i){emit({0x56,0xe8});word(generatedTestTarget-(code+uint32_t(bytes.size())+4));emit({0x89,0x46,0x04,0x83,0xc6,0x08});}
    emit({0x8b,0xb4,0x24});word(408);emit({0x81,0xc6});word(804);
    emit({0x8b,0x06,0x8b,0x4e,0x04,0x3b,0xc1,0x7f,0x02,0x8b,0xc1,0x0f,0xaf,0x46,0x04,0x89,0x46,0x14,
        0x03,0x46,0x04,0x89,0x46,0x18,0x2b,0x46,0x04,0x89,0x46,0x1c,0x81,0xc4});word(400);emit({0x5e,0xc3});
    std::memcpy(ptr(code,bytes.size()),bytes.data(),bytes.size());std::memset(ptr(data,840),0xa5,840);
    generatedTestActive=true;generatedTestCalls=0;
    try{
        for(auto values:{std::array<int32_t,2>{-4,5},std::array<int32_t,2>{-2,-5},std::array<int32_t,2>{INT32_MAX,2}}){
            write32(data+804,uint32_t(values[0]));write32(data+808,uint32_t(values[1]));
            uint32_t expected=uint32_t(std::max(values[0],values[1]))*uint32_t(values[1]);
            if(callGuest(code,{data},4)!=expected||read32(data+824)!=expected||read32(data+828)!=expected+uint32_t(values[1])||read32(data+832)!=expected||read32(data+836)!=0xa5a5a5a5u)
                throw GuestStop("Generated callback long routine/signed clamp failed");
        }
        if(generatedTestCalls!=300)throw GuestStop("Generated callback call count failed");
        // Reuse the same callback address for different generated code. The
        // Rust decoder cache is keyed only by start VA; the interpreter guard
        // must notice the code change instead of replaying the old program.
        std::vector<uint8_t> replacement;
        auto replaceBytes=[&](std::initializer_list<uint8_t> values){replacement.insert(replacement.end(),values.begin(),values.end());};
        auto replaceWord=[&](uint32_t value){for(unsigned i=0;i<4;++i)replacement.push_back(uint8_t(value>>(i*8)));};
        replaceBytes({0x56,0x8b,0x74,0x24,0x08});
        replaceBytes({0x56,0xe8});replaceWord(generatedTestTarget-(code+uint32_t(replacement.size())+4));
        replaceBytes({0x89,0x86,0x04,0x00,0x00,0x00});
        replaceBytes({0x81,0xc4});replaceWord(4);
        replaceBytes({0x5e,0xc3});
        std::memcpy(ptr(code,replacement.size()),replacement.data(),replacement.size());
        uint32_t probe=allocate(8);write32(probe,0x13572468u);write32(probe+4,0xa5a5a5a5u);
        if(callGuest(code,{probe},4)!=0x13572468u||read32(probe+4)!=0x13572468u)
            throw GuestStop("Generated callback replayed stale cached code");
        heaps->free(GuestHeaps::process,probe);
    }catch(...){generatedTestActive=false;heaps->free(GuestHeaps::process,code);heaps->free(GuestHeaps::process,data);throw;}
    generatedTestActive=false;heaps->free(GuestHeaps::process,code);heaps->free(GuestHeaps::process,data);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Generated callbacks passed 300 calls, long context reload, signed clamps, 32-bit multiply/add/subtract, stack cleanup and guards");
}
} // namespace

extern "C" void nfs_fast_enter_critical(uint32_t address) {
    enterCriticalAddress(address);
}
extern "C" void nfs_fast_leave_critical(uint32_t address) {
    leaveCriticalAddress(address);
}
extern "C" uint32_t nfs_fast_get_current_thread_id() {
    return guestThreadId;
}

#include "audio_bus.h"

namespace nfsu2 {
bool audioBusAddVoice(const std::shared_ptr<PcmVoice>& voice) {
    return voice && soundMixer.add(voice);
}
void audioBusRemoveVoice(const std::shared_ptr<PcmVoice>& voice) {
    if (voice)
        soundMixer.remove(voice);
}
} // namespace nfsu2

void checkGuestProgress() { checkGuestProgressInternal(); }

#ifdef NFS_SERVER_DLL
extern "C" const recomp_dispatch_entry_t server_recomp_dispatch_table[];
extern "C" const uint32_t server_recomp_dispatch_count;
#endif
namespace {
// Every indirect call and virtual method resolves its target here, so use an
// open-addressing table (built once, read-only afterwards) instead of a binary
// search over ~28k entries with a cache miss per step.
struct DispatchHash {
    static constexpr uint32_t slots=1u<<16;
    std::unique_ptr<uint32_t[]> keys{new uint32_t[slots]()};
    std::unique_ptr<recomp_func_t[]> funcs{new recomp_func_t[slots]()};
    static uint32_t slot(uint32_t va){return (va*0x9e3779b1u)>>16;}
    void add(const recomp_dispatch_entry_t* table,uint32_t count){
        for(uint32_t i=0;i<count;++i){
            uint32_t va=table[i].address,s=slot(va);
            if(va-0x7c000000u<0x04000000u)throw GuestStop("Lifted function overlaps reserved native dispatch stubs");
            while(keys[s])s=(s+1)&(slots-1);
            keys[s]=va;funcs[s]=table[i].func;
        }
    }
    DispatchHash(){
        static_assert(slots>2*(27742+1531),"dispatch hash load factor");
        add(recomp_dispatch_table,recomp_dispatch_count);
#ifdef NFS_SERVER_DLL
        add(server_recomp_dispatch_table,server_recomp_dispatch_count);
#endif
        uint32_t used=0;for(uint32_t i=0;i<slots;++i)used+=keys[i]!=0;
        if(used>slots/2)throw GuestStop("Dispatch hash over half full: "+std::to_string(used));
    }
    recomp_func_t find(uint32_t va)const{
        if(!va)return nullptr;
        for(uint32_t s=slot(va);keys[s];s=(s+1)&(slots-1))if(keys[s]==va)return funcs[s];
        return nullptr;
    }
};
}
extern "C" int guest_is_readable(uint32_t va, uint32_t bytes) {
    if (!memory) return 0;
    return memory->readable(va, bytes) ? 1 : 0;
}
extern "C" void guest_post_window_activation() {
    debugPostWindowActivation();
}
extern "C" recomp_func_t recomp_lookup(uint32_t va) {
    {static const bool icallTrace=std::getenv("NFSU2_ICALL_TRACE")!=nullptr;
     static std::set<uint32_t> seen;
     if(icallTrace&&va>=0x401000u&&va<0x75d000u&&seen.insert(va).second)
         NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","ICALL nuevo: %08x desde %08x",va,g_cur_func);}
    // Sound/input/D3D COM and import stubs resolve in recomp_lookup_import.
    // Avoid an always-failing hash probe on every native method call. The
    // table constructor checks that no lifted module occupies this range.
    if(va-0x7c000000u<0x04000000u)return nullptr;
    // Direct-mapped cache for the common lifted targets reached through
    // virtual calls; avoids the hash probe and override scan on every ICALL.
    static uint32_t cacheVa[2048]{};
    static recomp_func_t cacheFn[2048]{};
    const uint32_t slot=(va>>2)&2047u;
    if(cacheVa[slot]==va)return cacheFn[slot];
    recomp_func_t fn=nullptr;
    if(auto ov = nfs_override_lookup(va)) fn=ov;
    else { static const DispatchHash hash; fn=hash.find(va); }
    cacheVa[slot]=va;cacheFn[slot]=fn;
    return fn;
}
extern "C" recomp_func_t recomp_lookup_manual(uint32_t va) {
    // Fast path for the hot COM/import stub ranges: resolve directly here so
    // RECOMP_ICALL does not repeat the lookup, and skip the guest-memory
    // interval-map check (unmapped stub addresses) on every D3D9 call.
    if(memory){
        if(va>=importBase&&((va-importBase)&15u)==0){
            const uint32_t index=(va-importBase)>>4;
            if(index<imports.size()){
                checkGuestProgress();
                lastImport=va;
                if(++imports[index].calls<=3)
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest import %s from %08x",imports[index].name.c_str(),g_cur_func);
                return imports[index].function;
            }
        }
        if(va>=soundMethodBase+0x1000&&va<soundMethodBase+0x3000&&!(va%16)){checkGuestProgress();soundToken=va;return soundDispatch;}
        if(va>=inputMethodBase+0x1000&&va<inputMethodBase+0x6000&&!(va%16)){checkGuestProgress();inputToken=va;return inputDispatch;}
        if(va>=ddrawMethodBase+0x1000&&va<ddrawMethodBase+0x3000&&!(va%16)){checkGuestProgress();ddrawToken=va;return ddrawDispatch;}
#ifdef NFS_D3D9_BACKEND
        if(va>=0x7e001000u&&va<0x7e010000u&&!(va%16)){checkGuestProgress();d3dToken=va;return d3dDispatch;}
#endif
        if(va>=importBase&&(va-importBase)%16==0&&(va-importBase)/16<imports.size())return recomp_lookup_import(va);
    }
    // A lifted function wins over the generated-callback heuristic: common
    // prologues (push esi; mov esi,[esp+8]) match its pattern.
    if(auto lifted = recomp_lookup(va)) return lifted;
    if(timerTestActive&&va==timerTestAddress)return timerTestCallback;
    if(generatedTestActive&&va==generatedTestTarget)return generatedTestCallback;
    if(memory&&memory->readable(va,5)&&read32(va)==0x24748b56u&&*static_cast<const uint8_t*>(ptr(va+4,1))==8){
        dynamicThunkAddress=va;return dynamicThunk;
    }
    return nfs_override_lookup(va);
}
extern "C" recomp_func_t recomp_lookup_import(uint32_t va) {
    checkGuestProgress();
    if(va>=soundMethodBase+0x1000&&va<soundMethodBase+0x3000&&!(va%16)){soundToken=va;return soundDispatch;}
    if(va>=inputMethodBase+0x1000&&va<inputMethodBase+0x6000&&!(va%16)){inputToken=va;return inputDispatch;}  // kinds 1-5: DirectInput, keyboard, mouse, gamepad, effect
    if(va>=ddrawMethodBase+0x1000&&va<ddrawMethodBase+0x3000&&!(va%16)){ddrawToken=va;return ddrawDispatch;}
#ifdef NFS_D3D9_BACKEND
    if(va>=0x7e001000u&&va<0x7e010000u&&!(va%16)){d3dToken=va;return d3dDispatch;}
#endif
    if (va<importBase || (va-importBase)%16) return nullptr;
    uint32_t index=(va-importBase)/16;
    if (index>=imports.size()) return nullptr;
    lastImport=va;
    if(++imports[index].calls<=3)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest import %s from %08x",imports[index].name.c_str(),g_cur_func);
    return imports[index].function;
}
extern "C" void recomp_unresolved(const char* kind,uint32_t va,uint32_t from) {
    if(from==0x00725520u&&memory){
        uint32_t node=read32(0x8b446c);
        for(unsigned i=0;i<12&&node&&memory->readable(node,16);++i){
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Audio callback node=%08x next=%08x prev=%08x function=%08x data=%08x",node,read32(node),read32(node+4),read32(node+8),read32(node+12));
            node=read32(node);
        }
        if(memory->readable(va,24)){
            auto bytes=static_cast<const uint8_t*>(ptr(va,24));
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Unlifted callback bytes %08x: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",va,
                bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5],bytes[6],bytes[7],bytes[8],bytes[9],bytes[10],bytes[11],bytes[12],bytes[13],bytes[14],bytes[15]);
            if(memory->readable(va,512))for(unsigned part=0;part<8;++part){
                std::ostringstream dump;for(unsigned i=part*64;i<(part+1)*64;++i)dump<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(bytes[i]);
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Unlifted callback %03x: %s",part*64,dump.str().c_str());
            }
        }
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Recovering gracefully from unlifted audio callback %08x at %08x to prevent game halt",va,from);
        g_eax=0;
        return;
    }
    throw GuestStop(std::string(kind)+" unresolved "+hex(va)+" from "+hex(from));
}
extern "C" void recomp_unimpl(uint32_t va,const char* what) {
    throw GuestStop("Instruction unsupported at "+hex(va)+": "+what);
}
extern "C" void recomp_dump_trace(const char*) {}
std::array<GuestRenderMode,6> guestRenderModes{};
uint32_t guestActiveResolutionSlot=0;
bool firstGameResolution=true;
static std::atomic<bool> s_regionAllowAll{false};
extern "C" int nfs_region_allow_all(){
    if(!s_regionAllowAll.load(std::memory_order_relaxed))return 0;
    // sub_005022C0 is cdecl: pop RECOMP_CALL's dummy return address here;
    // the caller removes its pushed car-id argument as usual.
    g_eax=1u; g_esp+=4u; return 1;
}
void configureGuestResolutionModes(){
    guestRenderModes=guestRenderModesForDisplay(displayWidth.load(),displayHeight.load(),renderWidth.load(),renderHeight.load(),guestActiveResolutionSlot);
    const uint32_t labels[]={0x78fa1c,0x78fa14,0x78fa08,0x78f9fc,0x78f9f0,0x78f9e4};
    const char* original[]={"640x480","800x600","1024x768","1280x960","1280x1024","1600x1200"};
    for(unsigned i=0;i<6;++i){
        uint32_t capacity=i<2?8:12;
        if(std::strcmp(static_cast<const char*>(ptr(labels[i],capacity)),original[i]))throw GuestStop("Unexpected original resolution label");
        std::memset(ptr(labels[i],capacity),0,capacity);
        const int labelLength=std::snprintf(static_cast<char*>(ptr(labels[i],capacity)),capacity,"%ux%u",guestRenderModes[i].width,guestRenderModes[i].height);
        if(labelLength<0||static_cast<uint32_t>(labelLength)>=capacity)
            throw GuestStop("Resolution label does not fit the original string buffer");
        write32(0x800538+i*4,guestRenderModes[i].width);
        write32(0x800550+i*4,guestRenderModes[i].height);
        write32(0x86e880+i*4,1);
    }
    write32(0x870d1c,guestActiveResolutionSlot);
}
extern "C" int nfs_guest_resolution(){
    uint32_t width=renderWidth.load(),height=renderHeight.load();if(!width||!height)return 0;
    // Prime the game's resolution slot once with the requested backbuffer;
    // later queries use the slot the game/player actually selected.
    if(firstGameResolution){
        if(guestActiveResolutionSlot<guestRenderModes.size())write32(0x870d1c,guestActiveResolutionSlot);
        // The game rebuilds its supported-mode table by enumerating D3D9
        // adapter modes, which may lack the custom 16:9 rows. Keep every row
        // selectable so the saved selector slot is not clamped back to default.
        for(uint32_t i=0;i<guestRenderModes.size();++i)write32(0x86e880+i*4,1);
        firstGameResolution=false;
    }
    uint32_t index=read32(0x870d1c);if(index>=guestRenderModes.size())index=guestActiveResolutionSlot;
    if(index<guestRenderModes.size()&&guestRenderModes[index].width&&guestRenderModes[index].height){
        width=guestRenderModes[index].width;height=guestRenderModes[index].height;
    }
    if(!memory->writable(arg(0),4)||!memory->writable(arg(1),4))throw GuestStop("Invalid guest resolution outputs");
    write32(arg(0),width);write32(arg(1),height);ret(0,2);nfs_widescreen_set_resolution(width,height);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest render resolution %ux%u slot=%u via original selector",width,height,index);
    return 1;
}

std::string connectGuestRuntime(const char* executable) {
    std::unique_lock<MachineMutex> guard(machine);machineLease=&guard;
    if (memory) return "Guest runtime already initialized";
    initRuntimeDiagnostics();
    startGuestProfiler();
    nfs_perf::initTopology();
    nfs_perf::tuneThread(nfs_perf::ThreadRole::RENDER_MAIN, "NFSU2-Guest");
    nfs_perf::autotuneStart(false);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Hardware: %s (%s)",
                    nfs_perf::getHardwareSummary().c_str(),
                    nfs_perf::getHardwareFingerprint().c_str());
    State original; original.save();
    try {
        stopRequested=false;
        bootDeadline=platformBootDeadline();
        recomp_yield_hook=checkGuestProgress;
        memory=std::make_unique<GuestMemory>();
        hostGameRoot=std::string(executable); hostGameRoot=hostGameRoot.substr(0,hostGameRoot.find_last_of('/'));
        configureNfsu2GameProfile(hostGameRoot);
        nfsu2::modsInit(hostGameRoot);
        g_mem_base=reinterpret_cast<ptrdiff_t>(memory->base());
        haldx_diag_guest diagGuest{};
        diagGuest.struct_size=static_cast<uint32_t>(sizeof(diagGuest));
        diagGuest.name="guest-ram";
        diagGuest.host_base=static_cast<uint64_t>(reinterpret_cast<uintptr_t>(memory->base()));
        diagGuest.host_size=GuestMemory::size;
        diagGuest.guest_base=0;
        haldx_diag_set_guest(&diagGuest);
        haldx_diag_set_guest_func(&g_cur_func);
        long page_sz = sysconf(_SC_PAGESIZE);
        if (page_sz <= 0) page_sz = 16384;
        size_t null_protect_sz = ((65536 + (size_t)page_sz - 1) / (size_t)page_sz) * (size_t)page_sz;
        mprotect(memory->base(), null_protect_sz, PROT_READ | PROT_WRITE);
        testGuestHeaps(*memory);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest heaps passed ownership, realloc preservation, zero tail, in-place failure and reuse checks");
        heaps=std::make_unique<GuestHeaps>(*memory);
#ifdef NFS_D3D9_BACKEND
#if UINTPTR_MAX > 0xffffffffu
        d3dBridgeArena=std::make_unique<GuestBridgeArena>(*memory,std::initializer_list<std::pair<uint32_t,uint32_t>>{{0x72000000u,0x08000000u}});
#else
        // 32-bit hosts reserve 1 GB of guest space; use the two 16 MB gaps
        // between GuestHeaps arenas, the guest stack and the TIB.
        d3dBridgeArena=std::make_unique<GuestBridgeArena>(*memory,std::initializer_list<std::pair<uint32_t,uint32_t>>{{0x1f000000u,0x01000000u},{0x21004000u,0x00ffc000u}});
#endif
        configureD3D9Bridge(memory->base(),allocateD3DGuest,freeD3DGuest);
        setD3D9ProgressCallback(checkGuestProgress);
        // NFSU2 copies the initial depth surface from 0x870854 into 0x86e774
        // and releases both on Reset without an extra AddRef.
        setD3D9RetainedDepthDescriptor(0x870854);
#endif
        loadImage(executable);
        // The North American v1.2 executable stores its territory in .bss at
        // 0x00864F24 (0 = North America, 6 = Europe). The territory decides
        // which region-only cars exist: NA expects CARS/CIVIC + CARS/RSX,
        // Europe expects CARS/CORSA + CARS/PEUGOT106. The Spanish retail data
        // is European while the supported executable is North American, so
        // left at 0 the game picks a CIVIC geometry that does not exist and
        // hangs on the Loading screen. Match the territory to the data.
        if (memory->writable(0x00864F24u, 4)) {
            uint32_t current = read32(0x00864F24u);
            auto hasCar = [&](const char* relative) {
                std::error_code ec;
                auto path = std::filesystem::path(hostGameRoot) / relative;
                return std::filesystem::is_regular_file(path, ec) &&
                       std::filesystem::file_size(path, ec) > 0;
            };
            const bool hasNorthAmericanCars = hasCar("CARS/CIVIC/GEOMETRY.BIN") && hasCar("CARS/RSX/GEOMETRY.BIN");
            const bool hasEuropeanCars = hasCar("CARS/CORSA/GEOMETRY.BIN") && hasCar("CARS/PEUGOT106/GEOMETRY.BIN");
            uint32_t wanted = current;
            bool allowAll = false;
            const char* reason = "executable default";
            const char* forced = std::getenv("NFSU2_REGION");
            bool autoDetect = !forced || !*forced || strcasecmp(forced, "auto") == 0;
            if (!autoDetect) {
                if (strcasecmp(forced, "na") == 0 || strcasecmp(forced, "us") == 0) {
                    wanted = 0; reason = "forced by NFSU2_REGION";
                } else if (strcasecmp(forced, "eu") == 0) {
                    wanted = 6; reason = "forced by NFSU2_REGION";
                } else if (strcasecmp(forced, "all") == 0) {
                    if (hasNorthAmericanCars && hasEuropeanCars) {
                        allowAll = true; reason = "forced by NFSU2_REGION=all";
                    } else {
                        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2", "Guest region override 'all' needs CARS/CIVIC+CARS/RSX and CARS/CORSA+CARS/PEUGOT106; using detected data");
                        autoDetect = true;
                    }
                } else {
                    NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2", "Guest region override '%s' not understood (auto|eu|na|all)", forced);
                    autoDetect = true;
                }
            }
            if (autoDetect) {
                if (hasNorthAmericanCars && hasEuropeanCars) {
                    allowAll = true; reason = "both region car sets present";
                } else if (hasNorthAmericanCars) {
                    wanted = 0; reason = "North American data";
                } else if (hasEuropeanCars) {
                    wanted = 6; reason = "European data";
                }
            }
            if (current != 0u && current != 6u && !allowAll) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2", "Guest region: unexpected territory %u, left unchanged", current);
            } else {
                if (wanted != current) write32(0x00864F24u, wanted);
                s_regionAllowAll.store(allowAll, std::memory_order_relaxed);
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Guest region: %s (territory %u -> %u, %s)",
                    allowAll ? "all cars" : (wanted == 0 ? "North American" : "European"), current, wanted, reason);
            }
        }
#if __has_include("guest_lobby_patch_local.inc")
#include "guest_lobby_patch_local.inc"
#endif
        // Expand all 3 CarPool budgets to 48MB (0x007fa9d4u, 0x007fa9d8u [SUV], 0x007fa9dcu) to prevent memory allocation halts
        for (uint32_t va : {0x007fa9d4u, 0x007fa9d8u, 0x007fa9dcu}) {
            if (memory->writable(va, 4)) {
                uint32_t* pCarpool = static_cast<uint32_t*>(ptr(va, 4));
                if (pCarpool && *pCarpool < 48000) {
                    *pCarpool = 48000;
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Patched carpool KB at 0x%08x to %u", va, *pCarpool);
                }
            }
        }
        // Expand CarLoadedRideInfoSlotPool capacity at 0x0061c744 from 22 to 127
        if (memory->writable(0x0061c744u, 1)) {
            uint8_t* pSlot = static_cast<uint8_t*>(ptr(0x0061c744u, 1));
            if (pSlot && *pSlot == 0x16) {
                *pSlot = 0x7f;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Patched CarLoadedRideInfoSlotPool capacity at 0x0061c744 to 127");
            }
        }
        // Expand EventHandlerSlotPool capacity at 0x005d7b07 from 20 to 128 to prevent overflow
        if (memory->writable(0x005d7b07u, 1)) {
            uint8_t* pSlot = static_cast<uint8_t*>(ptr(0x005d7b07u, 1));
            if (pSlot && *pSlot == 0x14) {
                *pSlot = 0x80;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Patched EventHandlerSlotPool capacity at 0x005d7b07 to 128");
            }
        }
        // Expand LanguageMemoryPool headroom to 512KB for Spanish (280KB) and translated packs
        if (memory->writable(0x007f6de8u, 8) && read32(0x007f6de8u) == 0x5b9d88b9u) {
            if (read32(0x007f6decu) < 524288u) {
                write32(0x007f6decu, 524288u);
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Patched LanguageMemoryPool headroom at 0x007f6dec to 512KB");
            }
        }
        nfs_widescreen_init(hostGameRoot.c_str());
        if(guestWidescreen){
            nfs_widescreen_set_screen_mode(guestScreenMode);
            nfs_widescreen_set_hud_safe_area(guestHudSafeArea ? 1 : 0);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Widescreen: %d HUD offsets from scripts/NFSUnderground2.WidescreenFix.dat (safeArea=%d, screenMode=%d)",nfs_widescreen_hud_entries(),int(guestHudSafeArea),guestScreenMode);
        }else{
            nfs_widescreen_set_screen_mode(2);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Widescreen disabled: original 4:3 geometry");
        }
        applyExtraOptions(hostGameRoot.c_str());
        if(renderWidth.load()&&renderHeight.load())configureGuestResolutionModes();
        memory->commit(stackBase,stackSize); memory->commit(tib,0x1000);
        State fresh; fresh.esp=stackBase+stackSize-64; fresh.fs=tib; fresh.load();
        write32(tib,0xffffffff); write32(tib+4,stackBase+stackSize); write32(tib+8,stackBase); write32(tib+0x18,tib);
        testLiftedCopy();
        testGuestScheduling();
        testGuestInput();
        testGuestSoundCaps();
        testGuestTimers();
        testGuestFileTime();
        testGeneratedHle();
        testGuestCriticalSections();
        testGeneratedCallbacks();
        if(renderWidth.load()&&renderHeight.load()){
            uint32_t outputs=allocate(12);write32(outputs+8,0xdeadbeef);
            callGuest(0x005bf610,{outputs,outputs+4});
            if(read32(outputs)!=renderWidth.load()||read32(outputs+4)!=renderHeight.load()||read32(outputs+8)!=0xdeadbeef)throw GuestStop("Guest resolution ABI failed");
            for(uint32_t i=0;i<6;++i){write32(0x870d1c,i);callGuest(0x005bf610,{outputs,outputs+4});
                if(read32(outputs)!=guestRenderModes[i].width||read32(outputs+4)!=guestRenderModes[i].height||read32(outputs+8)!=0xdeadbeef)throw GuestStop("Guest resolution slot/guard check failed");}
            write32(0x870d1c,guestActiveResolutionSlot);firstGameResolution=true;
            heaps->free(GuestHeaps::process,outputs);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest resolution outputs, guard and stdcall stack passed");
        }
        // Restore the saved selector slot only after the ABI self-test, which
        // expects the first query to match the host's initial backbuffer.
        if(renderWidth.load()&&renderHeight.load()){
            initializeGameRegistry();
            const uint32_t savedSlot=persistedResolutionSlot(guestActiveResolutionSlot,static_cast<uint32_t>(guestRenderModes.size()));
            if(savedSlot!=guestActiveResolutionSlot){
                guestActiveResolutionSlot=savedSlot;
                write32(0x870d1c,guestActiveResolutionSlot);
                firstGameResolution=true;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Restored render resolution slot %u (%ux%u)",
                    savedSlot,guestRenderModes[savedSlot].width,guestRenderModes[savedSlot].height);
            }
        }
        // Restore a clean CPU state before executing the real CRT entry.
        fresh.load();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Entering actual lifted CRT entry %08x",entry);
        uint32_t result=callGuest(entry,{});
        stopStallWatch();stopGuestProfiler();
        joinGuestThreads(guard);machineLease=nullptr;shutdownGuestSound();
        nfsu2::modsShutdown();
#ifdef NFS_D3D9_BACKEND
        shutdownD3D9Bridge();
#endif
        original.load();
        return "Guest entry finished: "+std::to_string(result);
    } catch (const std::exception& e) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Guest integration boundary: %s",e.what());
        stopStallWatch();stopGuestProfiler();
        joinGuestThreads(guard);machineLease=nullptr;shutdownGuestSound();
        nfsu2::modsShutdown();
#ifdef NFS_D3D9_BACKEND
        shutdownD3D9Bridge();
#endif
        original.load();
        return std::string("Guest boot halted: ")+e.what();
    }
}
void requestGuestRuntimeStop() {stopRequested=true;}
int guestOverlayActiveKind(){return guestOverlayKind.load(std::memory_order_acquire);}
bool guestOverlayHasSubmenu(){return guestOverlaySubmenu.load(std::memory_order_acquire);}
bool guestOverlayPauseNative(){return guestOverlayNativePause.load(std::memory_order_acquire);}
bool guestEngageEnterReady(){return ::g_guestEngageEnterReady.load(std::memory_order_acquire);}
uint32_t guestCurrentFunction(){return g_cur_func;}
bool guestFreeRoamHotkeysAllowed(){return ::g_guestFreeRoamHotkeysAllowed.load(std::memory_order_acquire);}
bool takeGuestOverlayFreezeRequest(){return guestOverlayFreezeRequest.exchange(false,std::memory_order_acq_rel);}
void guestOverlaySendCommand(int command){queueOverlayCommand(command);}
void setGuestPaused(bool paused) {
    // When paused, soundCallback sends silence so looping voices do not repeat.
    // We avoid pausing AAudioStream directly on pause because Android AudioServer
    // disconnects paused streams during screen recording route changes.
    // On resume, if the stream became disconnected, we close and restart it.
    bool previous = guestPaused.exchange(paused);
    platformAudioOnPauseChanged(previous, paused);
}
bool guestDrivingControls() {return inputDrivingMode.load();}
void setGuestPad(const float axes[6],uint32_t buttons,int hatX,int hatY){
    std::lock_guard<std::mutex> lock(inputMutex);
    for(unsigned i=0;i<6;++i)inputPad.axis[i]=std::max(-1.f,std::min(1.f,axes[i]));
    inputPad.buttons=buttons;inputPad.hatX=hatX;inputPad.hatY=hatY;
}
void setGuestPadButton(unsigned bit,bool down){
    if(bit>=16)return;
    std::lock_guard<std::mutex> lock(inputMutex);
    if(down)inputPad.buttons|=1u<<bit;else inputPad.buttons&=~(1u<<bit);
}
void setGuestPadConnected(bool connected){
    std::lock_guard<std::mutex> lock(inputMutex);
    if(connected!=inputPadConnected)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Gamepad %s",connected?"connected":"disconnected");
    inputPadConnected=connected;if(!connected)inputPad=InputPad{};
}
bool guestGamepadInUse(){return inputPadAcquired.load()>0;}
void setGuestPadButtonNames(bool playStation){padPlayStationNames.store(playStation);}
void setGuestDisplaySize(unsigned width,unsigned height){displayWidth=width;displayHeight=height;}
void setGuestResolution(unsigned width,unsigned height){
    std::lock_guard<MachineMutex> lock(machine);if(memory)return;
    if(width<320||height<240||width>8192||height>8192){renderWidth=renderHeight=0;return;}
    renderWidth=width;renderHeight=height;
#ifdef NFS_D3D9_BACKEND
    setD3D9RenderSize(width,height);
#endif
    const char* dd=std::getenv("NFSU2_DRAW_DISTANCE");
    if(dd){
        float val=std::strtof(dd,nullptr);
        nfs_widescreen_set_draw_distance(val);
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected render resolution %ux%u",width,height);
}
void setGuestFrameLimit(unsigned framesPerSecond){
    frameLimit=(framesPerSecond>=30&&framesPerSecond<=240)?framesPerSecond:0;
    nfs_widescreen_set_frame_rate(frameLimit.load());
    platformAdpfInit(frameLimit.load());
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Frame limit %u FPS (0 means uncapped)",frameLimit.load());
}
void setGuestKey(unsigned scan,bool down){if(scan>=256)return;forceInputGate();std::lock_guard<std::mutex> lock(inputMutex);if(bool(inputKeys[scan])==down)return;inputKeys[scan]=down?0x80:0;if(loggedActionScan(scan))inputActionLog("host scan=%02x down=%d",scan,down?1:0);recordInputKey(scan,down);enqueueGuestKey(scan,down);
    if(down&&inputDrivingMode.load()&&!inputUnitTestActive&&guestOverlayKind.load()==0&&g_guestFreeRoamHotkeysAllowed.load(std::memory_order_acquire)){
        if(scan==0x01)queueOverlayCommand(4);      // open pause menu
        else if(scan==0x32)queueOverlayCommand(2); // toggle world map
        else if(scan==0x0f)queueOverlayCommand(3); // toggle SMS messages
    }}
void clearGuestInput(){std::lock_guard<std::mutex> lock(inputMutex);for(unsigned scan=0;scan<256;++scan)if(inputKeys[scan]){recordInputKey(scan,false);enqueueGuestKey(scan,false);}inputKeys.fill(0);inputMouseButtons.fill(0);inputMouseX=inputMouseY=inputMouseZ=0;}
void setGuestPointer(float x,float y,int phase){guestPointerX=std::clamp(x,0.f,1.f);guestPointerY=std::clamp(y,0.f,1.f);if(phase!=1){std::lock_guard<std::mutex> lock(inputMutex);inputMouseButtons[0]=phase==0?0x80:0;}enqueueGuestPointer(phase);}
void setGuestPointerMiddle(float x,float y,int phase,float dx,float dy){
    guestPointerX=std::clamp(x,0.f,1.f);guestPointerY=std::clamp(y,0.f,1.f);
    {
        std::lock_guard<std::mutex> lock(inputMutex);
        inputMouseButtons[2]=(phase!=2)?0x80:0;
        int32_t mx=int32_t(dx*((renderWidth.load() ? renderWidth.load() : 640))*2.5f);
        int32_t my=int32_t(dy*((renderHeight.load() ? renderHeight.load() : 480))*2.5f);
        inputMouseX+=mx;
        inputMouseY+=my;
    }
    if(memory&&memory->writable(0x008763f7u,1)){
        *static_cast<uint8_t*>(ptr(0x008763f7u,1))=(phase!=2)?1:0;
    }
    enqueueGuestPointerMiddle(phase);
}
void typeGuestText(const std::vector<uint32_t>& characters){enqueueGuestText(characters);}
void setGuestOnlineServer(const std::string& host){
    std::lock_guard<MachineMutex> lock(machine);
    if(!host.empty())onlineServer=host;
#if __has_include("guest_lobby_patch_local.inc")
#include "guest_lobby_patch_local.inc"
#endif
}
void setGuestWidescreen(bool enabled){std::lock_guard<MachineMutex> lock(machine);if(!memory)guestWidescreen=enabled;}
void setGuestScreenMode(int mode){std::lock_guard<MachineMutex> lock(machine);guestScreenMode=mode;if(!memory)guestWidescreen=(mode!=1);if(memory)nfs_widescreen_set_screen_mode(mode);}
void setGuestHudSafeArea(bool enabled){std::lock_guard<MachineMutex> lock(machine);guestHudSafeArea=enabled;if(memory)nfs_widescreen_set_hud_safe_area(enabled?1:0);}
void setGuestLanguage(const char* language){
    std::lock_guard<MachineMutex> lock(machine);if(memory)return;
    if(language && (std::strcmp(language, "Español") == 0 || strcasecmp(language, "Espanol") == 0 || strcasecmp(language, "Spanish") == 0)) {
        guestLanguage="Spanish";
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected guest language: Spanish");
        return;
    }
    for(const char* known:{"English UK","English","Spanish","French","German","Italian","Dutch","Swedish","Danish","Japanese","Korean","Chinese (Traditional)","Thai"})
        if(language&&strcasecmp(known,language)==0){guestLanguage=known;NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected guest language: %s",known);return;}
    guestLanguage="English UK";
}
void setGuestAudioMuted(bool muted) {
    guestAudioMuted.store(muted, std::memory_order_release);
}
void requestGuestAudioRestart() {
    platformAudioRequestRestart();
}
