// reLynch: the PS5 app shell for ReXGlue: the entry point, the UI loop, and the one full-screen window, shown on
// VideoOut through the Vulkan presenter's VK_KHR_display surface (patches/rexglue-ps5.patch). Takes the place of
// ReXGlue's GTK entry point and window (windowed_app_main_posix.cpp, window_gtk.cpp).
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <dirent.h>
#include <strings.h>
#include <unwind.h>

#include <ps5platform/heap.h>

#include <rex/chrono/clock.h>
#include <rex/graphics/relynch_perf.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/surface_ps5.h>
#include <rex/ui/window.h>
#include <rex/ui/windowed_app.h>
#include <rex/ui/windowed_app_context.h>

namespace {
// /data/relynch: the game's files (game/), saves and settings (user/), and the log
constexpr const char* kDataDir = "/data/relynch";
constexpr const char* kGameDir = "/data/relynch/game";
constexpr const char* kUserDir = "/data/relynch/user";
constexpr const char* kLogFile = "/data/relynch/log.txt";
}  // namespace

// The picture sent to VideoOut: 16:9 at this height (VideoOut's modes are 2160, 1440 and 1080; the presenter takes
// the closest, and the PS5 scales it to the TV). The game draws at 1280x720 times resolution_scale (1 by default, set
// in main; 3 with 2160 is a full 3840x2160 picture).
REXCVAR_DEFINE_INT32(ps5_output_height, 1080, "UI/Window",
                     "PS5: height of the picture sent to the TV (2160, 1440 or 1080; 16:9)")
    .range(720, 2160)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace {
uint32_t OutputHeight() {
  const int32_t h = REXCVAR_GET(ps5_output_height);
  return h >= 720 && h <= 2160 ? uint32_t(h) : 1080u;
}
uint32_t OutputWidth() { return OutputHeight() * 16u / 9u; }
}  // namespace

// ps5/heapcheck_ps5.c: the heap checks (build-ps5.sh HEAPCHECK=1), or calls that do nothing
extern "C" uint64_t relynch_heapcheck_start(void);
extern "C" void relynch_heapcheck_scan(void);
extern "C" int relynch_heapcheck_stats(uint64_t* allocations, uint64_t* scans, uint64_t* checked, uint64_t* live,
                                     uint64_t* kept_bytes);
// this build's ID (build-ps5.sh writes it: commit and time), in the log and crash.txt
extern "C" const char relynch_build_id[];
extern "C" const char relynch_version[];
extern "C" int sceSystemServiceHideSplashScreen(void);
extern "C" int sceKernelSendNotificationRequest(int device, void* request, size_t size, int blocking);
// a PS5 notification
extern "C" void relynch_notify(const char* text) {
  struct {
    char reserved[45];
    char message[3075];
  } note{};
  std::snprintf(note.message, sizeof note.message, "%s", text);
  sceKernelSendNotificationRequest(0, &note, sizeof note, 0);
}
// faults the runtime's exception handler took (MMIO, the GPU's write watches): patches/rexglue-ps5.patch
extern "C" uint64_t relynch_exception_count(void);

namespace {
// how long the heap checks take to record one call stack, in ns (0: the checks are not built in)
uint64_t g_heapcheck_stack_ns = 0;
}  // namespace

namespace rex::ui {

class PS5Window;

class PS5WindowedAppContext final : public WindowedAppContext {
 public:
  void RunMainLoop();
  void SetWindow(PS5Window* window) { window_ = window; }
  PS5Window* window() const { return window_; }
  void Wake() { NotifyUILoopOfPendingFunctions(); }

 protected:
  void NotifyUILoopOfPendingFunctions() override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      wake_ = true;
    }
    cv_.notify_one();
  }
  void PlatformQuitFromUIThread() override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      quit_ = true;
    }
    cv_.notify_one();
  }

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  bool wake_ = false;
  bool quit_ = false;
  PS5Window* window_ = nullptr;
};

class PS5Window final : public Window {
 public:
  PS5Window(WindowedAppContext& app_context, const std::string_view title, uint32_t desired_logical_width,
            uint32_t desired_logical_height)
      : Window(app_context, title, desired_logical_width, desired_logical_height) {}

  ~PS5Window() override {
    EnterDestructor();
    auto& context = static_cast<PS5WindowedAppContext&>(app_context());
    if (context.window() == this) context.SetWindow(nullptr);
  }

  // With a pic1.dds the console shows it over the app until the app asks it not to: once there is a picture under it
  void HideSplash() {
    if (splash_tries_ == 0) return;
    const int result = sceSystemServiceHideSplashScreen();
    splash_tries_ = result == 0 ? 0 : splash_tries_ - 1;
    if (splash_tries_ == 0) REXLOG_INFO("reLynch: start-up picture hidden ({:#x})", uint32_t(result));
  }

  // From the UI loop: paint when the presenter has asked for it
  void PaintIfRequested() {
    if (paint_requested_.exchange(false)) {
      OnPaint(true);
      paints_++;
      HideSplash();
    }
  }
  uint32_t TakePaints() { return paints_.exchange(0); }

 protected:
  bool OpenImpl() override {
    auto& context = static_cast<PS5WindowedAppContext&>(app_context());
    context.SetWindow(this);
    // the PS5 has one screen: the window is always full screen, focused, and as large as the output
    OnDesiredFullscreenUpdate(true);
    WindowDestructionReceiver destruction_receiver(this);
    OnActualSizeUpdate(OutputWidth(), OutputHeight(), destruction_receiver);
    if (destruction_receiver.IsWindowDestroyedOrClosed()) return true;
    OnFocusUpdate(true, destruction_receiver);
    return true;
  }

  void RequestCloseImpl() override {
    WindowDestructionReceiver destruction_receiver(this);
    OnBeforeClose(destruction_receiver);
    if (destruction_receiver.IsWindowDestroyed()) return;
    OnAfterClose();
  }

  std::unique_ptr<Surface> CreateSurfaceImpl(Surface::TypeFlags allowed_types) override {
    if (!(allowed_types & Surface::kTypeFlag_Ps5Display)) {
      REXLOG_ERROR("PS5Window: the graphics provider can't present to VideoOut");
      return nullptr;
    }
    return std::make_unique<Ps5DisplaySurface>(GetActualPhysicalWidth(), GetActualPhysicalHeight());
  }

  void RequestPaintImpl() override {
    paint_requested_ = true;
    static_cast<PS5WindowedAppContext&>(app_context()).Wake();
  }

 private:
  std::atomic<bool> paint_requested_{false};
  std::atomic<uint32_t> paints_{0};
  int splash_tries_ = 60;
};

// The last 10 s of the GPU command thread and the GPU, per frame (patches/rexglue-perf.patch): tells a frame rate held
// back by the game's own code (the GPU thread idle), by the command thread or by the GPU.
static void ReportPerf() {
  auto& c = rex::graphics::relynch_perf::g_counters;
  const auto take = [](auto& counter) { return counter.exchange(0, std::memory_order_relaxed); };
  static uint64_t last = rex::graphics::relynch_perf::Now();
  const uint64_t now = rex::graphics::relynch_perf::Now();
  const double seconds = double(now - last) / 1e9;
  last = now;
  const uint32_t swaps = take(c.swaps), pipelines = take(c.pipelines), gpu_samples = take(c.gpu_samples);
  const double frames = swaps ? double(swaps) : 1.0;
  const auto ms = [&](auto& counter) { return double(take(counter)) / 1e6 / frames; };
  const auto each = [&](auto& counter) { return double(take(counter)) / frames; };
  const double idle = ms(c.idle_ns), throttle = ms(c.throttle_ns), vblank = ms(c.reg_wait_ns), fence = ms(c.fence_ns);
  const double pipeline_ms = double(take(c.pipeline_ns)) / 1e6, gpu = ms(c.gpu_ns), query = ms(c.query_ns);
  const double draw = ms(c.draw_ns), bind = ms(c.bind_ns), copy = ms(c.copy_ns), record = ms(c.record_ns);
  const double submit = ms(c.submit_ns), swap = ms(c.swap_ns);
  const double draws = each(c.draws), copies = each(c.copies), submissions = each(c.submissions);
  const double queries = each(c.queries), drains = each(c.drains), written = each(c.set_writes);
  take(c.set_reuses);
  REXLOG_INFO(
      "reLynch perf: {:.1f} frames a second | ms per frame: GPU {}, GPU thread's waits: for the game {:.1f}, throttle "
      "{:.1f}, registers {:.1f}, GPU {:.1f} | {} pipelines built in {:.0f} ms",
      seconds > 0 ? double(swaps) / seconds : 0.0, gpu_samples ? fmt::format("{:.1f}", gpu) : std::string("?"), idle,
      throttle, vblank, fence, pipelines, pipeline_ms);
  REXLOG_INFO(
      "reLynch perf: GPU thread's work, ms per frame: draws {:.1f} (bindings {:.1f}), copies {:.1f}, queries {:.1f}, "
      "recording {:.1f}, submits {:.1f}, swap {:.1f} | per frame: {:.0f} draws, {:.0f} copies, {:.1f} submits, {:.1f} "
      "queries, {:.0f} drains, {:.0f} texture sets",
      draw, bind, copy, query, record, submit, swap, draws, copies, submissions, queries, drains, written);
}

void PS5WindowedAppContext::RunMainLoop() {
  // every 10 s the log says how many pictures went to the screen, for telling a stall from a black picture
  auto next_report = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  // the guest clock (mftb) against real time, in the 10 s report: 50 MHz on a 360
  auto clock_real_start = std::chrono::steady_clock::now();
  uint64_t clock_guest_start = rex::chrono::Clock::QueryGuestTickCount();
  uint64_t faults_start = relynch_exception_count();
  REXLOG_INFO("reLynch: version {}, build {}", relynch_version, relynch_build_id);
  // main started the heap checks before the log file was open
  if (g_heapcheck_stack_ns) {
    REXLOG_INFO("reLynch: heap check on (a call stack takes {} us to record); damage goes to /data/relynch/heapcheck.txt",
                g_heapcheck_stack_ns / 1000.0);
  }
  while (!HasQuitFromUIThread()) {
    if (std::chrono::steady_clock::now() >= next_report) {
      next_report += std::chrono::seconds(10);
      REXLOG_INFO("reLynch: {} paints in the last 10 s", window_ ? window_->TakePaints() : 0u);
      {
        const auto real_now = std::chrono::steady_clock::now();
        const uint64_t guest_now = rex::chrono::Clock::QueryGuestTickCount();
        const double seconds = std::chrono::duration<double>(real_now - clock_real_start).count();
        REXLOG_INFO("reLynch: guest clock {:.2f} MHz (a 360's is 50)",
                    seconds > 0 ? double(guest_now - clock_guest_start) / seconds / 1e6 : 0.0);
        clock_real_start = real_now;
        clock_guest_start = guest_now;
        const uint64_t faults_now = relynch_exception_count();
        REXLOG_INFO("reLynch: {} memory faults handled in the last 10 s", faults_now - faults_start);
        faults_start = faults_now;
      }
      ReportPerf();
      uint64_t allocations, scans, checked, live, kept;
      if (relynch_heapcheck_stats(&allocations, &scans, &checked, &live, &kept)) {
        REXLOG_INFO("reLynch: heap check: {} allocations, {} live; {} scans, the last of {} blocks; {} MB kept back",
                    allocations, live, scans, checked, kept >> 20);
      }
    }
    {
      // wake for queued functions and paint requests; at the latest every frame, so a missed wake costs at most one
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait_for(lock, std::chrono::milliseconds(16), [this] { return wake_ || quit_; });
      wake_ = false;
    }
    ExecutePendingFunctionsFromUIThread();
    if (HasQuitFromUIThread()) break;
    if (window_) window_->PaintIfRequested();
  }
  // in case the loop ended some other way, so pending functions are not added pointlessly
  QuitFromUIThread();
}

std::unique_ptr<Window> Window::Create(WindowedAppContext& app_context, const std::string_view title,
                                       uint32_t desired_logical_width, uint32_t desired_logical_height) {
  return std::make_unique<PS5Window>(app_context, title, desired_logical_width ? desired_logical_width : OutputWidth(),
                                     desired_logical_height ? desired_logical_height : OutputHeight());
}

}  // namespace rex::ui

// reLynch: abort() from anywhere in the program (the heap finding a damaged block, std::terminate, an assert) writes
// /data/relynch/crash.txt first: the call stack as offsets in the linked program (look them up with llvm-symbolizer
// against build-ps5/link/llvm-pie.elf), the thread, and the heap's state. The heap may be damaged here, so nothing
// below allocates. The link wraps abort (build-ps5.sh).
extern "C" [[noreturn]] void __real_abort(void);
extern "C" int main(int argc, char** argv);

namespace {
struct Frames {
  uintptr_t pc[48];
  int count;
};
_Unwind_Reason_Code CollectFrame(struct _Unwind_Context* context, void* arg) {
  auto* f = static_cast<Frames*>(arg);
  if (f->count >= 48) return _URC_END_OF_STACK;
  f->pc[f->count++] = uintptr_t(_Unwind_GetIP(context));
  return _URC_NO_REASON;
}
}  // namespace

extern "C" [[noreturn]] void __wrap_abort(void) {
  static std::atomic<bool> once{false};
  if (!once.exchange(true)) {
    int fd = open("/data/relynch/crash.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
      char line[160];
      // the program's load address, from where main is now and where the link put it (the symbol list's address)
      int n = snprintf(line, sizeof line, "abort() called\nversion %s\nbuild %s\nmain at %p\nthread %p\n", relynch_version, relynch_build_id,
                       reinterpret_cast<void*>(&main), reinterpret_cast<void*>(pthread_self()));
      write(fd, line, size_t(n));
      Frames frames{};
      _Unwind_Backtrace(CollectFrame, &frames);
      for (int i = 0; i < frames.count; ++i) {
        n = snprintf(line, sizeof line, "  #%d 0x%llx\n", i, static_cast<unsigned long long>(frames.pc[i]));
        write(fd, line, size_t(n));
      }
      struct ps5_heap_stats heap{};
      ps5_heap_stats(&heap);
      n = snprintf(line, sizeof line, "heap: %zu MB mapped, peak %zu MB, %u segments, %u arenas, %llu libc fallbacks\n",
                   heap.mapped_bytes >> 20, heap.peak_bytes >> 20, heap.segments, heap.arenas,
                   static_cast<unsigned long long>(heap.libc_fallbacks));
      write(fd, line, size_t(n));
      close(fd);
    }
    // with the heap checks built in: one more scan, written to /data/relynch/heapcheck.txt when it finds damage
    relynch_heapcheck_scan();
  }
  __real_abort();
}

// Where the game is: extracted into kGameDir, or else the disc image (.iso) copied to /data/relynch or into kGameDir,
// which the app plays from directly. Empty: neither is there.
static std::string FindGame() {
  if (access((std::string(kGameDir) + "/default.xex").c_str(), F_OK) == 0) return kGameDir;
  for (const char* folder : {kDataDir, kGameDir}) {
    DIR* dir = opendir(folder);
    if (!dir) continue;
    std::string found;
    while (const dirent* entry = readdir(dir)) {
      const size_t length = strlen(entry->d_name);
      // not the hidden files a Mac leaves ("._kl2.iso")
      if (length > 4 && entry->d_name[0] != '.' && strcasecmp(entry->d_name + length - 4, ".iso") == 0) {
        found = std::string(folder) + "/" + entry->d_name;
        break;
      }
    }
    closedir(dir);
    if (!found.empty()) return found;
  }
  return {};
}

// For a start that failed: says why, again every 30 s, until the user closes the app. Leaving main instead ends in the
// console's error screen (a crash while half of the app is taken down), which hides the reason.
[[noreturn]] static void StopHere(const char* text) {
  rex::ShutdownLogging();
  sceSystemServiceHideSplashScreen();
  for (;;) {
    relynch_notify(text);
    sleep(30);
  }
}

extern "C" int main(int argc, char** argv) {
  mkdir(kDataDir, 0777);
  mkdir(kUserDir, 0777);
  // the app's own folders, before any setting the player put in kl2.toml (it may still change them)
  setenv("HOME", kDataDir, 1);
  const std::string game = FindGame();
  std::vector<std::string> args_storage = {argc > 0 && argv[0] ? argv[0] : "relynch",
                                           "--game_data_root=" + (game.empty() ? std::string(kGameDir) : game),
                                           std::string("--user_data_root=") + kUserDir,
                                           std::string("--log_file=") + kLogFile,
                                           // written out every second, so a stall or crash leaves the last lines
                                           std::string("--log_flush_interval=1"),
                                           // shaders compile on the GPU thread when first needed (a hitch, then the
                                           // pipeline cache has them): in the background, frames that need one are
                                           // dropped, and on the PS5 they stayed dropped (a frozen picture).
                                           // kl2.toml can still turn it back on.
                                           std::string("--async_shader_compilation=false"),
                                           // the game draws its scenes at 1024x600 and its menus at 1280x720, as
                                           // on the 360, until its speed on the PS5 is known. kl2.toml can raise it
                                           // (resolution_scale = 2 or 3; 3 is a 4K picture).
                                           std::string("--resolution_scale=1")};
  for (int i = 1; i < argc; ++i) args_storage.emplace_back(argv[i]);
  std::vector<char*> args;
  for (auto& a : args_storage) args.push_back(a.data());
  args.push_back(nullptr);

  auto remaining = rex::cvar::Init(int(args.size() - 1), args.data());
  rex::cvar::ApplyEnvironment();
  rex::InitLoggingEarly();
  REXLOG_INFO("reLynch {}: starting (game in {}, saves and settings in {})", relynch_version,
              game.empty() ? "no place yet" : game, kUserDir);
  {
    uint64_t allocations, scans, checked, live, kept;
    if (relynch_heapcheck_stats(&allocations, &scans, &checked, &live, &kept)) {
      unlink("/data/relynch/heapcheck.txt");  // a report from an earlier run would mislead
      g_heapcheck_stack_ns = relynch_heapcheck_start();
      if (!g_heapcheck_stack_ns) g_heapcheck_stack_ns = 1;
    }
  }

  if (game.empty()) {
    REXLOG_ERROR("reLynch: no disc image (.iso) in {} and no {}/default.xex", kDataDir, kGameDir);
    StopHere("reLynch needs your Kane & Lynch 2 disc image. Close it, copy the .iso to /data/relynch and start it "
             "again.");
  }

  int result;
  {
    rex::ui::PS5WindowedAppContext app_context;
    std::unique_ptr<rex::ui::WindowedApp> app = rex::ui::GetWindowedAppCreator()(app_context);

    const auto& option_names = app->GetPositionalOptions();
    std::map<std::string, std::string> parsed;
    size_t count = std::min(remaining.size(), option_names.size());
    for (size_t i = 0; i < count; ++i) parsed[option_names[i]] = remaining[i];
    app->SetParsedArguments(std::move(parsed));

    if (app->OnInitialize()) {
      app_context.RunMainLoop();
      result = EXIT_SUCCESS;
    } else {
      REXLOG_ERROR("reLynch: the app failed to start (see the lines above)");
      StopHere("reLynch couldn't start. /data/relynch/log.txt says why. Close it from the home screen.");
    }
    app->InvokeOnDestroy();
  }
  rex::ShutdownLogging();
  return result;
}
