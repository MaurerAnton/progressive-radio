// SPDX-License-Identifier: AGPL-3.0-only
import std;
import pradio.core;
import pradio.net;
import pradio.directory;

#include "tests.h"

using namespace pradio;

PRADIO_TEST(net_http, build_http_request_includes_host_and_handles_ports) {
  // Normal HTTPS request with standard port 443 must include unqualified Host.
  pradio::net::HttpRequest req;
  req.method = "GET";
  req.url = "https://icecast.radiofrance.fr/fip-midfi.mp3";

  const auto url = pradio::net::parse_url(req.url);
  EXPECT_TRUE(url.valid);
  EXPECT_EQ(url.host, "icecast.radiofrance.fr");
  EXPECT_EQ(url.port, 443);

  const std::string wire = pradio::net::format_http_request_for_test(req, url, false);
  EXPECT_NE(wire.find("GET /fip-midfi.mp3 HTTP/1.1\r\n"), std::string::npos);
  EXPECT_NE(wire.find("Host: icecast.radiofrance.fr\r\n"), std::string::npos);
  EXPECT_EQ(wire.find("Host: icecast.radiofrance.fr:443"), std::string::npos);

  // Non-default custom port must include :port in the Host header.
  pradio::net::HttpRequest custom_port_req;
  custom_port_req.method = "GET";
  custom_port_req.url = "http://stream.example.org:8040/live.mp3";
  const auto custom_url = pradio::net::parse_url(custom_port_req.url);
  EXPECT_TRUE(custom_url.valid);
  EXPECT_EQ(custom_url.port, 8040);

  const std::string wire_custom =
      pradio::net::format_http_request_for_test(custom_port_req, custom_url, false);
  EXPECT_NE(wire_custom.find("Host: stream.example.org:8040\r\n"), std::string::npos);

  // Explicit Host header supplied by caller is preserved on non-redirect requests.
  pradio::net::HttpRequest explicit_host_req;
  explicit_host_req.method = "GET";
  explicit_host_req.url = "https://stream.example.org/radio";
  explicit_host_req.headers.emplace_back("Host", "mirror.example.org");
  const auto explicit_url = pradio::net::parse_url(explicit_host_req.url);
  const std::string wire_explicit =
      pradio::net::format_http_request_for_test(explicit_host_req, explicit_url, false);
  EXPECT_NE(wire_explicit.find("Host: mirror.example.org\r\n"), std::string::npos);
  EXPECT_EQ(wire_explicit.find("Host: stream.example.org\r\n"), std::string::npos);
}

PRADIO_TEST(net_http, build_http_request_redirect_regenerates_host) {
  pradio::net::HttpRequest req;
  req.method = "GET";
  req.url = "https://old.example.org/stream.mp3";
  req.headers.emplace_back("Host", "old.example.org");
  req.headers.emplace_back("Content-Length", "123");
  req.headers.emplace_back("Authorization", "Bearer secret-token");
  req.headers.emplace_back("Cookie", "session=abc");
  req.headers.emplace_back("x-api-key", "key-999");
  req.headers.emplace_back("User-Agent", "ProgressiveRadio/0.7.0");

  const auto redirect_url = pradio::net::parse_url("https://icecast.radiofrance.fr/fip-midfi.mp3");
  EXPECT_TRUE(redirect_url.valid);

  const std::string wire =
      pradio::net::format_http_request_for_test(req, redirect_url, true, true);
  EXPECT_NE(wire.find("GET /fip-midfi.mp3 HTTP/1.1\r\n"), std::string::npos);
  EXPECT_NE(wire.find("Host: icecast.radiofrance.fr\r\n"), std::string::npos);
  EXPECT_EQ(wire.find("Host: old.example.org"), std::string::npos);
  EXPECT_EQ(wire.find("Content-Length: 123"), std::string::npos);
  EXPECT_EQ(wire.find("Authorization:"), std::string::npos);
  EXPECT_EQ(wire.find("Cookie:"), std::string::npos);
  EXPECT_EQ(wire.find("x-api-key:"), std::string::npos);
  EXPECT_NE(wire.find("User-Agent: ProgressiveRadio/"), std::string::npos);

  // Same-origin redirect keeps Authorization while still regenerating Host.
  const std::string same_origin =
      pradio::net::format_http_request_for_test(req, redirect_url, true, false);
  EXPECT_NE(same_origin.find("Authorization: Bearer secret-token\r\n"), std::string::npos);
}

PRADIO_TEST(net_http, directory_fallback_mirrors_are_live) {
  const auto mirrors = pradio::directory::fallback_mirrors();
  EXPECT_GE(mirrors.size(), 2u);

  bool has_all = false;
  bool has_de1 = false;
  for (const std::string& mirror : mirrors) {
    EXPECT_TRUE(mirror.starts_with("https://"));
    EXPECT_EQ(mirror.find("nl1.api.radio-browser.info"), std::string::npos);
    EXPECT_EQ(mirror.find("at1.api.radio-browser.info"), std::string::npos);
    if (mirror.find("all.api.radio-browser.info") != std::string::npos) {
      has_all = true;
    }
    if (mirror.find("de1.api.radio-browser.info") != std::string::npos) {
      has_de1 = true;
    }
  }
  EXPECT_TRUE(has_all);
  EXPECT_TRUE(has_de1);
}

int main() { return pradio::tests::run(); }
