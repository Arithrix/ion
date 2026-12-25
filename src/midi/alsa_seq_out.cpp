#include "midi/alsa_seq_out.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <stdexcept>

#include "midi/midi_delivery.h"

namespace ion {
namespace {
using Handle = std::unique_ptr<snd_seq_t, decltype(&snd_seq_close)>;

std::vector<AlsaSeqOutput::Port> available(snd_seq_t* seq) {
  const int self = snd_seq_client_id(seq);
  std::vector<AlsaSeqOutput::Port> ports;
  snd_seq_client_info_t* clients;
  snd_seq_port_info_t* info;
  snd_seq_client_info_alloca(&clients);
  snd_seq_port_info_alloca(&info);
  snd_seq_client_info_set_client(clients, -1);
  while (snd_seq_query_next_client(seq, clients) >= 0) {
    const int id = snd_seq_client_info_get_client(clients);
    if (id == self || id == SND_SEQ_CLIENT_SYSTEM) continue;
    auto* name = snd_seq_client_info_get_name(clients);
    const std::string label = name ? name : "";
    // A local subscription to our own input would form a feedback loop.
    if (label == "ion" || label == kOutputClientName) continue;
    snd_seq_port_info_set_client(info, id);
    snd_seq_port_info_set_port(info, -1);
    while (snd_seq_query_next_port(seq, info) >= 0) {
      constexpr unsigned needed = SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE;
      auto caps = snd_seq_port_info_get_capability(info);
      if ((caps & needed) != needed || caps & SND_SEQ_PORT_CAP_NO_EXPORT) continue;
      if (!(snd_seq_port_info_get_type(info) & SND_SEQ_PORT_TYPE_MIDI_GENERIC)) continue;
      auto* port = snd_seq_port_info_get_name(info);
      ports.push_back({id, snd_seq_port_info_get_port(info), label + " · " + (port ? port : "")});
    }
  }
  return ports;
}
}  // namespace

std::vector<AlsaSeqOutput::Port> AlsaSeqOutput::listOutputs(std::string& error) {
  error.clear();
  snd_seq_t* seq = nullptr;
  if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, SND_SEQ_NONBLOCK) < 0) {
    error = "Cannot open ALSA sequencer for output";
    return {};
  }
  Handle owner(seq, snd_seq_close);
  return available(seq);
}

bool AlsaSeqOutput::start(const std::string& address, std::string& error) {
  error.clear();
  if (open()) {
    error = "Close the current output port first";
    return false;
  }
  snd_seq_t* seq = nullptr;
  if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_OUTPUT, SND_SEQ_NONBLOCK) < 0) {
    error = "Cannot open ALSA sequencer for output";
    return false;
  }
  Handle owner(seq, snd_seq_close);
  if (snd_seq_set_client_name(seq, kOutputClientName) < 0) {
    error = "Cannot name the MIDI output client";
    return false;
  }
  auto port = snd_seq_create_simple_port(seq, "Tracker", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                         SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
  if (port < 0) {
    error = "Cannot open the tracker output port";
    return false;
  }
  std::string name;
  if (!address.empty()) {
    auto ports = available(seq);
    auto selected = std::find_if(ports.begin(), ports.end(), [&](const auto& p) { return p.address() == address; });
    if (selected == ports.end()) {
      error = "No writable MIDI port at " + address + " · see --list-midi-out";
      return false;
    }
    auto result = snd_seq_connect_to(seq, port, selected->client, selected->port);
    if (result < 0) {
      error = "Cannot connect MIDI output · " + std::string(snd_strerror(result));
      return false;
    }
    name = address + " " + selected->name;
  }
  address_ = std::to_string(snd_seq_client_id(seq)) + ":" + std::to_string(port);
  destination_ = name;
  port_ = port;
  seq_ = owner.release();
  sent_ = errors_ = 0;
  countSubscribers();
  running_ = true;
  output_.arm();
  try {
    thread_ = std::thread(&AlsaSeqOutput::run, this);
  } catch (const std::exception& ex) {
    error = ex.what();
    stop();
    return false;
  }
  return true;
}

void AlsaSeqOutput::stop() {
  if (!seq_) return;
  output_.disarm();
  running_ = false;
  if (thread_.joinable()) thread_.join();
  snd_seq_close(seq_);
  seq_ = nullptr;
  port_ = -1;
  count_ = 0;
  address_.clear();
  destination_.clear();
}
void AlsaSeqOutput::countSubscribers() noexcept {
  snd_seq_port_info_t* port;
  snd_seq_port_info_alloca(&port);
  count_.store(snd_seq_get_port_info(seq_, port_, port) >= 0 ? snd_seq_port_info_get_read_use(port) : 0);
}

bool AlsaSeqOutput::encode(snd_seq_event_t& e, MidiMessage m, int port) noexcept {
  if (port < 0 || port > 255 || m.data1 > 127 || m.data2 > 127 || m.status < 0x80) return false;
  snd_seq_ev_clear(&e);
  snd_seq_ev_set_source(&e, static_cast<unsigned char>(port));
  snd_seq_ev_set_subs(&e);
  snd_seq_ev_set_direct(&e);
  const auto ch = m.channel();
  switch (m.type()) {
    case 0x80:
      snd_seq_ev_set_noteoff(&e, ch, m.data1, m.data2);
      break;
    case 0x90:
      snd_seq_ev_set_noteon(&e, ch, m.data1, m.data2);
      break;
    case 0xb0:
      snd_seq_ev_set_controller(&e, ch, m.data1, m.data2);
      break;
    case 0xc0:
      snd_seq_ev_set_pgmchange(&e, ch, m.data1);
      break;
    case 0xd0:
      snd_seq_ev_set_chanpress(&e, ch, m.data1);
      break;
    case 0xe0:
      snd_seq_ev_set_pitchbend(&e, ch, (m.data1 | (m.data2 << 7)) - 8192);
      break;
    case 0xf0:
      switch (m.status) {
        case 0xf8:
          e.type = SND_SEQ_EVENT_CLOCK;
          break;
        case 0xfa:
          e.type = SND_SEQ_EVENT_START;
          break;
        case 0xfb:
          e.type = SND_SEQ_EVENT_CONTINUE;
          break;
        case 0xfc:
          e.type = SND_SEQ_EVENT_STOP;
          break;
        case 0xf2:
          e.type = SND_SEQ_EVENT_SONGPOS;
          e.data.control.value = m.data1 | (m.data2 << 7);
          break;
        default:
          return false;
      }
      break;
    default:
      return false;
  }
  return true;
}

bool AlsaSeqOutput::transmit(void* context, MidiMessage message) noexcept {
  auto& self = *static_cast<AlsaSeqOutput*>(context);
  snd_seq_event_t event;
  if (!encode(event, message, self.port_) || snd_seq_event_output_direct(self.seq_, &event) < 0) {
    self.errors_.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  self.sent_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

void AlsaSeqOutput::run() noexcept {
  using namespace std::chrono;
  MidiDelivery delivery(output_, transmit, this);
  auto next = steady_clock::now() + milliseconds(250);
  while (running_) {
    auto now = steady_clock::now();
    const auto pause = delivery.pump(duration_cast<nanoseconds>(now.time_since_epoch()).count());
    if (now >= next) {
      countSubscribers();
      next = now + milliseconds(250);
    }
    if (pause > 0) std::this_thread::sleep_until(now + nanoseconds(pause));
  }
  for (int trial = 0; trial < 20 && !delivery.silence(); trial++) std::this_thread::sleep_for(milliseconds(1));
}
}  // namespace ion
