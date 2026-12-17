#pragma once

namespace mc::tasks {

void audio_task(void* argument);
void vib_task(void* argument);
void temp_task(void* argument);
void decision_task(void* argument);
void storage_task(void* argument);
void net_task(void* argument);

}  // namespace mc::tasks
