#pragma once
#include <complex>
#include <vector>

namespace takesync {

class Reader {
 public:
  virtual ~Reader() = default;
  virtual double nativeRate() = 0;
  virtual double length() = 0;
  // Mono samples starting at source time t0 (seconds); silence outside the source.
  virtual void read(double t0, double rate, int n, float* out) = 0;
};

struct Match {
  double offset = 0;  // long recording time that lines up with reference source time 0
  double rate = 1;    // long recording seconds per reference second (clock drift)
  double score = 0;
  double secondScore = 0;
  double secondOffset = 0;
  int finePoints = 0;
  bool ambiguous() const { return score < 0.15 || secondScore > 0.8 * score || finePoints == 0; }
};

std::vector<float> onsetCurve(Reader& r);

class Aligner {
 public:
  Aligner(Reader& longRec, double maxRefSeconds);
  Match align(Reader& ref);

 private:
  Reader& long_;
  size_t pad_ = 0, xLen_ = 0;
  std::vector<std::complex<double>> X_;
  std::vector<double> energy_;
};

}  // namespace takesync
