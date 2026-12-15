// SPDX-License-Identifier: AGPL-3.0-only
// pradio.config: cross-platform data/cache directories, atomic file I/O,
// settings/library persistence, and curated starter radio library.
export module pradio.config;

import std;
import pradio.core;
import pradio.json;

export namespace pradio::config {

std::filesystem::path app_data_dir();
std::filesystem::path app_cache_dir();

std::expected<void, std::string> write_file_atomic(const std::filesystem::path& path, std::string_view content);
std::optional<std::string> read_file_text(const std::filesystem::path& path);

AppSettings load_settings();
std::expected<void, std::string> save_settings(const AppSettings& settings);

LibraryState load_library();
std::expected<void, std::string> save_library(const LibraryState& library);
LibraryState default_starter_library();

}  // namespace pradio::config

namespace pradio::config {

namespace {

[[nodiscard]] std::optional<std::string> get_env_non_empty(const char* name) {
  const char* value = std::getenv(name);
  if (value == nullptr || value[0] == '\0') {
    return std::nullopt;
  }
  return std::string(value);
}

[[nodiscard]] std::string make_starter_station(
    std::string_view name,
    std::string_view stream_url,
    std::string_view homepage,
    std::string_view favicon_url,
    std::string_view country,
    std::string_view language,
    std::vector<std::string> tags,
    std::string_view codec,
    std::int32_t bitrate,
    std::int32_t votes = 0) {
  Station st;
  st.id = make_station_id(stream_url);
  st.name = std::string(name);
  st.stream_url = std::string(stream_url);
  st.homepage = std::string(homepage);
  st.favicon_url = std::string(favicon_url);
  st.country = std::string(country);
  st.language = std::string(language);
  st.tags = std::move(tags);
  st.codec = std::string(codec);
  st.bitrate = bitrate;
  st.votes = votes;
  st.is_custom = false;
  return st;
}

}  // namespace

std::filesystem::path app_data_dir() {
  if (const auto xdg = get_env_non_empty("XDG_CONFIG_HOME")) {
    return std::filesystem::path(*xdg) / "progressive-radio";
  }
  if (const auto appdata = get_env_non_empty("APPDATA")) {
    return std::filesystem::path(*appdata) / "progressive-radio";
  }
  if (const auto home = get_env_non_empty("HOME")) {
    return std::filesystem::path(*home) / ".config" / "progressive-radio";
  }
  return std::filesystem::path(".progressive-radio");
}

std::filesystem::path app_cache_dir() {
  if (const auto xdg = get_env_non_empty("XDG_CACHE_HOME")) {
    return std::filesystem::path(*xdg) / "progressive-radio";
  }
  if (const auto local = get_env_non_empty("LOCALAPPDATA")) {
    return std::filesystem::path(*local) / "progressive-radio" / "cache";
  }
  if (const auto home = get_env_non_empty("HOME")) {
    return std::filesystem::path(*home) / ".cache" / "progressive-radio";
  }
  return std::filesystem::path(".progressive-radio") / "cache";
}

std::expected<void, std::string> write_file_atomic(const std::filesystem::path& path, std::string_view content) {
  if (path.empty()) {
    return std::unexpected(std::string("write_file_atomic: empty destination path"));
  }

  const std::filesystem::path parent = path.parent_path();
  if (!parent.empty()) {
    std::error_code mkdir_ec;
    std::filesystem::create_directories(parent, mkdir_ec);
    if (mkdir_ec && !std::filesystem::exists(parent)) {
      return std::unexpected(std::format("failed to create directory '{}': {}",
                                         parent.string(), mkdir_ec.message()));
    }
  }

  const std::string filename = path.filename().string();
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path tmp_path =
      parent.empty()
          ? std::filesystem::path(filename + ".tmp." + std::to_string(stamp))
          : parent / (filename + ".tmp." + std::to_string(stamp));

  {
    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
      return std::unexpected(std::format("failed to open temporary file '{}' for writing", tmp_path.string()));
    }
    if (!content.empty()) {
      out.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    out.flush();
    if (!out.good()) {
      out.close();
      std::error_code rm_ec;
      std::filesystem::remove(tmp_path, rm_ec);
      return std::unexpected(std::format("failed to write temporary file '{}'", tmp_path.string()));
    }
    out.close();
  }

  std::error_code rename_ec;
  std::filesystem::rename(tmp_path, path, rename_ec);
  if (rename_ec) {
    // On platforms where rename does not replace an existing target, remove then retry.
    std::error_code rm_ec;
    std::filesystem::remove(path, rm_ec);
    rename_ec.clear();
    std::filesystem::rename(tmp_path, path, rename_ec);
    if (rename_ec) {
      std::error_code cleanup_ec;
      std::filesystem::remove(tmp_path, cleanup_ec);
      return std::unexpected(std::format("failed to rename '{}' to '{}': {}",
                                         tmp_path.string(), path.string(), rename_ec.message()));
    }
  }

  return {};
}

std::optional<std::string> read_file_text(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return std::nullopt;
  }
  in.seekg(0, std::ios::end);
  const std::streampos size = in.tellg();
  if (size < 0) {
    in.clear();
    in.seekg(0, std::ios::beg);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (!in.good() && !in.eof()) {
      return std::nullopt;
    }
    return buffer.str();
  }
  std::string text(static_cast<std::size_t>(size), '\0');
  in.seekg(0, std::ios::beg);
  if (!text.empty()) {
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (in.gcount() != static_cast<std::streamsize>(text.size())) {
      text.resize(static_cast<std::size_t>(in.gcount()));
    }
  }
  return text;
}

AppSettings load_settings() {
  const std::filesystem::path path = app_data_dir() / "settings.json";
  const auto raw = read_file_text(path);
  if (!raw) {
    return AppSettings{};
  }
  auto parsed = json::parse_settings(*raw);
  if (!parsed) {
    return AppSettings{};
  }
  return std::move(*parsed);
}

std::expected<void, std::string> save_settings(const AppSettings& settings) {
  const std::string encoded = json::serialize_settings(settings);
  return write_file_atomic(app_data_dir() / "settings.json", encoded);
}

LibraryState default_starter_library() {
  LibraryState lib;

  const Station groove_salad = make_starter_station(
      "SomaFM Groove Salad",
      "https://ice1.somafm.com/groovesalad-128-mp3",
      "https://somafm.com/groovesalad/",
      "https://somafm.com/img3/groovesalad-400.png",
      "United States",
      "English",
      {"ambient", "downtempo", "electronica", "chillout"},
      "MP3",
      128,
      950);

  const Station drone_zone = make_starter_station(
      "SomaFM Drone Zone",
      "https://ice1.somafm.com/dronezone-128-mp3",
      "https://somafm.com/dronezone/",
      "https://somafm.com/img3/dronezone-400.png",
      "United States",
      "English",
      {"ambient", "space", "drone", "focus"},
      "MP3",
      128,
      820);

  const Station defcon_radio = make_starter_station(
      "SomaFM DEF CON Radio",
      "https://ice1.somafm.com/defcon-128-mp3",
      "https://somafm.com/defcon/",
      "https://somafm.com/img3/defcon-400.png",
      "United States",
      "English",
      {"electronic", "synth", "hacker", "techno"},
      "MP3",
      128,
      740);

  const Station rp_main = make_starter_station(
      "Radio Paradise Main Mix",
      "https://stream.radioparadise.com/mp3-128",
      "https://radioparadise.com/",
      "https://radioparadise.com/favicon.ico",
      "United States",
      "English",
      {"eclectic", "rock", "indie", "progressive"},
      "MP3",
      128,
      1100);

  const Station rp_mellow = make_starter_station(
      "Radio Paradise Mellow Mix",
      "https://stream.radioparadise.com/mellow-128",
      "https://radioparadise.com/mellow",
      "https://radioparadise.com/favicon.ico",
      "United States",
      "English",
      {"mellow", "chill", "acoustic", "focus"},
      "MP3",
      128,
      890);

  const Station fip = make_starter_station(
      "FIP",
      "https://icecast.radiofrance.fr/fip-midfi.mp3",
      "https://www.radiofrance.fr/fip",
      "https://www.radiofrance.fr/favicon.ico",
      "France",
      "French",
      {"eclectic", "jazz", "electronic", "world"},
      "MP3",
      128,
      930);

  const Station nightride = make_starter_station(
      "Nightride FM",
      "https://stream.nightride.fm/nightride.mp3",
      "https://nightride.fm/",
      "https://nightride.fm/icons/logo.svg",
      "United States",
      "English",
      {"synthwave", "retrowave", "electronic"},
      "MP3",
      128,
      680);

  const Station kexp = make_starter_station(
      "KEXP 90.3 FM",
      "https://kexp-mp3-128.streamguys1.com/kexp128.mp3",
      "https://www.kexp.org/",
      "https://www.kexp.org/favicon.ico",
      "United States",
      "English",
      {"indie", "alternative", "public-radio", "rock"},
      "MP3",
      128,
      860);

  lib.saved_stations = {
      groove_salad,
      drone_zone,
      defcon_radio,
      rp_main,
      rp_mellow,
      fip,
      nightride,
      kexp,
  };

  lib.folders = {
      FavoriteFolder{
          .id = "default",
          .name = "Favorites",
          .station_ids = {groove_salad.id, rp_main.id, fip.id, kexp.id},
      },
      FavoriteFolder{
          .id = "discovery",
          .name = "Discovery",
          .station_ids = {defcon_radio.id, rp_mellow.id, nightride.id},
      },
      FavoriteFolder{
          .id = "focus",
          .name = "Focus",
          .station_ids = {drone_zone.id, rp_mellow.id, fip.id},
      },
  };

  return lib;
}

LibraryState load_library() {
  const std::filesystem::path path = app_data_dir() / "library.json";
  const auto raw = read_file_text(path);
  if (!raw) {
    return default_starter_library();
  }
  auto parsed = json::parse_library(*raw);
  if (!parsed) {
    return default_starter_library();
  }
  if (parsed->saved_stations.empty() && parsed->folders.empty()) {
    return default_starter_library();
  }
  return std::move(*parsed);
}

std::expected<void, std::string> save_library(const LibraryState& library) {
  const std::string encoded = json::serialize_library(library);
  return write_file_atomic(app_data_dir() / "library.json", encoded);
}

}  // namespace pradio::config
