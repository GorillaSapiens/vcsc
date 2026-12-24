#pragma once

#include <cstdint>

// RIOT 6532 interval timer (INTIM and bit 7 of TIMINT). Bus timestamps are
// CPU cycles, including any time spent halted by TIA WSYNC.
class RiotTimer {
public:
   bool active() const { return active_; }

   void load(uint64_t cycle, uint16_t divider, uint8_t value) {
      advance(cycle);
      active_ = true;
      cycle_ = cycle;
      divider_ = divider;
      subcycle_ = divider - 1;
      value_ = value;
      if (!wrapped_) interrupt_ = false;
   }

   bool interrupt(uint64_t cycle) {
      advance(cycle);
      return interrupt_;
   }

   uint8_t read(uint64_t cycle) {
      advance(cycle);
      if (!wrapped_) interrupt_ = false;
      return value_;
   }

private:
   void advance(uint64_t cycle) {
      if (!active_ || cycle == cycle_) return;
      uint64_t elapsed = cycle - cycle_;
      cycle_ = cycle;
      const uint64_t prescaled = elapsed + subcycle_;
      const uint64_t ticks = prescaled / divider_;
      subcycle_ = prescaled % divider_;
      wrapped_ = false;

      if (!interrupt_) {
         if (ticks <= value_) {
            value_ -= ticks;
            return;
         }
         // The first decrement is one cycle after the write, not one
         // prescaler interval later. Zero lasts one full interval.
         elapsed = prescaled - (uint64_t(value_) + 1) * divider_;
         value_ = 0xff;
         interrupt_ = true;
      }
      // After underflow INTIM decrements on every cycle until its flag is
      // cleared. A read on the wrap cycle itself cannot clear the flag.
      value_ = static_cast<uint8_t>(value_ - elapsed);
      wrapped_ = value_ == 0xff;
   }

   uint64_t cycle_ = 0;
   uint16_t divider_ = 1;
   uint16_t subcycle_ = 0;
   uint8_t value_ = 0;
   bool active_ = false;
   bool interrupt_ = false;
   bool wrapped_ = false;
};
