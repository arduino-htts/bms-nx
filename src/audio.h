// SDL audio output + a tiny voice mixer.
//
// The song clock comes from the audio device: the callback counts the frames it
// has produced, and the playfield reads its position from there, so notes move
// on the audio timeline instead of on wall-clock time.
#pragma once

#include <cstddef>

#include "wav.h"

namespace audio {

bool init();
void shutdown();

// Milliseconds of audio rendered so far (monotonic for the session).
double positionMs();

// Starts one-shot playback of `sample`. The sample must stay alive (and at a
// stable address) for as long as it may play; SoundBank in the play screen owns
// them.
// `background` marks long BGM samples, which are protected from being
// stolen by short note keysounds.
// `tag` identifies the key sound (the #WAV id). A trigger reusing a tag that is
// still playing cuts that instance first; -1 disables the behaviour.
void trigger(const wav::Sample* sample, float gain = 1.0f, bool background = false, int tag = -1);

// Diagnostics: how many triggers have been accepted, and how many voices are
// sounding right now. A silent run can be diagnosed from a log.
unsigned long triggerCount();
int activeVoices();

void setMasterVolume(float v);
void stopAll();
int activeVoices();
int droppedTriggers();

}  // namespace audio
