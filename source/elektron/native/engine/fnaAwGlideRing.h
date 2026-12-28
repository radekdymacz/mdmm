// Glide ring: the write cursor and the read lag of a delay line whose length a knob can move (M46).
// Upstream Airwindows changes a ring's length by moving its wrap point, which jumps the read position and clicks. Here the lag glides toward the new
// length a quarter of a tick per tick (a short pitch bend of what the line holds, no step), and it reads exactly like upstream when the lag is still.
// A write goes to slot w (write the value, then advance); read() gives the value written `lag` writes ago, counted from the last write. Written fresh for this product.
#pragma once

#include <cmath>

namespace fna
{
    namespace mix
    {
        struct GlideRing
        {
            static constexpr double glideStep = 0.25;   // ticks of lag per tick

            int cap = 1, w = 0, target = 0;
            double lag = 0.0;
            bool still = true, fast = true, pendingZero = false, readZero = false;   // upstream's first read of a zero-length ring after a reset is a silent slot; kept so the port stays equal

            void setTarget(const int t) { target = t < 0 ? 0 : (t > cap - 2 ? cap - 2 : t); still = lag == double(target); fast = still && !readZero && !pendingZero; }
            void snap() { lag = double(target); still = true; fast = !readZero && !pendingZero; }
            void clear() { w = 0; pendingZero = target == 0; readZero = false; snap(); fast = still && !pendingZero; }
            [[nodiscard]] bool gliding() const { return !still; }
            void advance()
            {
                if(++w >= cap) w = 0;
                if(!fast) advanceSlow();
            }
            void advanceSlow()
            {
                readZero = pendingZero; pendingZero = false;
                if(!still)
                {
                    const double d = double(target) - lag;
                    lag += d > glideStep ? glideStep : (d < -glideStep ? -glideStep : d);
                    still = lag == double(target);
                }
                fast = still && !readZero;
            }
            // The slot a still ring reads (both channels of a line share it); valid when `fast`.
            [[nodiscard]] int slot() const { const int i = w - 1 - target; return i < 0 ? i + cap : i; }
            [[nodiscard]] double read(const double* buf) const
            {
                if(fast)
                {
                    int i = w - 1 - target; if(i < 0) i += cap;
                    return buf[i];
                }
                if(readZero) return 0.0;
                const double pos = double(w - 1) - lag;
                const double fl = std::floor(pos);
                const double frac = pos - fl;
                int i0 = int(fl); while(i0 < 0) i0 += cap;
                int i1 = i0 + 1; if(i1 >= cap) i1 -= cap;
                return buf[i0] * (1.0 - frac) + buf[i1] * frac;
            }
        };
    }
}
