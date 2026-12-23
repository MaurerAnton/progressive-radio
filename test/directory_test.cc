// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.directory;

import std;
import pradio.core;
import pradio.directory;

using namespace pradio;
using namespace pradio::directory;

PRADIO_TEST(directory, mirrors_and_url_builders) {
  const auto mirrors = fallback_mirrors();
  EXPECT_GE(mirrors.size(), 3u);
  for (const auto& m : mirrors) {
    EXPECT_TRUE(m.starts_with("https://"));
  }

  SearchFilter f;
  f.query = "ambient chill";
  f.country = "Germany";
  f.language = "english";
  f.tag = "lo-fi";
  f.order = "votes";
  f.limit = 25;
  f.offset = 10;

  const std::string search_url = build_search_url("https://de1.api.radio-browser.info", f);
  EXPECT_NE(search_url.find("/json/stations/search?"), std::string::npos);
  EXPECT_NE(search_url.find("name=ambient%20chill"), std::string::npos);
  EXPECT_NE(search_url.find("country=Germany"), std::string::npos);
  EXPECT_NE(search_url.find("tag=lo-fi"), std::string::npos);
  EXPECT_NE(search_url.find("hidebroken=true"), std::string::npos);
  EXPECT_NE(search_url.find("limit=25"), std::string::npos);
  EXPECT_NE(search_url.find("offset=10"), std::string::npos);

  const std::string top_voted = build_top_voted_url("https://de1.api.radio-browser.info/", 30);
  EXPECT_NE(top_voted.find("/json/stations/topvote/30"), std::string::npos);
  EXPECT_NE(top_voted.find("hidebroken=true"), std::string::npos);

  const std::string top_clicked = build_top_clicked_url("https://de1.api.radio-browser.info", 20);
  EXPECT_NE(top_clicked.find("/json/stations/topclick/20"), std::string::npos);
  EXPECT_NE(top_clicked.find("hidebroken=true"), std::string::npos);
}

PRADIO_TEST(directory, search_url_exact_flags_and_ordering) {
  SearchFilter f;
  f.country = "United States";
  f.country_code = "US";
  f.language = "english";
  f.tag = "ambient";
  f.order = "name";
  f.reverse = false;
  f.limit = 50;
  f.offset = 20;

  const std::string url = build_search_url("https://de2.api.radio-browser.info/", f);
  EXPECT_TRUE(url.starts_with("https://de2.api.radio-browser.info/json/stations/search?"));
  EXPECT_NE(url.find("hidebroken=true"), std::string::npos);
  EXPECT_NE(url.find("country=United%20States"), std::string::npos);
  EXPECT_NE(url.find("countryExact=true"), std::string::npos);
  EXPECT_NE(url.find("countrycode=US"), std::string::npos);
  EXPECT_NE(url.find("countrycodeExact=true"), std::string::npos);
  EXPECT_NE(url.find("language=english"), std::string::npos);
  EXPECT_NE(url.find("languageExact=true"), std::string::npos);
  EXPECT_NE(url.find("tag=ambient"), std::string::npos);
  EXPECT_NE(url.find("tagExact=true"), std::string::npos);
  EXPECT_NE(url.find("order=name"), std::string::npos);
  EXPECT_NE(url.find("reverse=false"), std::string::npos);
  EXPECT_NE(url.find("limit=50"), std::string::npos);
  EXPECT_NE(url.find("offset=20"), std::string::npos);

  // Verify default votes search emits descending ordering and clamps invalid bounds.
  SearchFilter clamped;
  clamped.order = "votes";
  clamped.reverse = true;
  clamped.limit = 5000;
  clamped.offset = -7;
  const std::string clamped_url = build_search_url("https://fi1.api.radio-browser.info", clamped);
  EXPECT_NE(clamped_url.find("order=votes"), std::string::npos);
  EXPECT_NE(clamped_url.find("reverse=true"), std::string::npos);
  EXPECT_NE(clamped_url.find("limit=1000"), std::string::npos);
  EXPECT_NE(clamped_url.find("offset=0"), std::string::npos);
}

PRADIO_TEST(directory, search_url_votes_min_and_sort_orders) {
  SearchFilter f;
  f.votes_min = 250;
  f.order = "country";
  const std::string url = build_search_url("https://all.api.radio-browser.info", f);
  EXPECT_NE(url.find("&votesMin=250"), std::string::npos);
  EXPECT_NE(url.find("&order=country"), std::string::npos);

  Station a;
  a.id = "a"; a.name = "Alpha"; a.country = "Germany"; a.language = "German"; a.tags = {"jazz"};
  a.votes = 100; a.bitrate = 128;
  Station b;
  b.id = "b"; b.name = "Beta"; b.country = "Algeria"; b.language = "Arabic"; b.tags = {"rai"};
  b.votes = 800; b.bitrate = 320;
  const std::vector<Station> catalog = {a, b};

  SearchFilter votes;
  votes.votes_min = 500;
  const auto filtered = filter_catalog_local(catalog, votes);
  EXPECT_EQ(filtered.size(), std::size_t{1});
  if (!filtered.empty()) {
    EXPECT_EQ(filtered.front().id, "b");
  }

  SearchFilter qtag;
  qtag.query = "jazz";
  const auto by_tag = filter_catalog_local(catalog, qtag);
  EXPECT_EQ(by_tag.size(), std::size_t{1});
  if (!by_tag.empty()) {
    EXPECT_EQ(by_tag.front().id, "a");
  }
}

PRADIO_TEST(directory, search_url_codec_bitrate_https) {
  SearchFilter f;
  f.codec = "AAC+";
  f.bitrate_min = 128;
  f.https_only = true;
  f.order = "clickcount";

  const std::string url = build_search_url("https://de1.api.radio-browser.info/", f);
  EXPECT_NE(url.find("&codec=AAC%2B"), std::string::npos);
  EXPECT_NE(url.find("&bitrateMin=128"), std::string::npos);
  EXPECT_NE(url.find("&is_https=true"), std::string::npos);
  EXPECT_NE(url.find("&order=clickcount"), std::string::npos);

  SearchFilter defaults;
  const std::string plain = build_search_url("https://de1.api.radio-browser.info", defaults);
  EXPECT_EQ(plain.find("codec="), std::string::npos);
  EXPECT_EQ(plain.find("bitrateMin="), std::string::npos);
  EXPECT_EQ(plain.find("is_https="), std::string::npos);
}

PRADIO_TEST(directory, facet_url_builders) {
  EXPECT_EQ(build_countries_url("https://all.api.radio-browser.info/"),
            "https://all.api.radio-browser.info/json/countries?hidebroken=true");
  EXPECT_EQ(build_languages_url("https://de1.api.radio-browser.info"),
            "https://de1.api.radio-browser.info/json/languages?hidebroken=true");
  EXPECT_EQ(build_tags_url("https://fi1.api.radio-browser.info/"),
            "https://fi1.api.radio-browser.info/json/tags?hidebroken=true");
}

PRADIO_TEST(directory, local_catalog_filter_and_pagination) {
  auto make_station = [](std::string id, std::string name, std::string country,
                         std::string country_code, std::string language,
                         std::vector<std::string> tags, std::int32_t votes) {
    Station st;
    st.id = std::move(id);
    st.name = std::move(name);
    st.stream_url = "https://stream.example/" + st.id;
    st.country = std::move(country);
    st.country_code = std::move(country_code);
    st.language = std::move(language);
    st.tags = std::move(tags);
    st.votes = votes;
    return st;
  };

  const std::vector<Station> catalog = {
      make_station("s1", "Ambient Chill Berlin", "Germany", "DE", "english,german",
                   {"ambient", "chill"}, 300),
      make_station("s2", "Midnight Jazz Lounge", "United States", "US", "english",
                   {"jazz", "chill"}, 900),
      make_station("s3", "Classic Baroque", "Germany", "DE", "german",
                   {"classical", "baroque"}, 500),
      make_station("s4", "Deep Space Ambient", "France", "FR", "french,english",
                   {"ambient", "space"}, 120),
      make_station("s5", "Tokyo Synthwave", "Japan", "JP", "japanese",
                   {"synthwave", "electronic"}, 700),
      make_station("s6", "Acoustic Sunrise", "United States", "US", "english",
                   {"acoustic", "jazz"}, 200),
  };

  auto ids = [](const std::vector<Station>& stations) {
    std::vector<std::string> out;
    out.reserve(stations.size());
    for (const auto& st : stations) {
      out.push_back(st.id);
    }
    return out;
  };

  // Empty filter returns all stations sorted by votes descending.
  SearchFilter empty;
  const auto all = filter_catalog_local(catalog, empty);
  EXPECT_EQ(ids(all), (std::vector<std::string>{"s2", "s5", "s3", "s1", "s6", "s4"}));

  // Case-insensitive multi-token query matches both name and tag tokens.
  SearchFilter query_filter;
  query_filter.query = "AMBIENT\tchill";
  const auto query_hits = filter_catalog_local(catalog, query_filter);
  EXPECT_EQ(ids(query_hits), (std::vector<std::string>{"s1"}));

  // Country filter (exact, case-insensitive name).
  SearchFilter country_filter;
  country_filter.country = "germany";
  EXPECT_EQ(ids(filter_catalog_local(catalog, country_filter)),
            (std::vector<std::string>{"s3", "s1"}));

  // Country code filter (exact, case-insensitive ISO code).
  SearchFilter code_filter;
  code_filter.country_code = "us";
  EXPECT_EQ(ids(filter_catalog_local(catalog, code_filter)),
            (std::vector<std::string>{"s2", "s6"}));

  // Language filter matches exact tokens within comma-separated language lists.
  SearchFilter lang_filter;
  lang_filter.language = "GERMAN";
  EXPECT_EQ(ids(filter_catalog_local(catalog, lang_filter)),
            (std::vector<std::string>{"s3", "s1"}));
  SearchFilter lang_miss;
  lang_miss.language = "eng";
  EXPECT_TRUE(filter_catalog_local(catalog, lang_miss).empty());

  // Tag filter is exact and case-insensitive (not a substring match).
  SearchFilter tag_filter;
  tag_filter.tag = "CHILL";
  EXPECT_EQ(ids(filter_catalog_local(catalog, tag_filter)),
            (std::vector<std::string>{"s2", "s1"}));
  SearchFilter tag_miss;
  tag_miss.tag = "jaz";
  EXPECT_TRUE(filter_catalog_local(catalog, tag_miss).empty());

  // Combined facet filtering.
  SearchFilter combined;
  combined.country_code = "US";
  combined.language = "english";
  combined.tag = "JAZZ";
  EXPECT_EQ(ids(filter_catalog_local(catalog, combined)),
            (std::vector<std::string>{"s2", "s6"}));

  // Name sorting ascending (reverse=false) and descending (reverse=true).
  SearchFilter by_name;
  by_name.order = "name";
  by_name.reverse = false;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_name)),
            (std::vector<std::string>{"s6", "s1", "s3", "s4", "s2", "s5"}));
  by_name.reverse = true;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_name)),
            (std::vector<std::string>{"s5", "s2", "s4", "s3", "s1", "s6"}));

  // Offset / limit pagination over votes-descending results.
  SearchFilter page;
  page.order = "votes";
  page.reverse = true;
  page.offset = 2;
  page.limit = 2;
  EXPECT_EQ(ids(filter_catalog_local(catalog, page)),
            (std::vector<std::string>{"s3", "s1"}));
  page.offset = 4;
  page.limit = 2;
  EXPECT_EQ(ids(filter_catalog_local(catalog, page)),
            (std::vector<std::string>{"s6", "s4"}));
  page.offset = 100;
  EXPECT_TRUE(filter_catalog_local(catalog, page).empty());
}

PRADIO_TEST(directory, filter_catalog_codec_bitrate_https_sort_and_multitag) {
  auto make_station = [](std::string id, std::string name, std::string country,
                         std::string country_code, std::string language,
                         std::vector<std::string> tags, std::string codec,
                         std::int32_t bitrate, std::int32_t votes,
                         std::int32_t click_count, std::string stream_url) {
    Station st;
    st.id = std::move(id);
    st.name = std::move(name);
    st.stream_url = std::move(stream_url);
    st.country = std::move(country);
    st.country_code = std::move(country_code);
    st.language = std::move(language);
    st.tags = std::move(tags);
    st.codec = std::move(codec);
    st.bitrate = bitrate;
    st.votes = votes;
    st.click_count = click_count;
    return st;
  };

  const std::vector<Station> catalog = {
      make_station("c1", "Alpha Jazz", "Germany", "DE", "german",
                   {"jazz", "chill"}, "MP3", 128, 100, 500,
                   "https://stream.example/c1"),
      make_station("c2", "Beta Pulse", "France", "FR", "french",
                   {"jazz", "electronic"}, "AAC", 256, 200, 900,
                   "http://stream.example/c2"),
      make_station("c3", "Gamma Quiet", "United States", "US", "english",
                   {"ambient", "chill"}, "OGG", 64, 300, 100,
                   "https://stream.example/c3"),
      make_station("c4", "Delta Lounge", "Japan", "JP", "japanese",
                   {"jazz", "chill"}, "AAC+", 192, 150, 700,
                   "https://stream.example/c4"),
      make_station("c5", "Epsilon Wave", "Germany", "DE", "german,english",
                   {"chill"}, "mp3", 96, 120, 650,
                   "https://stream.example/c5"),
  };

  auto ids = [](const std::vector<Station>& stations) {
    std::vector<std::string> out;
    out.reserve(stations.size());
    for (const auto& st : stations) {
      out.push_back(st.id);
    }
    return out;
  };

  // Codec is an exact case-insensitive match ("AAC" does not match "AAC+").
  SearchFilter codec_mp3;
  codec_mp3.codec = "mp3";
  EXPECT_EQ(ids(filter_catalog_local(catalog, codec_mp3)),
            (std::vector<std::string>{"c5", "c1"}));
  SearchFilter codec_aac;
  codec_aac.codec = "AAC";
  EXPECT_EQ(ids(filter_catalog_local(catalog, codec_aac)),
            (std::vector<std::string>{"c2"}));
  SearchFilter codec_aac_plus;
  codec_aac_plus.codec = "aac+";
  EXPECT_EQ(ids(filter_catalog_local(catalog, codec_aac_plus)),
            (std::vector<std::string>{"c4"}));

  // Minimum bitrate excludes stations below the threshold.
  SearchFilter bitrate_128;
  bitrate_128.bitrate_min = 128;
  EXPECT_EQ(ids(filter_catalog_local(catalog, bitrate_128)),
            (std::vector<std::string>{"c2", "c4", "c1"}));
  SearchFilter bitrate_200;
  bitrate_200.bitrate_min = 200;
  EXPECT_EQ(ids(filter_catalog_local(catalog, bitrate_200)),
            (std::vector<std::string>{"c2"}));

  // HTTPS-only excludes plain http:// stream URLs.
  SearchFilter https_only;
  https_only.https_only = true;
  EXPECT_EQ(ids(filter_catalog_local(catalog, https_only)),
            (std::vector<std::string>{"c3", "c4", "c5", "c1"}));

  // Comma-separated tags use AND matching across all requested tags.
  SearchFilter multi_tag;
  multi_tag.tag = "JAZZ , chill";
  EXPECT_EQ(ids(filter_catalog_local(catalog, multi_tag)),
            (std::vector<std::string>{"c4", "c1"}));
  SearchFilter no_shared_tags;
  no_shared_tags.tag = "jazz,ambient";
  EXPECT_TRUE(filter_catalog_local(catalog, no_shared_tags).empty());

  // Bitrate sorting descending and ascending.
  SearchFilter by_bitrate;
  by_bitrate.order = "bitrate";
  by_bitrate.reverse = true;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_bitrate)),
            (std::vector<std::string>{"c2", "c4", "c1", "c5", "c3"}));
  by_bitrate.reverse = false;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_bitrate)),
            (std::vector<std::string>{"c3", "c5", "c1", "c4", "c2"}));

  // Click count sorting descending and ascending.
  SearchFilter by_clicks;
  by_clicks.order = "clickcount";
  by_clicks.reverse = true;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_clicks)),
            (std::vector<std::string>{"c2", "c4", "c5", "c1", "c3"}));
  by_clicks.reverse = false;
  EXPECT_EQ(ids(filter_catalog_local(catalog, by_clicks)),
            (std::vector<std::string>{"c3", "c1", "c5", "c4", "c2"}));

  // Free-text query also matches country, language, and codec when absent from name.
  SearchFilter query_country;
  query_country.query = "germany";
  EXPECT_EQ(ids(filter_catalog_local(catalog, query_country)),
            (std::vector<std::string>{"c5", "c1"}));
  SearchFilter query_language;
  query_language.query = "japanese";
  EXPECT_EQ(ids(filter_catalog_local(catalog, query_language)),
            (std::vector<std::string>{"c4"}));
  SearchFilter query_codec;
  query_codec.query = "ogg";
  EXPECT_EQ(ids(filter_catalog_local(catalog, query_codec)),
            (std::vector<std::string>{"c3"}));
  SearchFilter query_codec_mp3;
  query_codec_mp3.query = "mp3";
  EXPECT_EQ(ids(filter_catalog_local(catalog, query_codec_mp3)),
            (std::vector<std::string>{"c5", "c1"}));
}

PRADIO_TEST(directory, default_catalog_cache_path_ends_with_expected_filename) {
  const std::filesystem::path cache_path = default_catalog_cache_path();
  EXPECT_EQ(cache_path.filename().string(), "radio_browser_catalog.json");
  EXPECT_TRUE(cache_path.string().ends_with("radio_browser_catalog.json"));

  const std::filesystem::path missing =
      std::filesystem::temp_directory_path() / "pradio_missing_catalog_cache_test.json";
  std::error_code ec;
  std::filesystem::remove(missing, ec);
  EXPECT_TRUE(catalog_cache_is_stale(missing, 24));
}

int main() { return pradio::tests::run(); }
