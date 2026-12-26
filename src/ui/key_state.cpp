#include "ui/key_state.h"

#include <dlfcn.h>

#include <cstdlib>

namespace ion::ui {
namespace {
// The few libxcb types needed, as the X11 protocol lays them out, so building
// ion doesn't need the xcb headers.
struct Cookie {
  unsigned int sequence;
};
struct Setup {  // the fixed part of the connection setup reply
  uint8_t status, pad0;
  uint16_t major, minor, length;
  uint32_t release, idBase, idMask, motionBuffer;
  uint16_t vendorLength, maxRequest;
  uint8_t roots, formats, imageOrder, bitmapOrder, scanlineUnit, scanlinePad, minKeycode, maxKeycode;
  uint8_t pad1[4];
};
struct KeymapReply {
  uint8_t type, pad0;
  uint16_t sequence;
  uint32_t length;
  uint8_t keys[32];
};
struct MappingReply {
  uint8_t type, symbolsPerCode;
  uint16_t sequence;
  uint32_t length;
  uint8_t pad0[24];
};
}  // namespace

struct KeyState::Xcb {
  void* library = nullptr;
  void* connection = nullptr;
  void* (*connect)(const char*, int*) = nullptr;
  void (*disconnect)(void*) = nullptr;
  int (*hasError)(void*) = nullptr;
  const Setup* (*getSetup)(void*) = nullptr;
  Cookie (*queryKeymap)(void*) = nullptr;
  KeymapReply* (*queryKeymapReply)(void*, Cookie, void**) = nullptr;
  Cookie (*getMapping)(void*, uint8_t, uint8_t) = nullptr;
  MappingReply* (*getMappingReply)(void*, Cookie, void**) = nullptr;
  uint32_t* (*mappingSymbols)(const MappingReply*) = nullptr;

  bool load() {
    library = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!library) return false;
    const auto get = [&](auto& function, const char* name) {
      function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
      return function != nullptr;
    };
    return get(connect, "xcb_connect") && get(disconnect, "xcb_disconnect") && get(hasError, "xcb_connection_has_error") &&
           get(getSetup, "xcb_get_setup") && get(queryKeymap, "xcb_query_keymap") &&
           get(queryKeymapReply, "xcb_query_keymap_reply") && get(getMapping, "xcb_get_keyboard_mapping") &&
           get(getMappingReply, "xcb_get_keyboard_mapping_reply") && get(mappingSymbols, "xcb_get_keyboard_mapping_keysyms");
  }
  ~Xcb() {
    if (connection) disconnect(connection);
    if (library) dlclose(library);
  }
};

KeyState::KeyState() = default;
KeyState::~KeyState() = default;

std::unique_ptr<KeyState> KeyState::open() {
  const char* display = std::getenv("DISPLAY");
  if (!display || !*display || std::getenv("SSH_CONNECTION") || std::getenv("WAYLAND_DISPLAY")) return nullptr;
  std::unique_ptr<KeyState> keys(new KeyState);
  keys->xcb_ = std::make_unique<Xcb>();
  Xcb& x = *keys->xcb_;
  if (!x.load()) return nullptr;
  x.connection = x.connect(nullptr, nullptr);
  if (!x.connection || x.hasError(x.connection)) return nullptr;
  const Setup* setup = x.getSetup(x.connection);
  if (!setup || setup->maxKeycode < setup->minKeycode) return nullptr;
  const int first = setup->minKeycode, count = setup->maxKeycode - first + 1;
  MappingReply* reply = x.getMappingReply(
      x.connection, x.getMapping(x.connection, static_cast<uint8_t>(first), static_cast<uint8_t>(count)), nullptr);
  if (!reply) return nullptr;
  const int per = reply->symbolsPerCode;
  if (per > 0 && reply->length >= static_cast<uint32_t>(per * count)) {
    const uint32_t* symbols = x.mappingSymbols(reply);
    // Unshifted symbols only: a key's ASCII symbol is its character's code.
    for (int i = count - 1; i >= 0; --i) {
      const uint32_t symbol = symbols[i * per];
      if (symbol > ' ' && symbol < 127) keys->codes_[symbol] = static_cast<uint8_t>(first + i);
    }
  }
  std::free(reply);
  return keys->codes_['z'] ? std::move(keys) : nullptr;
}

bool KeyState::working() const { return !xcb_->hasError(xcb_->connection); }

bool KeyState::down(char c) {
  const auto index = static_cast<unsigned char>(c);
  if (index >= codes_.size() || !codes_[index] || !working()) return false;
  KeymapReply* reply = xcb_->queryKeymapReply(xcb_->connection, xcb_->queryKeymap(xcb_->connection), nullptr);
  if (!reply) return false;
  const uint8_t code = codes_[index];
  const bool pressed = (reply->keys[code / 8] >> (code % 8)) & 1;
  std::free(reply);
  return pressed;
}

}  // namespace ion::ui
