#include "align.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace takesync {

namespace {

using cd = std::complex<double>;

constexpr double READ_RATE = 8000;
constexpr int HOP = 16;
constexpr double ENV_RATE = READ_RATE / HOP;
constexpr double FINE_WINDOW = 5.0;
constexpr double FINE_SEARCH = 0.15;
constexpr double MIN_QUALITY = 8.0;
constexpr double MAX_DRIFT = 2e-4;

size_t nextPow2(size_t n) {
  size_t p = 1;
  while (p < n) p <<= 1;
  return p;
}

void fft(std::vector<cd>& a, bool inverse) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; i++) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  std::vector<cd> w(n / 2);
  for (size_t len = 2; len <= n; len <<= 1) {
    const size_t half = len / 2;
    const double ang = (inverse ? 2 : -2) * M_PI / double(len);
    for (size_t j = 0; j < half; j++) w[j] = {std::cos(ang * j), std::sin(ang * j)};
    for (size_t i = 0; i < n; i += len) {
      for (size_t j = 0; j < half; j++) {
        cd& p = a[i + j];
        cd& q = a[i + j + half];
        const double vr = q.real() * w[j].real() - q.imag() * w[j].imag();
        const double vi = q.real() * w[j].imag() + q.imag() * w[j].real();
        q = {p.real() - vr, p.imag() - vi};
        p = {p.real() + vr, p.imag() + vi};
      }
    }
  }
  if (inverse)
    for (auto& v : a) v /= double(n);
}

double median(std::vector<double> v) {
  if (v.empty()) return 0;
  auto mid = v.begin() + v.size() / 2;
  std::nth_element(v.begin(), mid, v.end());
  return *mid;
}

// Lag k (0..h.size()-r.size()) where h[k+i] best matches r[i], with sub-sample refinement.
std::pair<double, double> gccPhat(const std::vector<float>& h, const std::vector<float>& r) {
  const size_t maxLag = h.size() - r.size();
  const size_t n = nextPow2(h.size() + r.size());
  std::vector<cd> H(n), R(n);
  std::copy(h.begin(), h.end(), H.begin());
  std::copy(r.begin(), r.end(), R.begin());
  fft(H, false);
  fft(R, false);
  for (size_t i = 0; i < n; i++) {
    cd c = H[i] * std::conj(R[i]);
    H[i] = c / (std::abs(c) + 1e-12);
  }
  fft(H, true);
  std::vector<double> a(maxLag + 1);
  for (size_t k = 0; k <= maxLag; k++) a[k] = std::abs(H[k].real());
  const size_t k = std::max_element(a.begin(), a.end()) - a.begin();
  const double quality = a[k] / (median(a) + 1e-12);
  double frac = 0;
  if (k > 0 && k < maxLag) {
    const double denom = a[k - 1] - 2 * a[k] + a[k + 1];
    if (denom != 0) frac = 0.5 * (a[k - 1] - a[k + 1]) / denom;
  }
  return {double(k) + frac, quality};
}

void fitLine(const std::vector<double>& x, const std::vector<double>& y, double& a, double& b) {
  const double n = double(x.size());
  const double mx = std::accumulate(x.begin(), x.end(), 0.0) / n;
  const double my = std::accumulate(y.begin(), y.end(), 0.0) / n;
  double sxy = 0, sxx = 0;
  for (size_t i = 0; i < x.size(); i++) {
    sxy += (x[i] - mx) * (y[i] - my);
    sxx += (x[i] - mx) * (x[i] - mx);
  }
  b = sxy / sxx;
  a = my - b * mx;
}

double span(const std::vector<double>& v) {
  auto [lo, hi] = std::minmax_element(v.begin(), v.end());
  return *hi - *lo;
}

}  // namespace

std::vector<float> onsetCurve(Reader& r) {
  const size_t total = size_t(r.length() * READ_RATE);
  const size_t frames = total / HOP;
  std::vector<double> env(frames);
  const size_t chunkFrames = 16384;
  std::vector<float> buf(chunkFrames * HOP);
  for (size_t f0 = 0; f0 < frames; f0 += chunkFrames) {
    const size_t nf = std::min(chunkFrames, frames - f0);
    r.read(double(f0 * HOP) / READ_RATE, READ_RATE, int(nf * HOP), buf.data());
    for (size_t f = 0; f < nf; f++) {
      double s = 0;
      for (int i = 0; i < HOP; i++) s += double(buf[f * HOP + i]) * buf[f * HOP + i];
      env[f0 + f] = std::sqrt(s / HOP);
    }
  }
  std::vector<float> onset(frames);
  if (frames == 0) return onset;
  std::vector<double> sorted = env;
  auto p99 = sorted.begin() + size_t(0.99 * double(frames - 1));
  std::nth_element(sorted.begin(), p99, sorted.end());
  const double scale = 100.0 / (*p99 + 1e-9);
  double prev = std::log1p(env[0] * scale);
  for (size_t f = 0; f < frames; f++) {
    const double e = std::log1p(env[f] * scale);
    onset[f] = float(std::max(0.0, e - prev));
    prev = e;
  }
  return onset;
}

Aligner::Aligner(Reader& longRec, double maxRefSeconds) : long_(longRec) {
  const std::vector<float> on = onsetCurve(longRec);
  const size_t maxRef = size_t(maxRefSeconds * ENV_RATE) + 1;
  pad_ = maxRef / 2 + 1;
  xLen_ = on.size() + 2 * pad_;
  const double mean = on.empty() ? 0 : std::accumulate(on.begin(), on.end(), 0.0) / double(on.size());
  X_.assign(nextPow2(xLen_ + maxRef), 0);
  energy_.assign(xLen_ + 1, 0);
  for (size_t i = 0; i < on.size(); i++) X_[pad_ + i] = on[i] - mean;
  for (size_t i = 0; i < xLen_; i++) energy_[i + 1] = energy_[i] + std::norm(X_[i]);
  fft(X_, false);
}

Match Aligner::align(Reader& ref) {
  Match m;
  std::vector<float> on = onsetCurve(ref);
  const size_t len = on.size();
  if (len < 2 || len >= xLen_) return m;

  const double mean = std::accumulate(on.begin(), on.end(), 0.0) / double(len);
  std::vector<cd> R(X_.size(), 0);
  double rNorm = 0;
  for (size_t i = 0; i < len; i++) {
    R[i] = on[i] - mean;
    rNorm += std::norm(R[i]);
  }
  rNorm = std::sqrt(rNorm);
  fft(R, false);
  for (size_t i = 0; i < R.size(); i++) R[i] = X_[i] * std::conj(R[i]);
  fft(R, true);

  const size_t lags = xLen_ - len + 1;
  std::vector<double> local(lags), ncc(lags, 0);
  for (size_t k = 0; k < lags; k++) local[k] = energy_[k + len] - energy_[k];
  const double floor = 0.1 * median(local);
  for (size_t k = 0; k < lags; k++)
    if (local[k] >= floor && local[k] > 0) ncc[k] = R[k].real() / (std::sqrt(local[k]) * rNorm + 1e-12);

  const size_t best = std::max_element(ncc.begin(), ncc.end()) - ncc.begin();
  const size_t guard = size_t(2 * ENV_RATE);
  size_t second = 0;
  double secondVal = -1;
  for (size_t k = 0; k < lags; k++) {
    if (k + guard > best && k < best + guard) continue;
    if (ncc[k] > secondVal) secondVal = ncc[k], second = k;
  }
  const double coarse = (double(best) - double(pad_)) / ENV_RATE;
  m.offset = coarse;
  m.score = ncc[best];
  m.secondScore = std::max(0.0, secondVal);
  m.secondOffset = (double(second) - double(pad_)) / ENV_RATE;

  const double sr = long_.nativeRate();
  const double dur = ref.length();
  const int nWin = std::clamp(int(dur / FINE_WINDOW), 1, 12);
  const int winLen = int(FINE_WINDOW * sr);
  const int searchLen = int(2 * FINE_SEARCH * sr);
  std::vector<float> r(winLen), h(winLen + searchLen);
  std::vector<double> ts, hs;
  for (int w = 0; w < nWin; w++) {
    const double t = nWin == 1 ? 0 : std::max(0.0, dur - FINE_WINDOW) * w / (nWin - 1);
    ref.read(t, sr, winLen, r.data());
    double rms = 0;
    for (float v : r) rms += double(v) * v;
    if (std::sqrt(rms / winLen) < 1e-4) continue;
    const double hStart = std::round((coarse + t - FINE_SEARCH) * sr);
    long_.read(hStart / sr, sr, int(h.size()), h.data());
    auto [k, quality] = gccPhat(h, r);
    if (quality < MIN_QUALITY) continue;
    // The lag fits the middle of the window best when the clocks drift, so record the midpoint.
    ts.push_back(t + FINE_WINDOW / 2);
    hs.push_back((hStart + k) / sr + FINE_WINDOW / 2);
  }
  m.finePoints = int(ts.size());
  if (ts.empty()) return m;

  std::vector<double> diff(ts.size());
  for (size_t i = 0; i < ts.size(); i++) diff[i] = hs[i] - ts[i];
  m.offset = median(diff);
  m.rate = 1;
  if (ts.size() >= 2 && span(ts) >= FINE_WINDOW) {
    double a, b;
    fitLine(ts, hs, a, b);
    std::vector<double> kt, kh;
    for (size_t i = 0; i < ts.size(); i++)
      if (std::abs(hs[i] - (a + b * ts[i])) < 1e-3) kt.push_back(ts[i]), kh.push_back(hs[i]);
    if (kt.size() >= 2 && span(kt) >= FINE_WINDOW) fitLine(kt, kh, a, b);
    if (std::abs(b - 1) <= MAX_DRIFT) m.offset = a, m.rate = b;
  }
  return m;
}

}  // namespace takesync
