#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>

#include "video_assembler.h"

namespace rp {

// Notices when packets start to queue up somewhere on the way, which happens
// well before they get lost, and decides what to tell the console. It knows
// only about lost packets: it answers a few per cent of them by sending a
// fifth less every second, and by adding more spare data the more there are.
// So on a full line it hears of just enough of them to slow down.
class LineWatch {
public:
    // Every report: how long the last answer took or has been due, in ms, and
    // the packets that came and got lost since the report before, and what the
    // console allows itself by now, in kbit/s.
    void update(double roundTrip, uint64_t came, uint64_t lost, unsigned target, Clock::time_point now);

    // The most the console should use from now on, in kbit/s; 0 for whatever it was
    // told at the start. It comes down by a fifth a second, and not up again soon.
    void limit(unsigned kbps) { limit_ = kbps; }
    // Close to the least that will do, most of what's missing the console left out
    // itself, for want of room. Told of it, it would take the line for a bad one,
    // allow itself even less, and leave out more.
    void keepLossesQuiet(bool quiet) { quiet_ = quiet; }

    uint64_t lostToReport() const { return report_; }
    double queue() const { return queue_; }  // ms spent waiting on the way
    bool full() const { return full_; }

private:
    struct Trip { Clock::time_point at; double ms; };
    std::deque<Trip> trips_;
    double queue_ = 0;
    uint64_t report_ = 0;
    unsigned limit_ = 0;
    bool quiet_ = false;
    bool full_ = false;
};

}  // namespace rp
