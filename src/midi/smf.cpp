#include "midi/smf.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>

namespace ion::smf {
namespace {
using Bytes = std::vector<uint8_t>;
constexpr std::size_t kMaxEvents = 2500000;
constexpr uint64_t kMaxDelta = 0x0fffffff;
constexpr uint32_t kHeader = 0x4d546864;
constexpr uint32_t kTrack = 0x4d54726b;

void require(bool valid, const char* reason) {
  if (!valid) throw std::invalid_argument(reason);
}

// Readers are restricted to their chunk. A bogus length in one track must
// not consume the first bytes of the following track.
class Reader {
 public:
  explicit Reader(std::span<const uint8_t> s) : bytes_(s) {}
  bool empty() const { return bytes_.empty(); }
  std::span<const uint8_t> take(std::size_t count) {
    require(count <= bytes_.size(), "truncated MIDI chunk");
    auto value = bytes_.first(count);
    bytes_ = bytes_.subspan(count);
    return value;
  }
  uint8_t u8() { return take(1).front(); }
  uint32_t be(int count) {
    uint32_t value = 0;
    for (auto byte : take(static_cast<std::size_t>(count))) value = (value << 8) | byte;
    return value;
  }
  uint32_t vlq() {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      uint8_t byte = u8();
      value = (value << 7) | (byte & 0x7f);
      if (!(byte & 0x80)) return value;
    }
    throw std::invalid_argument("invalid MIDI variable length");
  }

 private:
  std::span<const uint8_t> bytes_;
};

void be(Bytes& buf, uint32_t value, int count) {
  for (int i = count - 1; i >= 0; --i) buf.push_back(static_cast<uint8_t>(value >> (8 * i)));
}
void vlq(Bytes& buf, uint64_t value) {
  require(value <= kMaxDelta, "MIDI delta too large");
  int shift = 21;
  while (shift && !(value >> shift)) shift -= 7;
  for (; shift >= 0; shift -= 7) buf.push_back(static_cast<uint8_t>(((value >> shift) & 0x7f) | (shift ? 0x80 : 0)));
}
bool twoBytes(uint8_t status) {
  return (status & 0xf0) != 0xc0 && (status & 0xf0) != 0xd0;
}
void text(Bytes& buf, uint8_t type, std::string_view value) {
  buf.push_back(0xff);
  buf.push_back(type);
  vlq(buf, value.size());
  buf.insert(buf.end(), value.begin(), value.end());
}
}  // namespace

Sequence readSequence(std::span<const uint8_t> bytes) {
  Reader file(bytes);
  require(file.be(4) == kHeader, "not a MIDI file");
  Reader head(file.take(file.be(4)));
  const auto format = head.be(2);
  const int tracks = static_cast<int>(head.be(2));
  const auto ppq = head.be(2);
  require(format <= 1, "only MIDI file formats 0 and 1 are supported");
  require(tracks > 0 && tracks <= 1024, "invalid MIDI track count");
  require(!(ppq & 0x8000), "SMPTE MIDI division is unsupported");
  require(ppq > 0, "MIDI division must be positive");
  Sequence out;
  out.ppq = static_cast<int>(ppq);
  out.tracks.resize(static_cast<std::size_t>(tracks));
  std::map<uint64_t, uint32_t> tempo;
  std::map<uint64_t, Meter> meter;
  std::size_t count = 0;
  for (int t = 0; t < tracks;) {
    if (t > 0 && file.empty()) break;  // fewer tracks than the header promised
    const auto id = file.be(4);
    Reader r(file.take(file.be(4)));
    if (id != kTrack) continue;
    uint64_t tick = 0;
    uint8_t running = 0;
    while (!r.empty()) {
      require(++count <= kMaxEvents, "too many events in MIDI file");
      tick += r.vlq();
      out.length = std::max(out.length, tick);
      const uint8_t status = r.u8();
      if (status == 0xff) {
        running = 0;
        const uint8_t type = r.u8();
        auto payload = r.take(r.vlq());
        Reader event(payload);
        if (type == 0x2f) {
          break;
        } else if (type == 0x51) {
          // Many programs write odd tempo or metre events; the notes still count.
          if (payload.size() < 3) continue;
          if (const auto us = event.be(3); us > 0) tempo[tick] = us;
        } else if (type == 0x58) {
          if (payload.size() < 2) continue;
          const int n = event.u8(), d = event.u8();
          if (n && d <= 15) meter[tick] = {tick, n, 1 << d};
        } else if ((type == 3 || type == 6 || type == 7) && !payload.empty()) {
          const std::string label(reinterpret_cast<const char*>(payload.data()),
                                  std::min<std::size_t>(1024, payload.size()));
          if (type == 3)
            out.tracks[static_cast<std::size_t>(t)] = label;
          else if (type == 7)
            out.cuePoints.push_back({tick, label});
          else
            out.markers.push_back({tick, label});
        }
      } else if (status == 0xf0 || status == 0xf7) {
        running = 0;
        r.take(r.vlq());
      } else {
        require(status < 0xf0, "invalid MIDI system status");
        if (status & 0x80) running = status;
        require(running != 0, "missing MIDI running status");
        const uint8_t d1 = status & 0x80 ? r.u8() : status;
        const uint8_t d2 = twoBytes(running) ? r.u8() : 0;
        require(d1 < 128 && d2 < 128, "invalid MIDI channel data");
        out.events.push_back({tick, t, {running, d1, d2}});
      }
    }
    ++t;
  }
  const auto byTick = [](const auto& a, const auto& b) { return a.tick < b.tick; };
  std::stable_sort(out.events.begin(), out.events.end(), byTick);
  std::stable_sort(out.markers.begin(), out.markers.end(), byTick);
  std::stable_sort(out.cuePoints.begin(), out.cuePoints.end(), byTick);
  tempo.try_emplace(0, 500000);
  for (const auto& [tick, us] : tempo) out.tempos.push_back({tick, us});
  for (const auto& [tick, m] : meter) out.meters.push_back(m);
  return out;
}

bool parse(std::span<const uint8_t> bytes, File& out, std::string& error) {
  try {
    const auto seq = readSequence(bytes);
    File result;
    result.events.reserve(seq.events.size());
    // Walk the tempo map once, including trailing silence before end-of-track.
    double time = 0;
    std::size_t i = 0;
    auto seconds = [&](uint64_t tick) {
      while (i + 1 < seq.tempos.size() && seq.tempos[i + 1].tick <= tick) {
        time += static_cast<double>(seq.tempos[i + 1].tick - seq.tempos[i].tick) * seq.tempos[i].micros / seq.ppq / 1e6;
        ++i;
      }
      return time + static_cast<double>(tick - seq.tempos[i].tick) * seq.tempos[i].micros / seq.ppq / 1e6;
    };
    for (const auto& e : seq.events) result.events.push_back({seconds(e.tick), e.msg});
    result.lengthSeconds = seconds(seq.length);
    out = std::move(result);
    return true;
  } catch (const std::exception& e) {
    error = e.what();
    return false;
  }
}

std::vector<uint8_t> writeSequence(const Sequence& seq) {
  const auto count = seq.tracks.size();
  require(count >= 1 && count <= 1024, "invalid MIDI track count");
  require(seq.ppq >= 1 && seq.ppq <= 32767, "invalid MIDI pulses per quarter");
  require(seq.events.size() + seq.tempos.size() + seq.meters.size() + seq.markers.size() + seq.cuePoints.size() +
                  2 * count <=
              kMaxEvents,
          "too many MIDI output events");
  // Point at channel events instead of allocating a byte buffer per note.
  struct Item {
    enum Type { TempoChange, TimeSignature, Label, CuePoint, Channel } type;
    uint64_t tick;
    std::size_t index;
  };
  std::vector<std::vector<Item>> tracks(count);
  for (std::size_t i = 0; i < seq.tempos.size(); ++i) tracks[0].push_back({Item::TempoChange, seq.tempos[i].tick, i});
  for (std::size_t i = 0; i < seq.meters.size(); ++i) tracks[0].push_back({Item::TimeSignature, seq.meters[i].tick, i});
  for (std::size_t i = 0; i < seq.markers.size(); ++i) tracks[0].push_back({Item::Label, seq.markers[i].tick, i});
  for (std::size_t i = 0; i < seq.cuePoints.size(); ++i)
    tracks[0].push_back({Item::CuePoint, seq.cuePoints[i].tick, i});
  for (std::size_t i = 0; i < seq.events.size(); ++i) {
    const auto& e = seq.events[i];
    const auto track = static_cast<std::size_t>(e.track);
    require(track < count, "invalid MIDI event track");
    tracks[track].push_back({Item::Channel, e.tick, i});
  }
  Bytes bytes;
  be(bytes, kHeader, 4);
  be(bytes, 6, 4);
  be(bytes, count > 1 ? 1 : 0, 2);
  be(bytes, static_cast<uint32_t>(count), 2);
  be(bytes, static_cast<uint32_t>(seq.ppq), 2);
  for (std::size_t t = 0; t < count; ++t) {
    auto& items = tracks[t];
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.tick < b.tick; });
    Bytes chunk;
    uint64_t last = 0;
    if (!seq.tracks[t].empty()) {
      vlq(chunk, 0);
      text(chunk, 3, seq.tracks[t]);
    }
    for (auto item : items) {
      vlq(chunk, item.tick - last);
      last = item.tick;
      switch (item.type) {
        case Item::TempoChange: {
          const auto us = seq.tempos[item.index].micros;
          require(us >= 1 && us <= 0xffffff, "MIDI tempo out of range");
          chunk.insert(chunk.end(), {0xff, 0x51, 3});
          be(chunk, us, 3);
          break;
        }
        case Item::TimeSignature: {
          const auto& meter = seq.meters[item.index];
          require(meter.numerator > 0 && meter.numerator <= 255 && meter.denominator > 0 &&
                      meter.denominator <= 32768 && std::has_single_bit(static_cast<unsigned>(meter.denominator)),
                  "unrepresentable MIDI time signature");
          chunk.insert(chunk.end(),
                       {0xff, 0x58, 4, static_cast<uint8_t>(meter.numerator),
                        static_cast<uint8_t>(std::countr_zero(static_cast<unsigned>(meter.denominator))), 24, 8});
          break;
        }
        case Item::Label:
          text(chunk, 6, seq.markers[item.index].label);
          break;
        case Item::CuePoint:
          text(chunk, 7, seq.cuePoints[item.index].label);
          break;
        case Item::Channel: {
          const auto& msg = seq.events[item.index].msg;
          require(msg.status >= 0x80 && msg.status < 0xf0 && msg.data1 < 128 && msg.data2 < 128,
                  "invalid MIDI channel event");
          chunk.push_back(msg.status);
          chunk.push_back(msg.data1);
          if (twoBytes(msg.status)) chunk.push_back(msg.data2);
          break;
        }
      }
    }
    vlq(chunk, std::max(last, seq.length) - last);
    chunk.insert(chunk.end(), {0xff, 0x2f, 0});
    require(chunk.size() <= std::numeric_limits<uint32_t>::max(), "MIDI track too long");
    be(bytes, kTrack, 4);
    be(bytes, static_cast<uint32_t>(chunk.size()), 4);
    bytes.insert(bytes.end(), chunk.begin(), chunk.end());
  }
  return bytes;
}

std::vector<uint8_t> write(const std::vector<Event>& events, double bpm) {
  require(bpm >= 4 && bpm <= 60000000, "unrepresentable MIDI tempo");
  Sequence seq;
  seq.ppq = 480;
  seq.tracks.emplace_back();
  seq.tempos.push_back({0, static_cast<uint32_t>(std::llround(60e6 / bpm))});
  for (const auto& event : events) {
    const double tick = event.seconds * bpm / 60. * seq.ppq;
    require(tick >= 0 && tick < 1e18, "MIDI event time out of range");
    seq.events.push_back({static_cast<uint64_t>(std::llround(tick)), 0, event.msg});
  }
  return writeSequence(seq);
}
}  // namespace ion::smf
