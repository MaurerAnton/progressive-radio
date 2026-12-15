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

int main() { return pradio::tests::run(); }
