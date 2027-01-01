// reLynch: the game's script coroutines, on host fibers.
//
// A level's scripts run as coroutines built from setjmp, longjmp and a copy of the stack. The scheduler (the loop at
// 0x825B893C) calls setjmp on a global buffer (0x83066070) and starts a script with a call (0x825B8F40). When a script
// waits (0x825B9090) it calls setjmp on its own buffer, copies its part of the guest stack to the heap and longjmps to
// the scheduler, which has left the script's frames behind. To go on with it, the scheduler copies the stack back and
// longjmps into those frames (0x825B8B80).
//
// The guest's side of that works as it is, but the recompiled functions also have frames on the host's stack, and a
// longjmp into host frames that are gone is a crash (the first level's load ended in one). So each script gets a host
// fiber: waiting and going on are fiber switches, and each longjmp then happens on the stack its setjmp was called on.

#include "generated/kl2_init.h"

#include <rex/logging.h>
#include <rex/thread/fiber.h>

#include <csetjmp>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace {
using rex::thread::Fiber;

constexpr uint32_t kSchedulerBuffer = 0x83066070;
constexpr size_t kFiberStack = 1024 * 1024;

struct Script {
  Fiber* fiber = nullptr;
  Fiber* back = nullptr;      // the scheduler's side, while the script runs
  PPCContext* ctx = nullptr;  // what the script starts with
  uint8_t* base = nullptr;
  uint32_t buffer = 0;        // the script's own jump buffer, at script + 0xC
  int resume_value = 0;
  bool restart = false;       // its frames are to be dropped for another script
  bool done = false;
  jmp_buf top;
};

thread_local Script* current = nullptr;
thread_local std::unordered_map<uint32_t, Script*> waiting;  // by their jump buffer
thread_local std::vector<Script*> idle;                      // fibers of scripts that have ended

// a fiber's whole life: one script after another
void FiberMain(void* arg) {
  auto* s = static_cast<Script*>(arg);
  for (;;) {
    if (REX_SETJMP(s->top) == 0) __imp__sub_825B8F40(*s->ctx, s->base);
    // here after the script's end, or to drop a script that waited when its buffer went to a new one
    if (s->restart) {
      s->restart = false;
      continue;
    }
    s->done = true;
    Fiber::SwitchTo(s->back);
    s->restart = false;
  }
}

// runs a script until it waits or ends, then goes back to the scheduler's setjmp as the script itself would have
[[noreturn]] void Run(Script* s) {
  s->back = Fiber::Current();
  s->done = false;
  Script* const outer = current;  // a script that runs the scheduler itself
  current = s;
  Fiber::SwitchTo(s->fiber);
  current = outer;
  if (s->done) {
    waiting.erase(s->buffer);
    idle.push_back(s);
  }
  ppc_longjmp(kSchedulerBuffer, 1);
}
}  // namespace

// a script starts (r3 = the script)
void sub_825B8F40(PPCContext& ctx, uint8_t* base) {
  if (!Fiber::Current()) Fiber::ConvertCurrentThread();
  const uint32_t buffer = REX_LOAD_U32(ctx.r3.u32 + 0xC);
  Script* s;
  if (auto it = waiting.find(buffer); it != waiting.end()) {
    s = it->second;  // the script that had this buffer was deleted while it waited
    s->restart = true;
  } else if (!idle.empty()) {
    s = idle.back();
    idle.pop_back();
  } else {
    s = new Script();
    s->fiber = Fiber::Create(kFiberStack, FiberMain, s);
    REXLOG_INFO("scripts: {} fibers", waiting.size() + 1);
  }
  waiting[buffer] = s;
  s->buffer = buffer;
  s->ctx = &ctx;
  s->base = base;
  Run(s);
}

// 0x825B9148, in place of a waiting script's longjmp to the scheduler
void kl2_script_wait() {
  Script* s = current;
  Fiber::SwitchTo(s->back);
  if (s->restart) REX_LONGJMP(s->top, 1);
  ppc_longjmp(s->buffer, s->resume_value);
}

// 0x825B9088, in place of an ending script's longjmp to the scheduler
void kl2_script_end() { REX_LONGJMP(current->top, 1); }

// 0x825B8B80, in place of the scheduler's longjmp into a waiting script (r3 = its buffer, r4 = the value)
void kl2_script_resume(PPCRegister& r3, PPCRegister& r4) {
  auto it = waiting.find(r3.u32);
  if (it == waiting.end()) {
    REXLOG_ERROR("scripts: no script waits at {:08X}", r3.u32);
    ppc_longjmp(r3.u32, r4.s32);
  }
  it->second->resume_value = r4.s32;
  Run(it->second);
}
