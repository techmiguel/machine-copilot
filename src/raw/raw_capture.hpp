#pragma once

namespace mc::raw_capture {

// Entry point for the MC_RAW_MODE firmware: waits for text commands on the
// USB Serial/JTAG port and streams binary blocks while a capture is active.
void run();

}  // namespace mc::raw_capture
