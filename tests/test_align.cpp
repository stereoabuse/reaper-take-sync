// Synthetic test: a close-mic "Reaper take" and a long "room recorder" file that contains the
// same performance at a known offset, with room delay, reflections, clock drift, other songs
// and a second (decoy) take of the same song.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "align.h"

namespace {

struct Partial {
  double freq, tau, weight;
};

const std::vector<Partial> KINDS[3] = {
    {{55, 0.25, 1.0}, {110, 0.12, 0.5}, {2800, 0.01, 0.3}},
    {{190, 0.08, 0.6}, {1800, 0.05, 0.4}, {4300, 0.04, 0.4}, {6700, 0.03, 0.3}},
    {{7100, 0.02, 0.3}, {9400, 0.015, 0.3}, {10800, 0.01, 0.2}},
};

struct Hit {
  double t, amp, phase;
  int kind;
};

struct Performance {
  std::vector<Hit> hits;

  double value(double t, bool room) const {
    double out = room ? 0.4 * direct(t - 0.0113, true) + 0.25 * direct(t - 0.0271, true) : 0;
    return out + direct(t, room);
  }

  double direct(double t, bool room) const {
    auto it = std::upper_bound(hits.begin(), hits.end(), t, [](double v, const Hit& h) { return v < h.t; });
    double s = 0;
    while (it != hits.begin()) {
      --it;
      const double dt = t - it->t;
      if (dt > 1.2) break;
      int p = 0;
      for (const auto& part : KINDS[it->kind]) {
        const double w = room ? part.weight * (0.6 + 0.4 * std::cos(3.0 * p)) : part.weight;
        s += it->amp * w * std::exp(-dt / part.tau) * std::sin(2 * M_PI * part.freq * dt + it->phase + p);
        p++;
      }
    }
    return s;
  }
};

Performance makePerformance(unsigned seed, double start, double dur, double bpm, double jitter) {
  std::mt19937 rng(seed);
  std::uniform_real_distribution<double> u(0, 1);
  std::mt19937 pattern(seed / 10);  // same seed / 10 => same song pattern, different human timing
  Performance p;
  const double step = 60.0 / bpm / 2;
  for (double t = 0; t < dur; t += step) {
    const int beat = int(std::round(t / step));
    const double j = (u(rng) - 0.5) * 2 * jitter;
    const double pv = std::uniform_real_distribution<double>(0, 1)(pattern);
    p.hits.push_back({start + t + j, 0.6 + 0.4 * u(rng), u(rng) * 6.28, 2});
    if (beat % 4 == 0 || pv < 0.25) p.hits.push_back({start + t + j, 0.5 + 0.5 * u(rng), u(rng) * 6.28, 0});
    if (beat % 4 == 2 || pv > 0.9) p.hits.push_back({start + t + j, 0.5 + 0.5 * u(rng), u(rng) * 6.28, 1});
  }
  std::sort(p.hits.begin(), p.hits.end(), [](const Hit& a, const Hit& b) { return a.t < b.t; });
  return p;
}

double noise(double t, unsigned salt) {
  uint64_t x = uint64_t(std::llround(t * 96000.0)) * 0x9E3779B97F4A7C15ull ^ salt;
  x ^= x >> 31;
  x *= 0xBF58476D1CE4E5B9ull;
  x ^= x >> 29;
  return double(x & 0xFFFF) / 32768.0 - 1.0;
}

struct Song {
  Performance perf;
  double refLen, preRoll, longStart;  // long recording time for reference time 0 (before room delay)
};

constexpr double ROOM_DELAY = 0.0042;
constexpr double DRIFT = 1 + 35e-6;
constexpr double LONG_LEN = 900;

class RefReader : public takesync::Reader {
 public:
  explicit RefReader(const Song& s) : s_(s) {}
  double nativeRate() override { return 48000; }
  double length() override { return s_.refLen; }
  void read(double t0, double rate, int n, float* out) override {
    for (int i = 0; i < n; i++) {
      const double t = t0 + i / rate;
      out[i] = (t < 0 || t >= s_.refLen) ? 0 : float(0.5 * s_.perf.value(t - s_.preRoll, false) + 0.001 * noise(t, 1));
    }
  }

 private:
  const Song& s_;
};

class LongReader : public takesync::Reader {
 public:
  LongReader(const std::vector<Song>& songs, const std::vector<Performance>& other) : songs_(songs), other_(other) {}
  double nativeRate() override { return 44100; }
  double length() override { return LONG_LEN; }
  void read(double t0, double rate, int n, float* out) override {
    for (int i = 0; i < n; i++) {
      const double th = t0 + i / rate;
      if (th < 0 || th >= LONG_LEN) {
        out[i] = 0;
        continue;
      }
      double v = 0.003 * noise(th, 2);
      for (const auto& s : songs_) v += s.perf.value((th - s.longStart - ROOM_DELAY) / DRIFT - s.preRoll, true);
      for (const auto& p : other_) v += p.value(th, true);
      out[i] = float(0.2 * v);
    }
  }

 private:
  const std::vector<Song>& songs_;
  const std::vector<Performance>& other_;
};

}  // namespace

int main() {
  // Songs we kept in Reaper (seed/10 picks the pattern).
  std::vector<Song> kept = {
      {makePerformance(101, 0, 90, 150, 0.004), 94, 2.0, 512.3456},
      {makePerformance(201, 0, 60, 120, 0.004), 63, 1.5, 30.25},
  };
  // Everything else in the long recording: a decoy take of song 1, and other songs.
  std::vector<Performance> other = {
      makePerformance(107, 300.0, 90, 150, 0.012),
      makePerformance(301, 120.0, 150, 170, 0.004),
      makePerformance(401, 650.0, 200, 140, 0.004),
  };
  LongReader longRec(kept, other);
  takesync::Aligner aligner(longRec, 120);

  int failures = 0;
  for (size_t i = 0; i < kept.size(); i++) {
    RefReader ref(kept[i]);
    const takesync::Match m = aligner.align(ref);
    const double want = kept[i].longStart + ROOM_DELAY;
    const double errMs = (m.offset - want) * 1000;
    const double rateErr = m.rate - DRIFT;
    const bool ok = std::abs(errMs) < 0.1 && std::abs(rateErr) < 5e-6 && !m.ambiguous();
    std::printf("song %zu: offset %.6f (want %.6f, err %+.3f ms) rate %.7f (want %.7f) score %.2f second %.2f@%.1f fine %d %s\n",
                i + 1, m.offset, want, errMs, m.rate, DRIFT, m.score, m.secondScore, m.secondOffset, m.finePoints,
                ok ? "PASS" : "FAIL");
    failures += !ok;
  }
  return failures;
}
