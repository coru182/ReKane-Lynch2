// reLynch: the game's Direct3D never gives up on the GPU.
//
// Its wait for the GPU (0x82674CB0) calls the GPU hung after 5 seconds without a fence passed, and then sets bits in
// the device (+0x2ABD) that nothing clears: nothing is drawn again, and the game goes on behind a frozen picture. Here
// a GPU that is 5 seconds late is most likely compiling shaders, so the wait goes on, with a line in the log.

#include "generated/kl2_init.h"

#include <rex/logging.h>

// 0x82674D64, where 5 seconds have passed: true goes to 0x82674D74, which starts the 5 seconds again
bool kl2_gpu_late() {
  REXLOG_WARN("the GPU has passed no fence in 5 s; the game goes on waiting for it");
  return true;
}
