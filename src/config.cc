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

AppSettings default_settings();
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

[[nodiscard]] Station make_starter_station(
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

AppSettings default_settings() {
  return AppSettings{};
}

AppSettings load_settings() {
  const std::filesystem::path path = app_data_dir() / "settings.json";
  const auto raw = read_file_text(path);
  if (!raw) {
    return default_settings();
  }
  auto parsed = json::parse_settings(*raw);
  if (!parsed) {
    return default_settings();
  }
  return std::move(*parsed);
}

std::expected<void, std::string> save_settings(const AppSettings& settings) {
  const std::string encoded = json::serialize_settings(settings);
  return write_file_atomic(app_data_dir() / "settings.json", encoded);
}

LibraryState default_starter_library() {
  LibraryState lib;

  // Electronic & Chill (United States, Germany, France, UK, Australia).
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

  const Station sunshine_live = make_starter_station(
      "Sunshine Live",
      "https://stream.sunshine-live.de/sp7/mp3-128/stream.mp3",
      "https://www.sunshine-live.de/",
      "https://www.sunshine-live.de/favicon.ico",
      "Germany",
      "German",
      {"electronic", "techno", "dance"},
      "MP3",
      128,
      520);

  const Station sbs_chill = make_starter_station(
      "SBS Chill",
      "https://sbs-ice.streamguys1.com/sbschill",
      "https://www.sbs.com.au/audio/chill",
      "https://www.sbs.com.au/favicon.ico",
      "Australia",
      "English",
      {"chill", "ambient", "electronic", "downtempo"},
      "AAC",
      128,
      460);

  // Jazz & Classical (Switzerland, France, UK, Canada, Japan, Netherlands, Norway).
  const Station radio_swiss_jazz = make_starter_station(
      "Radio Swiss Jazz",
      "https://stream.srg-ssr.ch/m/rsj/mp3_128",
      "https://www.radioswissjazz.ch/",
      "https://www.radioswissjazz.ch/favicon.ico",
      "Switzerland",
      "Multilingual",
      {"jazz", "swing", "soul"},
      "MP3",
      128,
      910);

  const Station radio_swiss_classic = make_starter_station(
      "Radio Swiss Classic",
      "https://stream.srg-ssr.ch/m/rsc_de/mp3_128",
      "https://www.radioswissclassic.ch/",
      "https://www.radioswissclassic.ch/favicon.ico",
      "Switzerland",
      "German",
      {"classical", "opera", "orchestral"},
      "MP3",
      128,
      870);

  const Station france_musique = make_starter_station(
      "France Musique",
      "https://icecast.radiofrance.fr/francemusique-midfi.mp3",
      "https://www.radiofrance.fr/francemusique",
      "https://www.radiofrance.fr/favicon.ico",
      "France",
      "French",
      {"classical", "jazz", "opera"},
      "MP3",
      128,
      850);

  const Station tsf_jazz = make_starter_station(
      "TSF Jazz",
      "https://tsfjazz.ice.infomaniak.ch/tsfjazz-high.mp3",
      "https://www.tsfjazz.com/",
      "https://www.tsfjazz.com/favicon.ico",
      "France",
      "French",
      {"jazz", "soul"},
      "MP3",
      128,
      810);

  const Station classic_fm = make_starter_station(
      "Classic FM",
      "https://media-ice.musicradio.com/ClassicFMMP3",
      "https://www.classicfm.com/",
      "https://www.classicfm.com/favicon.ico",
      "United Kingdom",
      "English",
      {"classical", "opera", "orchestral"},
      "MP3",
      128,
      790);

  const Station jazz_fm91 = make_starter_station(
      "Jazz.FM91",
      "https://jazzfm91.streamb.live/SB00009",
      "https://jazz.fm/",
      "https://jazz.fm/favicon.ico",
      "Canada",
      "English",
      {"jazz", "soul", "eclectic"},
      "MP3",
      128,
      760);

  const Station shonan_beach_fm = make_starter_station(
      "Shonan Beach FM",
      "https://shonanbeachfm.out.airtime.pro/shonanbeachfm_a",
      "https://www.shonanbeachfm.com/",
      "https://www.shonanbeachfm.com/favicon.ico",
      "Japan",
      "Japanese",
      {"jazz", "easy-listening", "beach", "world"},
      "MP3",
      128,
      710);

  const Station npo_radio4 = make_starter_station(
      "NPO Radio 4",
      "https://icecast.omroep.nl/radio4-bb-mp3",
      "https://www.nporadio4.nl/",
      "https://www.nporadio4.nl/favicon.ico",
      "Netherlands",
      "Dutch",
      {"classical", "opera", "orchestral"},
      "MP3",
      192,
      690);

  const Station nrk_p2 = make_starter_station(
      "NRK P2",
      "https://lyd.nrk.no/nrk_radio_p2_mp3_h",
      "https://radio.nrk.no/direkte/p2",
      "https://www.nrk.no/favicon.ico",
      "Norway",
      "Norwegian",
      {"culture", "classical", "talk", "public-radio"},
      "MP3",
      128,
      640);

  // Indie & Eclectic (United States, France, Germany).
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
      "AAC",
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

  const Station fluxfm = make_starter_station(
      "FluxFM Berlin",
      "https://streams.fluxfm.de/FluxFM/mp3-128/",
      "https://www.fluxfm.de/",
      "https://www.fluxfm.de/favicon.ico",
      "Germany",
      "German",
      {"indie", "alternative", "electronic", "berlin"},
      "MP3",
      128,
      780);

  const Station somafm_indiepop = make_starter_station(
      "SomaFM Indie Pop Rocks",
      "https://ice1.somafm.com/indiepop-128-mp3",
      "https://somafm.com/indiepop/",
      "https://somafm.com/img3/indiepop-400.png",
      "United States",
      "English",
      {"indie", "pop", "alternative"},
      "MP3",
      128,
      730);

  const Station radio_nova = make_starter_station(
      "Radio Nova",
      "https://novazz.ice.infomaniak.ch/novazz-128.mp3",
      "https://www.nova.fr/",
      "https://www.nova.fr/favicon.ico",
      "France",
      "French",
      {"eclectic", "world", "electronic", "discovery"},
      "MP3",
      128,
      700);

  // News & World (France, Germany, UK).
  const Station france_info = make_starter_station(
      "France Info",
      "https://icecast.radiofrance.fr/franceinfo-midfi.mp3",
      "https://www.radiofrance.fr/franceinfo",
      "https://www.radiofrance.fr/favicon.ico",
      "France",
      "French",
      {"news", "public-radio", "world"},
      "MP3",
      128,
      840);

  const Station deutschlandfunk = make_starter_station(
      "Deutschlandfunk",
      "https://st01.sslstream.dlf.de/dlf/01/128/mp3/stream.mp3",
      "https://www.deutschlandfunk.de/",
      "https://www.deutschlandfunk.de/favicon.ico",
      "Germany",
      "German",
      {"news", "culture", "public-radio", "world"},
      "MP3",
      128,
      830);

  const Station bbc_world_service = make_starter_station(
      "BBC World Service",
      "https://stream.live.vc.bbcmedia.co.uk/bbc_world_service",
      "https://www.bbc.co.uk/worldserviceradio",
      "https://www.bbc.co.uk/favicon.ico",
      "United Kingdom",
      "English",
      {"news", "world", "talk", "public-radio"},
      "MP3",
      128,
      980);

  const Station nts_radio1 = make_starter_station(
      "NTS Radio 1",
      "https://stream-relay-geo.ntslive.net/stream",
      "https://www.nts.live/radio/live/1",
      "https://www.nts.live/favicon.ico",
      "United Kingdom",
      "English",
      {"eclectic", "electronic", "indie", "world"},
      "MP3",
      320,
      900);

  const Station nts_radio2 = make_starter_station(
      "NTS Radio 2",
      "https://stream-relay-geo.ntslive.net/stream2",
      "https://www.nts.live/radio/live/2",
      "https://www.nts.live/favicon.ico",
      "United Kingdom",
      "English",
      {"eclectic", "soul", "jazz", "world"},
      "MP3",
      320,
      880);

  lib.saved_stations = {
      groove_salad,
      drone_zone,
      defcon_radio,
      nightride,
      sunshine_live,
      sbs_chill,
      radio_swiss_jazz,
      radio_swiss_classic,
      france_musique,
      tsf_jazz,
      classic_fm,
      jazz_fm91,
      shonan_beach_fm,
      npo_radio4,
      nrk_p2,
      rp_main,
      rp_mellow,
      fip,
      kexp,
      fluxfm,
      somafm_indiepop,
      radio_nova,
      france_info,
      deutschlandfunk,
      bbc_world_service,
      nts_radio1,
      nts_radio2,
  };

  lib.folders = {
      FavoriteFolder{
          .id = "default",
          .name = "Favorites",
          .station_ids = {
              fip.id,
              radio_swiss_jazz.id,
              bbc_world_service.id,
              fluxfm.id,
              shonan_beach_fm.id,
              kexp.id,
              jazz_fm91.id,
              nts_radio1.id,
              npo_radio4.id,
              sbs_chill.id,
          },
      },
      FavoriteFolder{
          .id = "electronic",
          .name = "Electronic & Chill",
          .station_ids = {
              groove_salad.id,
              drone_zone.id,
              defcon_radio.id,
              nightride.id,
              sunshine_live.id,
              nts_radio2.id,
              radio_nova.id,
          },
      },
      FavoriteFolder{
          .id = "jazz_classical",
          .name = "Jazz & Classical",
          .station_ids = {
              radio_swiss_jazz.id,
              radio_swiss_classic.id,
              france_musique.id,
              tsf_jazz.id,
              classic_fm.id,
              jazz_fm91.id,
              shonan_beach_fm.id,
              npo_radio4.id,
              nrk_p2.id,
          },
      },
      FavoriteFolder{
          .id = "indie_rock",
          .name = "Indie & Eclectic",
          .station_ids = {
              kexp.id,
              rp_main.id,
              rp_mellow.id,
              fluxfm.id,
              somafm_indiepop.id,
              nts_radio1.id,
              fip.id,
          },
      },
      FavoriteFolder{
          .id = "news_world",
          .name = "News & World",
          .station_ids = {
              france_info.id,
              deutschlandfunk.id,
              bbc_world_service.id,
              nts_radio2.id,
              radio_nova.id,
          },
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
