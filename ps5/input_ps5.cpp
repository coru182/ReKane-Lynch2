// reLynch: up to four DualSenses through libScePad, as the 360's controllers 1-4, for Kane & Lynch 2's split-screen
// co-op. Controller 1 is the user who started the app; every other PS5 user (or guest) signed in on the console gets
// the next free controller, also when they sign in while the game runs (the sign-in list is read again every
// second). A user who signs out frees their controller. The pad data prefix and button bits follow reKing's
// ps5/input_ps5.cpp (from reUndr's input_ps5.c, MIT, bystritskiy). ReXGlue's default input system takes this driver
// in place of SDL's gamepads on the PS5 (patches/rexglue-ps5.patch).
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>

#include <rex/input/input.h>
#include <rex/input/input_driver.h>
#include <rex/logging.h>

extern "C" {
int scePadInit(void);
int scePadOpen(int user, int type, int index, const void* param);
int scePadGetHandle(int user, int type, int index);
int scePadReadState(int handle, void* data);
int scePadSetVibration(int handle, const void* motors);
int scePadSetVibrationMode(int handle, int mode);
int scePadClose(int handle);
int sceUserServiceInitialize(const void* param);
int sceUserServiceGetInitialUser(int* user);
struct SceUserServiceLoginUserIdList {
  int user[4];  // -1 where no one is signed in
};
int sceUserServiceGetLoginUserIdList(SceUserServiceLoginUserIdList* list);
}

namespace rex::input::ps5 {

namespace {
// the public prefix of libScePad's state, padded to well past its real size
struct PadData {
  uint32_t buttons;
  uint8_t lx, ly, rx, ry, l2, r2;
  uint8_t reserved[66];
  uint8_t connected;
  uint8_t tail[179];
};
static_assert(offsetof(PadData, connected) == 76, "libScePad connected ABI");

constexpr uint32_t kL3 = 0x2, kR3 = 0x4, kOptions = 0x8, kUp = 0x10, kRight = 0x20, kDown = 0x40, kLeft = 0x80,
                   kL1 = 0x400, kR1 = 0x800, kTriangle = 0x1000, kCircle = 0x2000, kCross = 0x4000,
                   kSquare = 0x8000, kTouchpad = 0x100000;

// DualSense button → Xbox 360 button (Cross is A, Circle B, Square X, Triangle Y; Options is Start, the touchpad
// Back)
constexpr struct {
  uint32_t ps5;
  uint16_t xbox;
} kButtons[] = {
    {kUp, X_INPUT_GAMEPAD_DPAD_UP},       {kDown, X_INPUT_GAMEPAD_DPAD_DOWN},
    {kLeft, X_INPUT_GAMEPAD_DPAD_LEFT},   {kRight, X_INPUT_GAMEPAD_DPAD_RIGHT},
    {kOptions, X_INPUT_GAMEPAD_START},    {kTouchpad, X_INPUT_GAMEPAD_BACK},
    {kL3, X_INPUT_GAMEPAD_LEFT_THUMB},    {kR3, X_INPUT_GAMEPAD_RIGHT_THUMB},
    {kL1, X_INPUT_GAMEPAD_LEFT_SHOULDER}, {kR1, X_INPUT_GAMEPAD_RIGHT_SHOULDER},
    {kCross, X_INPUT_GAMEPAD_A},          {kCircle, X_INPUT_GAMEPAD_B},
    {kSquare, X_INPUT_GAMEPAD_X},         {kTriangle, X_INPUT_GAMEPAD_Y},
};

// a libScePad stick (0-255, 128 centred, y down) as XInput's: -32768..32767, y up when `flip`
int16_t Axis(uint8_t v, bool flip) {
  int d = int(v) - 128;
  int a = d >= 0 ? d * 32767 / 127 : d * 256;
  if (flip) a = a == -32768 ? 32767 : -a;
  return int16_t(a);
}
}  // namespace

class Ps5InputDriver final : public InputDriver {
 public:
  static constexpr uint32_t kSlots = 4;  // the 360's four controllers
  static constexpr int kNoUser = -1;

  Ps5InputDriver() : InputDriver(nullptr, 0) {}

  X_STATUS Setup() override {
    sceUserServiceInitialize(nullptr);  // already done is fine
    int rc = scePadInit();
    if (rc < 0) REXLOG_WARN("input: scePadInit {:08X}", uint32_t(rc));
    int user = kNoUser;
    sceUserServiceGetInitialUser(&user);
    std::lock_guard<std::mutex> lock(lock_);
    // controller 1 is the user who started the app, whatever their place in the sign-in list
    if (user != kNoUser && !Open(0, user)) {
      REXLOG_ERROR("input: no controller for user {:X}", uint32_t(user));
      return X_STATUS_UNSUCCESSFUL;
    }
    Refresh(true);
    return X_STATUS_SUCCESS;
  }

  X_RESULT GetCapabilities(uint32_t user_index, uint32_t, X_INPUT_CAPABILITIES* out_caps) override {
    if (!Connected(user_index)) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (out_caps) {
      std::memset(out_caps, 0, sizeof(*out_caps));
      out_caps->type = 0x01;      // XINPUT_DEVTYPE_GAMEPAD
      out_caps->sub_type = 0x01;  // XINPUT_DEVSUBTYPE_GAMEPAD
      out_caps->gamepad.buttons = 0xFFFF;
      out_caps->gamepad.left_trigger = 0xFF;
      out_caps->gamepad.right_trigger = 0xFF;
      out_caps->gamepad.thumb_lx = int16_t(0x7FFF);
      out_caps->gamepad.thumb_ly = int16_t(0x7FFF);
      out_caps->gamepad.thumb_rx = int16_t(0x7FFF);
      out_caps->gamepad.thumb_ry = int16_t(0x7FFF);
      out_caps->vibration.left_motor_speed = 0xFFFF;
      out_caps->vibration.right_motor_speed = 0xFFFF;
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT GetState(uint32_t user_index, X_INPUT_STATE* out_state) override {
    if (user_index >= kSlots) return X_ERROR_DEVICE_NOT_CONNECTED;
    PadData d;
    std::memset(&d, 0, sizeof d);
    std::lock_guard<std::mutex> lock(lock_);
    Refresh(false);
    Slot& slot = slots_[user_index];
    if (slot.handle < 0) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (scePadReadState(slot.handle, &d) < 0 || !d.connected) return X_ERROR_DEVICE_NOT_CONNECTED;
    uint16_t buttons = 0;
    for (const auto& b : kButtons) {
      if (d.buttons & b.ps5) buttons |= b.xbox;
    }
    if (out_state) {
      // XInput's packet number changes only when the input does
      if (std::memcmp(&d, &slot.last, offsetof(PadData, reserved)) != 0) {
        std::memcpy(&slot.last, &d, offsetof(PadData, reserved));
        slot.packet++;
      }
      out_state->packet_number = slot.packet;
      out_state->gamepad.buttons = buttons;
      out_state->gamepad.left_trigger = d.l2;
      out_state->gamepad.right_trigger = d.r2;
      out_state->gamepad.thumb_lx = Axis(d.lx, false);
      out_state->gamepad.thumb_ly = Axis(d.ly, true);
      out_state->gamepad.thumb_rx = Axis(d.rx, false);
      out_state->gamepad.thumb_ry = Axis(d.ry, true);
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT SetState(uint32_t user_index, X_INPUT_VIBRATION* vibration) override {
    if (user_index >= kSlots) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard<std::mutex> lock(lock_);
    const int handle = slots_[user_index].handle;
    if (handle < 0) return X_ERROR_DEVICE_NOT_CONNECTED;
    if (vibration) {
      const uint8_t motors[2] = {uint8_t(uint16_t(vibration->left_motor_speed) >> 8),
                                 uint8_t(uint16_t(vibration->right_motor_speed) >> 8)};
      scePadSetVibration(handle, motors);
    }
    return X_ERROR_SUCCESS;
  }

  X_RESULT GetKeystroke(uint32_t user_index, uint32_t, X_INPUT_KEYSTROKE*) override {
    return Connected(user_index) ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
  }

 private:
  struct Slot {
    int user = kNoUser;
    int handle = -1;
    PadData last{};
    uint32_t packet = 0;
  };

  bool Connected(uint32_t user_index) {
    if (user_index >= kSlots) return false;
    std::lock_guard<std::mutex> lock(lock_);
    Refresh(false);
    return slots_[user_index].handle >= 0;
  }

  // a user's controller into a slot (lock held); a failure is logged once per user, not at every refresh
  bool Open(uint32_t index, int user) {
    int handle = scePadOpen(user, 0, 0, nullptr);
    if (handle < 0) handle = scePadGetHandle(user, 0, 0);  // already open (the system's own handle)
    if (handle < 0) {
      if (user != last_failed_user_)
        REXLOG_WARN("input: no controller for user {:X} yet ({:08X})", uint32_t(user), uint32_t(handle));
      last_failed_user_ = user;
      return false;
    }
    scePadSetVibrationMode(handle, 2);
    slots_[index] = Slot{};
    slots_[index].user = user;
    slots_[index].handle = handle;
    REXLOG_INFO("input: DualSense of user {:X} as controller {}", uint32_t(user), index + 1);
    return true;
  }

  // the console's sign-in list, read at most once a second (lock held): users who signed out free their controller,
  // users who signed in take the first free one. The game sees a controller appear or disappear, as on the 360.
  void Refresh(bool now) {
    const auto t = std::chrono::steady_clock::now();
    if (!now && t - last_refresh_ < std::chrono::seconds(1)) return;
    last_refresh_ = t;
    SceUserServiceLoginUserIdList list;
    for (int& u : list.user) u = kNoUser;
    if (sceUserServiceGetLoginUserIdList(&list) < 0) return;
    auto signed_in = [&](int user) {
      for (int u : list.user)
        if (u == user) return true;
      return false;
    };
    for (uint32_t i = 0; i < kSlots; ++i) {
      Slot& slot = slots_[i];
      if (slot.user != kNoUser && !signed_in(slot.user)) {
        REXLOG_INFO("input: user {:X} signed out; controller {} is free", uint32_t(slot.user), i + 1);
        // the system's own handle (from scePadGetHandle) closes too; the user is gone either way
        scePadClose(slot.handle);
        slot = Slot{};
      }
    }
    for (int user : list.user) {
      if (user == kNoUser) continue;
      bool assigned = false;
      for (const Slot& slot : slots_) assigned |= slot.user == user;
      if (assigned) continue;
      for (uint32_t i = 0; i < kSlots; ++i) {
        if (slots_[i].user != kNoUser) continue;
        // a user who signed in without a controller yet is tried again at the next refresh
        Open(i, user);
        break;
      }
    }
  }

  std::mutex lock_;
  Slot slots_[kSlots];
  std::chrono::steady_clock::time_point last_refresh_{};
  int last_failed_user_ = kNoUser;
};

// called by ReXGlue's CreateDefaultInputSystem on the PS5
std::unique_ptr<InputDriver> CreatePs5InputDriver() {
  return std::make_unique<Ps5InputDriver>();
}

}  // namespace rex::input::ps5
