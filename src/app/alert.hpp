#pragma once

namespace mc::app {

// LED, buzzer and BOOT button. Works without any network.
//   LED: on = alarm, 1 Hz blink = learning, short flash every 3 s = not
//   learned yet, off = monitoring and healthy.
//   Buzzer: three beeps when the alarm is raised, then one per minute.
//   Button: hold 3-10 s to start (or cancel) learning; hold > 10 s to forget
//   Wi-Fi and the admin password and reboot (the model is kept).
bool start_alerts(bool buzzer_enabled);
void set_buzzer_enabled(bool enabled);

}  // namespace mc::app
