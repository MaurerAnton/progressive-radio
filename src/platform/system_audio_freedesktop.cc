// SPDX-License-Identifier: AGPL-3.0-only
// pradio.platform.system_audio -- Linux desktop overlay implementing MPRIS2
// over session D-Bus (dynamically loaded libdbus-1.so.3, zero build-time
// D-Bus dev dependency) plus SDL screen saver control.
module;

#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

export module pradio.platform.system_audio;

import std;

export namespace pradio::platform {

enum class MediaCommand { none, toggle_play_pause, next_station, previous_station, stop, play };

}  // namespace pradio::platform

namespace {

using pradio::platform::MediaCommand;

// Stable libdbus-1 ABI declarations (unchanged since libdbus 1.0).
struct DBusConnection;
struct DBusMessage;

using dbus_bool_t = std::uint32_t;

struct DBusError {
  const char* name;
  const char* message;
  unsigned int flags;
  void* padding1;
};

struct alignas(void*) DBusMessageIter {
  unsigned char opaque[128];
};

constexpr int kDBusBusSession = 0;
constexpr int kDBusHandlerHandled = 0;
constexpr int kDBusHandlerNotYetHandled = 1;
constexpr int kDBusTypeBoolean = 'b';
constexpr int kDBusTypeDouble = 'd';
constexpr int kDBusTypeString = 's';
constexpr int kDBusTypeObjectPath = 'o';
constexpr int kDBusTypeArray = 'a';
constexpr int kDBusTypeVariant = 'v';
constexpr int kDBusTypeDictEntry = 'e';
constexpr unsigned int kDBusNameFlagDoNotQueue = 0x4u;

using DBusUnregisterFn = void (*)(DBusConnection*, void*);
using DBusMessageFn = int (*)(DBusConnection*, DBusMessage*, void*);

struct DBusObjectPathVTable {
  DBusUnregisterFn unregister_function;
  DBusMessageFn message_function;
  void (*pad1)(void);
  void (*pad2)(void);
  void (*pad3)(void);
  void (*pad4)(void);
};

struct DBusApi {
  void* handle = nullptr;
  dbus_bool_t (*threads_init_default)() = nullptr;
  void (*error_init)(DBusError*) = nullptr;
  void (*error_free)(DBusError*) = nullptr;
  dbus_bool_t (*error_is_set)(const DBusError*) = nullptr;
  DBusConnection* (*bus_get_private)(int, DBusError*) = nullptr;
  void (*connection_set_exit_on_disconnect)(DBusConnection*, dbus_bool_t) = nullptr;
  int (*bus_request_name)(DBusConnection*, const char*, unsigned int, DBusError*) = nullptr;
  dbus_bool_t (*connection_register_object_path)(DBusConnection*, const char*,
                                                 const DBusObjectPathVTable*, void*) = nullptr;
  dbus_bool_t (*connection_read_write_dispatch)(DBusConnection*, int) = nullptr;
  dbus_bool_t (*connection_send)(DBusConnection*, DBusMessage*, std::uint32_t*) = nullptr;
  void (*connection_flush)(DBusConnection*) = nullptr;
  void (*connection_close)(DBusConnection*) = nullptr;
  void (*connection_unref)(DBusConnection*) = nullptr;
  dbus_bool_t (*message_is_method_call)(DBusMessage*, const char*, const char*) = nullptr;
  dbus_bool_t (*message_get_args)(DBusMessage*, DBusError*, int, ...) = nullptr;
  DBusMessage* (*message_new_method_return)(DBusMessage*) = nullptr;
  DBusMessage* (*message_new_error)(DBusMessage*, const char*, const char*) = nullptr;
  DBusMessage* (*message_new_signal)(const char*, const char*, const char*) = nullptr;
  void (*message_unref)(DBusMessage*) = nullptr;
  void (*message_iter_init_append)(DBusMessage*, DBusMessageIter*) = nullptr;
  dbus_bool_t (*message_iter_append_basic)(DBusMessageIter*, int, const void*) = nullptr;
  dbus_bool_t (*message_iter_open_container)(DBusMessageIter*, int, const char*,
                                             DBusMessageIter*) = nullptr;
  dbus_bool_t (*message_iter_close_container)(DBusMessageIter*, DBusMessageIter*) = nullptr;

  bool load() {
    handle = ::dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
    if (!handle) {
      handle = ::dlopen("libdbus-1.so", RTLD_LAZY | RTLD_LOCAL);
    }
    if (!handle) return false;
    auto sym = [&](auto& fn, const char* name) -> bool {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(::dlsym(handle, name));
      return fn != nullptr;
    };
    return sym(threads_init_default, "dbus_threads_init_default") &&
           sym(error_init, "dbus_error_init") &&
           sym(error_free, "dbus_error_free") &&
           sym(error_is_set, "dbus_error_is_set") &&
           sym(bus_get_private, "dbus_bus_get_private") &&
           sym(connection_set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect") &&
           sym(bus_request_name, "dbus_bus_request_name") &&
           sym(connection_register_object_path, "dbus_connection_register_object_path") &&
           sym(connection_read_write_dispatch, "dbus_connection_read_write_dispatch") &&
           sym(connection_send, "dbus_connection_send") &&
           sym(connection_flush, "dbus_connection_flush") &&
           sym(connection_close, "dbus_connection_close") &&
           sym(connection_unref, "dbus_connection_unref") &&
           sym(message_is_method_call, "dbus_message_is_method_call") &&
           sym(message_get_args, "dbus_message_get_args") &&
           sym(message_new_method_return, "dbus_message_new_method_return") &&
           sym(message_new_error, "dbus_message_new_error") &&
           sym(message_new_signal, "dbus_message_new_signal") &&
           sym(message_unref, "dbus_message_unref") &&
           sym(message_iter_init_append, "dbus_message_iter_init_append") &&
           sym(message_iter_append_basic, "dbus_message_iter_append_basic") &&
           sym(message_iter_open_container, "dbus_message_iter_open_container") &&
           sym(message_iter_close_container, "dbus_message_iter_close_container");
  }
};

constexpr const char* kIntrospectXml =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\"><arg name=\"data\" direction=\"out\" type=\"s\"/></method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Properties\">\n"
    "    <method name=\"Get\"><arg name=\"iface\" direction=\"in\" type=\"s\"/><arg name=\"prop\" direction=\"in\" type=\"s\"/><arg name=\"val\" direction=\"out\" type=\"v\"/></method>\n"
    "    <method name=\"GetAll\"><arg name=\"iface\" direction=\"in\" type=\"s\"/><arg name=\"props\" direction=\"out\" type=\"a{sv}\"/></method>\n"
    "    <method name=\"Set\"><arg name=\"iface\" direction=\"in\" type=\"s\"/><arg name=\"prop\" direction=\"in\" type=\"s\"/><arg name=\"val\" direction=\"in\" type=\"v\"/></method>\n"
    "    <signal name=\"PropertiesChanged\"><arg name=\"iface\" type=\"s\"/><arg name=\"changed\" type=\"a{sv}\"/><arg name=\"invalidated\" type=\"as\"/></signal>\n"
    "  </interface>\n"
    "  <interface name=\"org.mpris.MediaPlayer2\">\n"
    "    <method name=\"Raise\"/><method name=\"Quit\"/>\n"
    "    <property name=\"CanQuit\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanRaise\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"HasTrackList\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"Identity\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"DesktopEntry\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"SupportedUriSchemes\" type=\"as\" access=\"read\"/>\n"
    "    <property name=\"SupportedMimeTypes\" type=\"as\" access=\"read\"/>\n"
    "  </interface>\n"
    "  <interface name=\"org.mpris.MediaPlayer2.Player\">\n"
    "    <method name=\"Next\"/><method name=\"Previous\"/><method name=\"Pause\"/>\n"
    "    <method name=\"PlayPause\"/><method name=\"Stop\"/><method name=\"Play\"/>\n"
    "    <property name=\"PlaybackStatus\" type=\"s\" access=\"read\"/>\n"
    "    <property name=\"Metadata\" type=\"a{sv}\" access=\"read\"/>\n"
    "    <property name=\"Volume\" type=\"d\" access=\"readwrite\"/>\n"
    "    <property name=\"Rate\" type=\"d\" access=\"readwrite\"/>\n"
    "    <property name=\"MinimumRate\" type=\"d\" access=\"read\"/>\n"
    "    <property name=\"MaximumRate\" type=\"d\" access=\"read\"/>\n"
    "    <property name=\"CanGoNext\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanGoPrevious\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanPlay\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanPause\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanSeek\" type=\"b\" access=\"read\"/>\n"
    "    <property name=\"CanControl\" type=\"b\" access=\"read\"/>\n"
    "  </interface>\n"
    "</node>\n";

class MprisService {
 public:
  MprisService() = default;
  ~MprisService() { stop(); }

  void ensure_started() {
    std::lock_guard<std::mutex> lock(life_mu_);
    if (attempted_) return;
    attempted_ = true;
    if (!api_.load()) return;
    api_.threads_init_default();

    DBusError err{};
    api_.error_init(&err);
    conn_ = api_.bus_get_private(kDBusBusSession, &err);
    if (!conn_ || api_.error_is_set(&err)) {
      api_.error_free(&err);
      if (conn_) {
        api_.connection_close(conn_);
        api_.connection_unref(conn_);
        conn_ = nullptr;
      }
      return;
    }
    api_.connection_set_exit_on_disconnect(conn_, 0);
    api_.bus_request_name(conn_, "org.mpris.MediaPlayer2.ProgressiveRadio",
                          kDBusNameFlagDoNotQueue, &err);
    api_.error_free(&err);

    static const DBusObjectPathVTable kVtable = {
        nullptr,
        &MprisService::handle_message_trampoline,
        nullptr, nullptr, nullptr, nullptr,
    };
    api_.connection_register_object_path(conn_, "/org/mpris/MediaPlayer2", &kVtable, this);
    worker_ = std::jthread([this](std::stop_token st) { loop(st); });
  }

  void stop() {
    std::lock_guard<std::mutex> lock(life_mu_);
    if (worker_.joinable()) {
      worker_.request_stop();
      worker_.join();
    }
    if (conn_) {
      api_.connection_close(conn_);
      api_.connection_unref(conn_);
      conn_ = nullptr;
    }
  }

  void update_state(bool playing, std::string_view station, std::string_view track) {
    ensure_started();
    {
      std::lock_guard<std::mutex> lock(state_mu_);
      playing_ = playing;
      station_.assign(station);
      track_.assign(track);
      dirty_signal_ = true;
    }
  }

  void push_cmd(MediaCommand cmd) {
    std::lock_guard<std::mutex> lock(cmd_mu_);
    if (cmds_.size() >= 32) cmds_.pop_front();
    cmds_.push_back(cmd);
  }

  [[nodiscard]] MediaCommand take_cmd() {
    std::lock_guard<std::mutex> lock(cmd_mu_);
    if (cmds_.empty()) return MediaCommand::none;
    const MediaCommand cmd = cmds_.front();
    cmds_.pop_front();
    return cmd;
  }

 private:
  void append_variant_bool(DBusMessageIter* it, bool val) {
    DBusMessageIter v{};
    const dbus_bool_t b = val ? 1u : 0u;
    api_.message_iter_open_container(it, kDBusTypeVariant, "b", &v);
    api_.message_iter_append_basic(&v, kDBusTypeBoolean, &b);
    api_.message_iter_close_container(it, &v);
  }

  void append_variant_double(DBusMessageIter* it, double val) {
    DBusMessageIter v{};
    api_.message_iter_open_container(it, kDBusTypeVariant, "d", &v);
    api_.message_iter_append_basic(&v, kDBusTypeDouble, &val);
    api_.message_iter_close_container(it, &v);
  }

  void append_variant_string(DBusMessageIter* it, const char* s) {
    DBusMessageIter v{};
    api_.message_iter_open_container(it, kDBusTypeVariant, "s", &v);
    api_.message_iter_append_basic(&v, kDBusTypeString, &s);
    api_.message_iter_close_container(it, &v);
  }

  void append_variant_empty_str_array(DBusMessageIter* it) {
    DBusMessageIter v{};
    DBusMessageIter arr{};
    api_.message_iter_open_container(it, kDBusTypeVariant, "as", &v);
    api_.message_iter_open_container(&v, kDBusTypeArray, "s", &arr);
    api_.message_iter_close_container(&v, &arr);
    api_.message_iter_close_container(it, &v);
  }

  void append_metadata_variant(DBusMessageIter* it, const std::string& station,
                               const std::string& track) {
    DBusMessageIter v{};
    DBusMessageIter dict{};
    api_.message_iter_open_container(it, kDBusTypeVariant, "a{sv}", &v);
    api_.message_iter_open_container(&v, kDBusTypeArray, "{sv}", &dict);

    // mpris:trackid
    {
      DBusMessageIter entry{};
      DBusMessageIter ev{};
      const char* k = "mpris:trackid";
      const char* path = "/org/progressiveradio/track/live";
      api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
      api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
      api_.message_iter_open_container(&entry, kDBusTypeVariant, "o", &ev);
      api_.message_iter_append_basic(&ev, kDBusTypeObjectPath, &path);
      api_.message_iter_close_container(&entry, &ev);
      api_.message_iter_close_container(&dict, &entry);
    }
    // xesam:title
    {
      DBusMessageIter entry{};
      const char* k = "xesam:title";
      const std::string title_s = !track.empty() ? track : (!station.empty() ? station : "Progressive Radio");
      api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
      api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
      append_variant_string(&entry, title_s.c_str());
      api_.message_iter_close_container(&dict, &entry);
    }
    // xesam:artist (array of string)
    {
      DBusMessageIter entry{};
      DBusMessageIter ev{};
      DBusMessageIter arr{};
      const char* k = "xesam:artist";
      const std::string artist_s = !station.empty() ? station : "Progressive Radio";
      const char* artist_c = artist_s.c_str();
      api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
      api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
      api_.message_iter_open_container(&entry, kDBusTypeVariant, "as", &ev);
      api_.message_iter_open_container(&ev, kDBusTypeArray, "s", &arr);
      api_.message_iter_append_basic(&arr, kDBusTypeString, &artist_c);
      api_.message_iter_close_container(&ev, &arr);
      api_.message_iter_close_container(&entry, &ev);
      api_.message_iter_close_container(&dict, &entry);
    }
    // xesam:album
    {
      DBusMessageIter entry{};
      const char* k = "xesam:album";
      api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
      api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
      append_variant_string(&entry, "Progressive Radio");
      api_.message_iter_close_container(&dict, &entry);
    }

    api_.message_iter_close_container(&v, &dict);
    api_.message_iter_close_container(it, &v);
  }

  void append_dict_entry_bool(DBusMessageIter* dict, const char* key, bool val) {
    DBusMessageIter entry{};
    api_.message_iter_open_container(dict, kDBusTypeDictEntry, nullptr, &entry);
    api_.message_iter_append_basic(&entry, kDBusTypeString, &key);
    append_variant_bool(&entry, val);
    api_.message_iter_close_container(dict, &entry);
  }

  void append_dict_entry_double(DBusMessageIter* dict, const char* key, double val) {
    DBusMessageIter entry{};
    api_.message_iter_open_container(dict, kDBusTypeDictEntry, nullptr, &entry);
    api_.message_iter_append_basic(&entry, kDBusTypeString, &key);
    append_variant_double(&entry, val);
    api_.message_iter_close_container(dict, &entry);
  }

  void append_dict_entry_string(DBusMessageIter* dict, const char* key, const char* val) {
    DBusMessageIter entry{};
    api_.message_iter_open_container(dict, kDBusTypeDictEntry, nullptr, &entry);
    api_.message_iter_append_basic(&entry, kDBusTypeString, &key);
    append_variant_string(&entry, val);
    api_.message_iter_close_container(dict, &entry);
  }

  void emit_properties_changed(bool playing, const std::string& station, const std::string& track) {
    if (!conn_) return;
    DBusMessage* sig = api_.message_new_signal(
        "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "PropertiesChanged");
    if (!sig) return;
    DBusMessageIter it{};
    DBusMessageIter dict{};
    DBusMessageIter inv{};
    const char* iface = "org.mpris.MediaPlayer2.Player";
    api_.message_iter_init_append(sig, &it);
    api_.message_iter_append_basic(&it, kDBusTypeString, &iface);
    api_.message_iter_open_container(&it, kDBusTypeArray, "{sv}", &dict);
    append_dict_entry_string(&dict, "PlaybackStatus", playing ? "Playing" : "Stopped");
    {
      DBusMessageIter entry{};
      const char* k = "Metadata";
      api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
      api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
      append_metadata_variant(&entry, station, track);
      api_.message_iter_close_container(&dict, &entry);
    }
    api_.message_iter_close_container(&it, &dict);
    api_.message_iter_open_container(&it, kDBusTypeArray, "s", &inv);
    api_.message_iter_close_container(&it, &inv);
    api_.connection_send(conn_, sig, nullptr);
    api_.connection_flush(conn_);
    api_.message_unref(sig);
  }

  void loop(std::stop_token st) {
    while (!st.stop_requested()) {
      bool send_sig = false;
      bool playing = false;
      std::string station;
      std::string track;
      {
        std::lock_guard<std::mutex> lock(state_mu_);
        if (dirty_signal_) {
          dirty_signal_ = false;
          send_sig = true;
          playing = playing_;
          station = station_;
          track = track_;
        }
      }
      if (send_sig) {
        emit_properties_changed(playing, station, track);
      }
      if (!api_.connection_read_write_dispatch(conn_, 50)) {
        break;
      }
    }
  }

  static int handle_message_trampoline(DBusConnection* conn, DBusMessage* msg, void* user) {
    return static_cast<MprisService*>(user)->handle_message(conn, msg);
  }

  int handle_message(DBusConnection* conn, DBusMessage* msg) {
    if (api_.message_is_method_call(msg, "org.freedesktop.DBus.Introspectable", "Introspect")) {
      DBusMessage* reply = api_.message_new_method_return(msg);
      if (reply) {
        DBusMessageIter it{};
        api_.message_iter_init_append(reply, &it);
        const char* xml = kIntrospectXml;
        api_.message_iter_append_basic(&it, kDBusTypeString, &xml);
        api_.connection_send(conn, reply, nullptr);
        api_.connection_flush(conn);
        api_.message_unref(reply);
      }
      return kDBusHandlerHandled;
    }

    auto send_empty_reply = [&]() {
      DBusMessage* reply = api_.message_new_method_return(msg);
      if (reply) {
        api_.connection_send(conn, reply, nullptr);
        api_.connection_flush(conn);
        api_.message_unref(reply);
      }
    };

    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Play")) {
      push_cmd(MediaCommand::play);
      send_empty_reply();
      return kDBusHandlerHandled;
    }
    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Pause") ||
        api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Stop")) {
      push_cmd(MediaCommand::stop);
      send_empty_reply();
      return kDBusHandlerHandled;
    }
    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "PlayPause")) {
      push_cmd(MediaCommand::toggle_play_pause);
      send_empty_reply();
      return kDBusHandlerHandled;
    }
    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Next")) {
      push_cmd(MediaCommand::next_station);
      send_empty_reply();
      return kDBusHandlerHandled;
    }
    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2.Player", "Previous")) {
      push_cmd(MediaCommand::previous_station);
      send_empty_reply();
      return kDBusHandlerHandled;
    }
    if (api_.message_is_method_call(msg, "org.mpris.MediaPlayer2", "Raise") ||
        api_.message_is_method_call(msg, "org.mpris.MediaPlayer2", "Quit")) {
      send_empty_reply();
      return kDBusHandlerHandled;
    }

    if (api_.message_is_method_call(msg, "org.freedesktop.DBus.Properties", "Set")) {
      send_empty_reply();
      return kDBusHandlerHandled;
    }

    if (api_.message_is_method_call(msg, "org.freedesktop.DBus.Properties", "Get")) {
      const char* iface = nullptr;
      const char* prop = nullptr;
      DBusError err{};
      api_.error_init(&err);
      if (!api_.message_get_args(msg, &err, kDBusTypeString, &iface, kDBusTypeString, &prop, 0)) {
        api_.error_free(&err);
        return kDBusHandlerNotYetHandled;
      }
      api_.error_free(&err);
      const std::string_view ifv = iface ? iface : "";
      const std::string_view prv = prop ? prop : "";

      bool playing = false;
      std::string station;
      std::string track;
      {
        std::lock_guard<std::mutex> lock(state_mu_);
        playing = playing_;
        station = station_;
        track = track_;
      }

      DBusMessage* reply = api_.message_new_method_return(msg);
      if (!reply) return kDBusHandlerHandled;
      DBusMessageIter it{};
      api_.message_iter_init_append(reply, &it);
      bool handled = true;
      if (ifv == "org.mpris.MediaPlayer2") {
        if (prv == "CanQuit" || prv == "CanRaise" || prv == "HasTrackList") {
          append_variant_bool(&it, false);
        } else if (prv == "Identity") {
          append_variant_string(&it, "Progressive Radio");
        } else if (prv == "DesktopEntry") {
          append_variant_string(&it, "progressive-radio");
        } else if (prv == "SupportedUriSchemes" || prv == "SupportedMimeTypes") {
          append_variant_empty_str_array(&it);
        } else {
          handled = false;
        }
      } else if (ifv == "org.mpris.MediaPlayer2.Player") {
        if (prv == "PlaybackStatus") {
          append_variant_string(&it, playing ? "Playing" : "Stopped");
        } else if (prv == "Metadata") {
          append_metadata_variant(&it, station, track);
        } else if (prv == "Volume" || prv == "Rate" || prv == "MinimumRate" || prv == "MaximumRate") {
          append_variant_double(&it, 1.0);
        } else if (prv == "CanGoNext" || prv == "CanGoPrevious" || prv == "CanPlay" ||
                   prv == "CanPause" || prv == "CanControl") {
          append_variant_bool(&it, true);
        } else if (prv == "CanSeek") {
          append_variant_bool(&it, false);
        } else {
          handled = false;
        }
      } else {
        handled = false;
      }
      if (!handled) {
        api_.message_unref(reply);
        reply = api_.message_new_error(msg, "org.freedesktop.DBus.Error.UnknownProperty",
                                       "Unknown property");
      }
      if (reply) {
        api_.connection_send(conn, reply, nullptr);
        api_.connection_flush(conn);
        api_.message_unref(reply);
      }
      return kDBusHandlerHandled;
    }

    if (api_.message_is_method_call(msg, "org.freedesktop.DBus.Properties", "GetAll")) {
      const char* iface = nullptr;
      DBusError err{};
      api_.error_init(&err);
      if (!api_.message_get_args(msg, &err, kDBusTypeString, &iface, 0)) {
        api_.error_free(&err);
        return kDBusHandlerNotYetHandled;
      }
      api_.error_free(&err);
      const std::string_view ifv = iface ? iface : "";

      bool playing = false;
      std::string station;
      std::string track;
      {
        std::lock_guard<std::mutex> lock(state_mu_);
        playing = playing_;
        station = station_;
        track = track_;
      }

      DBusMessage* reply = api_.message_new_method_return(msg);
      if (reply) {
        DBusMessageIter it{};
        DBusMessageIter dict{};
        api_.message_iter_init_append(reply, &it);
        api_.message_iter_open_container(&it, kDBusTypeArray, "{sv}", &dict);
        if (ifv == "org.mpris.MediaPlayer2") {
          append_dict_entry_bool(&dict, "CanQuit", false);
          append_dict_entry_bool(&dict, "CanRaise", false);
          append_dict_entry_bool(&dict, "HasTrackList", false);
          append_dict_entry_string(&dict, "Identity", "Progressive Radio");
          append_dict_entry_string(&dict, "DesktopEntry", "progressive-radio");
        } else if (ifv == "org.mpris.MediaPlayer2.Player") {
          append_dict_entry_string(&dict, "PlaybackStatus", playing ? "Playing" : "Stopped");
          {
            DBusMessageIter entry{};
            const char* k = "Metadata";
            api_.message_iter_open_container(&dict, kDBusTypeDictEntry, nullptr, &entry);
            api_.message_iter_append_basic(&entry, kDBusTypeString, &k);
            append_metadata_variant(&entry, station, track);
            api_.message_iter_close_container(&dict, &entry);
          }
          append_dict_entry_double(&dict, "Volume", 1.0);
          append_dict_entry_double(&dict, "Rate", 1.0);
          append_dict_entry_double(&dict, "MinimumRate", 1.0);
          append_dict_entry_double(&dict, "MaximumRate", 1.0);
          append_dict_entry_bool(&dict, "CanGoNext", true);
          append_dict_entry_bool(&dict, "CanGoPrevious", true);
          append_dict_entry_bool(&dict, "CanPlay", true);
          append_dict_entry_bool(&dict, "CanPause", true);
          append_dict_entry_bool(&dict, "CanSeek", false);
          append_dict_entry_bool(&dict, "CanControl", true);
        }
        api_.message_iter_close_container(&it, &dict);
        api_.connection_send(conn, reply, nullptr);
        api_.connection_flush(conn);
        api_.message_unref(reply);
      }
      return kDBusHandlerHandled;
    }

    return kDBusHandlerNotYetHandled;
  }

  std::mutex life_mu_;
  bool attempted_ = false;
  DBusApi api_;
  DBusConnection* conn_ = nullptr;
  std::jthread worker_;

  std::mutex state_mu_;
  bool playing_ = false;
  std::string station_;
  std::string track_;
  bool dirty_signal_ = false;

  std::mutex cmd_mu_;
  std::deque<MediaCommand> cmds_;
};

MprisService& mpris() {
  static MprisService instance;
  return instance;
}

}  // namespace

export namespace pradio::platform {

[[nodiscard]] MediaCommand take_media_command() noexcept {
  return mpris().take_cmd();
}

[[nodiscard]] bool has_system_volume_control() noexcept {
  return false;
}

[[nodiscard]] double get_system_media_volume() noexcept {
  return 0.85;
}

void set_system_media_volume(double fraction) noexcept {
  (void)fraction;
}

void set_keep_screen_on(bool keep_on) noexcept {
  if (keep_on) {
    (void)SDL_DisableScreenSaver();
  } else {
    (void)SDL_EnableScreenSaver();
  }
}

void set_background_playback_active(bool playing, std::string_view station_name,
                                    std::string_view track_title) noexcept {
  mpris().update_state(playing, station_name, track_title);
}

[[nodiscard]] bool set_clipboard_text(std::string_view text) noexcept {
  const std::string copy(text);
  return SDL_SetClipboardText(copy.c_str());
}

}  // namespace pradio::platform
