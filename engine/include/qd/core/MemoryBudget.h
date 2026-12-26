#pragma once
// Draft Core engine (EffectDraft Suite) - how much memory pictures may be kept in, on this computer.
//
// Everything kept only to save work later - rendered frames, blocks waiting to be used again, frames made ahead of the
// playhead - is counted against one figure for the whole program, whatever the number of render threads. The figure is
// a share of the installed memory, and gives way when the computer itself runs short: other programs need room too.
#include <cstddef>
#include <cstdint>

namespace qd::memory {

// A thirty-second of the installed memory, between 192 MB and 2 GB. Pure, so every size of computer is tested.
uint64_t pictureBudgetFor(uint64_t installedBytes);
// What may be kept right now, given what is kept already: the budget, less whatever the computer is short of. A tenth
// of its memory (at least 512 MB) is left free for the rest.
uint64_t pictureLimitFor(uint64_t installedBytes, uint64_t availableBytes, uint64_t keptBytes);
// Blocks of released pictures kept for the next one: a thirty-second, between 64 MB and 512 MB.
uint64_t recycledLimitFor(uint64_t installedBytes);

// What the person leaves to these programs, of the memory that is installed (Preferences > Memory). The figures above are
// for a program that may use eleven sixteenths of it; more or less than that moves them all by as much. 0: not said.
void setShare(uint64_t bytes);
uint64_t machineBytes();  // the installed memory the figures are reckoned from, with that taken into account

uint64_t pictureBudget();                    // of this computer
uint64_t pictureLimit(uint64_t keptBytes);   // of this computer, now (looked up at most four times a second)
// Tests and the preferences may set the budget; 0 goes back to the computer's own.
void setPictureBudget(uint64_t bytes);
// How many pictures of this size may wait between two steps of a job: as many as asked for, fewer when they are large
// for this computer (a sixteenth of its memory holds them), never less than `least`.
size_t picturesThatFit(uint64_t bytesEach, size_t wanted, size_t least);

} // namespace qd::memory
