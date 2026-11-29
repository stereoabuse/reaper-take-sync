#define REAPERAPI_IMPLEMENT
#define REAPERAPI_MINIMAL
#define REAPERAPI_WANT_CountSelectedMediaItems
#define REAPERAPI_WANT_GetSelectedMediaItem
#define REAPERAPI_WANT_GetActiveTake
#define REAPERAPI_WANT_TakeIsMIDI
#define REAPERAPI_WANT_GetTakeName
#define REAPERAPI_WANT_GetMediaItemTake_Source
#define REAPERAPI_WANT_GetMediaItemInfo_Value
#define REAPERAPI_WANT_SetMediaItemInfo_Value
#define REAPERAPI_WANT_GetMediaItemTakeInfo_Value
#define REAPERAPI_WANT_SetMediaItemTakeInfo_Value
#define REAPERAPI_WANT_GetSetMediaItemTakeInfo_String
#define REAPERAPI_WANT_SetMediaItemTake_Source
#define REAPERAPI_WANT_AddMediaItemToTrack
#define REAPERAPI_WANT_AddTakeToMediaItem
#define REAPERAPI_WANT_CountTracks
#define REAPERAPI_WANT_GetTrack
#define REAPERAPI_WANT_GetTrackName
#define REAPERAPI_WANT_InsertTrackAtIndex
#define REAPERAPI_WANT_GetSetMediaTrackInfo_String
#define REAPERAPI_WANT_Undo_BeginBlock
#define REAPERAPI_WANT_Undo_EndBlock
#define REAPERAPI_WANT_UpdateArrange
#define REAPERAPI_WANT_ShowMessageBox
#define REAPERAPI_WANT_ShowConsoleMsg
#include "reaper_plugin_functions.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "align.h"

namespace {

int g_command = 0;
const char* const TITLE = "Take Sync";

class SourceReader : public takesync::Reader {
 public:
  explicit SourceReader(PCM_source* src) : src_(src->Duplicate()) {}
  ~SourceReader() override { delete src_; }
  bool valid() const { return src_ != nullptr; }
  double nativeRate() override { return src_->GetSampleRate(); }
  double length() override { return src_->GetLength(); }

  void read(double t0, double rate, int n, float* out) override {
    std::fill(out, out + n, 0.f);
    int skip = 0;
    if (t0 < 0) skip = (std::min)(n, int(std::ceil(-t0 * rate)));
    const int nch = (std::max)(1, src_->GetNumChannels());
    const int chunk = 1 << 18;
    std::vector<ReaSample> buf(size_t(chunk) * nch);
    for (int done = skip; done < n;) {
      const double t = t0 + done / rate;
      if (t >= src_->GetLength()) break;
      PCM_source_transfer_t block{};
      block.time_s = t;
      block.samplerate = rate;
      block.nch = nch;
      block.length = (std::min)(chunk, n - done);
      block.samples = buf.data();
      src_->GetSamples(&block);
      for (int i = 0; i < block.samples_out; i++) {
        double s = 0;
        for (int c = 0; c < nch; c++) s += buf[size_t(i) * nch + c];
        out[done + i] = float(s / nch);
      }
      done += block.length;
    }
  }

 private:
  PCM_source* src_;
};

std::string clock(double seconds) {
  char buf[64];
  const double s = std::abs(seconds);
  std::snprintf(buf, sizeof buf, "%s%d:%02d:%06.3f", seconds < 0 ? "-" : "", int(s / 3600), int(s / 60) % 60,
                std::fmod(s, 60));
  return buf;
}

MediaTrack* syncedTrack() {
  for (int i = 0; i < CountTracks(nullptr); i++) {
    MediaTrack* tr = GetTrack(nullptr, i);
    char name[256] = "";
    GetTrackName(tr, name, sizeof name);
    if (std::string(name) == "Synced") return tr;
  }
  const int idx = CountTracks(nullptr);
  InsertTrackAtIndex(idx, true);
  MediaTrack* tr = GetTrack(nullptr, idx);
  char name[] = "Synced";
  GetSetMediaTrackInfo_String(tr, "P_NAME", name, true);
  return tr;
}

struct Selected {
  MediaItem* item;
  MediaItem_Take* take;
  PCM_source* src;
};

void runAlign() {
  std::vector<Selected> items;
  for (int i = 0; i < CountSelectedMediaItems(nullptr); i++) {
    MediaItem* item = GetSelectedMediaItem(nullptr, i);
    MediaItem_Take* take = GetActiveTake(item);
    if (!take || TakeIsMIDI(take)) continue;
    PCM_source* src = GetMediaItemTake_Source(take);
    if (src && src->GetSampleRate() >= 1) items.push_back({item, take, src});
  }
  if (items.size() < 2) {
    ShowMessageBox(
        "Select the long recording plus one item per take to line up (room or overhead takes match best), "
        "then run this again.",
        TITLE, 0);
    return;
  }

  auto longest = std::max_element(items.begin(), items.end(), [](const Selected& a, const Selected& b) {
    return a.src->GetLength() < b.src->GetLength();
  });
  const Selected longSel = *longest;
  items.erase(longest);

  double maxRef = 0;
  for (const auto& s : items) maxRef = (std::max)(maxRef, s.src->GetLength());

  SourceReader longRec(longSel.src);
  if (!longRec.valid()) return;
  takesync::Aligner aligner(longRec, maxRef);

  Undo_BeginBlock();
  MediaTrack* track = syncedTrack();
  std::string report = "Take Sync results\n";
  int warnings = 0;

  for (const auto& s : items) {
    SourceReader ref(s.src);
    if (!ref.valid()) continue;
    const takesync::Match m = aligner.align(ref);

    const double pos = GetMediaItemInfo_Value(s.item, "D_POSITION");
    const double len = GetMediaItemInfo_Value(s.item, "D_LENGTH");
    const double refOffs = GetMediaItemTakeInfo_Value(s.take, "D_STARTOFFS");
    const double refRate = GetMediaItemTakeInfo_Value(s.take, "D_PLAYRATE");

    MediaItem* item = AddMediaItemToTrack(track);
    MediaItem_Take* take = AddTakeToMediaItem(item);
    SetMediaItemTake_Source(take, longSel.src->Duplicate());
    SetMediaItemInfo_Value(item, "D_POSITION", pos);
    SetMediaItemInfo_Value(item, "D_LENGTH", len);
    SetMediaItemTakeInfo_Value(take, "D_STARTOFFS", m.offset + m.rate * refOffs);
    SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", m.rate * refRate);
    SetMediaItemTakeInfo_Value(take, "B_PPITCH", 0);
    std::string name = std::string("Synced - ") + GetTakeName(s.take);
    GetSetMediaItemTakeInfo_String(take, "P_NAME", name.data(), true);

    char line[512];
    std::snprintf(line, sizeof line, "\n%s: found at %s in the long recording, match %.2f (next best %.2f at %s), drift %+.1f ms, %d fine points",
                  GetTakeName(s.take), clock(m.offset).c_str(), m.score, m.secondScore, clock(m.secondOffset).c_str(),
                  (m.rate - 1) * ref.length() * 1000, m.finePoints);
    report += line;
    if (m.ambiguous()) {
      report += "\n  WARNING: weak or ambiguous match, check this one by ear";
      warnings++;
    }
  }

  UpdateArrange();
  Undo_EndBlock("Take Sync", -1);
  report += warnings ? "\n\nSome matches need checking.\n" : "\n\nAll matches look solid.\n";
  ShowConsoleMsg(report.c_str());
}

bool onAction(KbdSectionInfo*, int command, int, int, int, HWND) {
  if (!g_command || command != g_command) return false;
  runAlign();
  return true;
}

}  // namespace

extern "C" REAPER_PLUGIN_DLL_EXPORT int REAPER_PLUGIN_ENTRYPOINT(REAPER_PLUGIN_HINSTANCE, reaper_plugin_info_t* rec) {
  if (!rec) return 0;
  if (rec->caller_version != REAPER_PLUGIN_VERSION || REAPERAPI_LoadAPI(rec->GetFunc) != 0) return 0;
  custom_action_register_t action = {0, "TAKESYNC_ALIGN_SELECTED", "Take Sync: Align long recording to selected items",
                                     nullptr};
  g_command = rec->Register("custom_action", &action);
  rec->Register("hookcommand2", (void*)onAction);
  return 1;
}
