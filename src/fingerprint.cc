// SPDX-License-Identifier: AGPL-3.0-only
// pradio.fingerprint -- Track title normalization, similarity matching,
// inverted landmark index, Hamming sub-fingerprint comparison, and binary
// vault persistence.
export module pradio.fingerprint;

import std;
import pradio.core;
import pradio.dsp;

export namespace pradio::fingerprint {

struct FingerprintBlock {
  std::uint32_t id = 0;
  std::string station_id;
  std::string track_title;
  std::int64_t created_epoch_ms = 0;
  bool manually_marked = false;
  std::vector<std::uint32_t> sub_fps;
  std::vector<dsp::LandmarkHash> landmarks;
};

struct MatchResult {
  double novelty_score = 1.0;
  double hamming_similarity_max = 0.0;
  double landmark_hit_ratio = 0.0;
  double metadata_repeat_score = 0.0;
  ContentType heuristic_type = ContentType::unknown;
  std::string matched_station_id;
  std::string matched_title;
};

namespace detail {

bool is_ascii_alnum(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9');
}

char lower_ascii_char(char c) {
  if (c >= 'A' && c <= 'Z') {
    return static_cast<char>(c - 'A' + 'a');
  }
  return c;
}

std::string lower_ascii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (char c : sv) {
    out.push_back(lower_ascii_char(c));
  }
  return out;
}

// Removes balanced () / [] / {} spans and strips from an unclosed opener to end.
std::string strip_bracketed_tags(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  std::size_t i = 0;
  const std::size_t n = input.size();
  while (i < n) {
    const char c = input[i];
    if (c == '(' || c == '[' || c == '{') {
      char close = ')';
      if (c == '[') {
        close = ']';
      } else if (c == '{') {
        close = '}';
      }
      int depth = 1;
      std::size_t j = i + 1;
      while (j < n && depth > 0) {
        if (input[j] == c) {
          ++depth;
        } else if (input[j] == close) {
          --depth;
        }
        ++j;
      }
      if (depth == 0) {
        i = j;
        out.push_back(' ');
      } else {
        // Unclosed tag: drop remainder.
        break;
      }
    } else if (c == ')' || c == ']' || c == '}') {
      ++i;
    } else {
      out.push_back(c);
      ++i;
    }
  }
  return out;
}

std::size_t levenshtein_distance(std::string_view a, std::string_view b) {
  const std::size_t n = a.size();
  const std::size_t m = b.size();
  if (n == 0) {
    return m;
  }
  if (m == 0) {
    return n;
  }
  std::vector<std::size_t> prev(m + 1);
  std::vector<std::size_t> cur(m + 1);
  for (std::size_t j = 0; j <= m; ++j) {
    prev[j] = j;
  }
  for (std::size_t i = 1; i <= n; ++i) {
    cur[0] = i;
    for (std::size_t j = 1; j <= m; ++j) {
      const std::size_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
    }
    std::swap(prev, cur);
  }
  return prev[m];
}

std::set<std::string> make_trigrams(std::string_view s) {
  std::set<std::string> grams;
  if (s.size() < 3) {
    return grams;
  }
  for (std::size_t i = 0; i + 3 <= s.size(); ++i) {
    grams.emplace(s.substr(i, 3));
  }
  return grams;
}

double trigram_jaccard(std::string_view a, std::string_view b) {
  if (a == b) {
    return 1.0;
  }
  if (a.size() < 3 || b.size() < 3) {
    return 0.0;
  }
  const auto ga = make_trigrams(a);
  const auto gb = make_trigrams(b);
  if (ga.empty() && gb.empty()) {
    return 1.0;
  }
  std::size_t intersection = 0;
  for (const auto& g : ga) {
    if (gb.contains(g)) {
      ++intersection;
    }
  }
  const std::size_t union_size = ga.size() + gb.size() - intersection;
  return (union_size == 0)
             ? 0.0
             : static_cast<double>(intersection) /
                   static_cast<double>(union_size);
}

double compute_hamming_similarity(const std::vector<std::uint32_t>& query,
                                  const std::vector<std::uint32_t>& db) {
  const std::size_t nq = query.size();
  const std::size_t nd = db.size();
  if (nq == 0 || nd == 0) {
    return 0.0;
  }

  const std::size_t min_overlap = std::min<std::size_t>(16, std::min(nq, nd));
  const std::ptrdiff_t max_shift =
      static_cast<std::ptrdiff_t>(nq) - 1;
  const std::ptrdiff_t min_shift =
      -static_cast<std::ptrdiff_t>(nd) + 1;

  double best = 0.0;
  for (std::ptrdiff_t shift = min_shift; shift <= max_shift; ++shift) {
    const std::ptrdiff_t q_start = std::max<std::ptrdiff_t>(0, shift);
    const std::ptrdiff_t q_end =
        std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(nq),
                                 static_cast<std::ptrdiff_t>(nd) + shift);
    if (q_end <= q_start) {
      continue;
    }
    const std::size_t overlap =
        static_cast<std::size_t>(q_end - q_start);
    if (overlap < min_overlap) {
      continue;
    }
    std::size_t same_bits = 0;
    for (std::ptrdiff_t qi = q_start; qi < q_end; ++qi) {
      const std::ptrdiff_t di = qi - shift;
      const std::uint32_t diff =
          query[static_cast<std::size_t>(qi)] ^
          db[static_cast<std::size_t>(di)];
      same_bits += static_cast<std::size_t>(32 - std::popcount(diff));
    }
    const double sim =
        static_cast<double>(same_bits) /
        (static_cast<double>(overlap) * 32.0);
    if (sim > best) {
      best = sim;
    }
  }
  return std::clamp(best, 0.0, 1.0);
}

bool contains_keyword_ci(std::string_view haystack_lower,
                         std::string_view needle_lower) {
  if (needle_lower.empty() || haystack_lower.size() < needle_lower.size()) {
    return false;
  }
  const bool use_substring = needle_lower.size() >= 4;
  std::size_t pos = 0;
  while ((pos = haystack_lower.find(needle_lower, pos)) !=
         std::string_view::npos) {
    if (use_substring) {
      return true;
    }
    const bool left_ok =
        (pos == 0) ||
        !is_ascii_alnum(static_cast<unsigned char>(haystack_lower[pos - 1]));
    const std::size_t end = pos + needle_lower.size();
    const bool right_ok =
        (end >= haystack_lower.size()) ||
        !is_ascii_alnum(static_cast<unsigned char>(haystack_lower[end]));
    if (left_ok && right_ok) {
      return true;
    }
    pos += 1;
  }
  return false;
}

template <class T>
void append_pod(std::vector<std::uint8_t>& out, const T& val) {
  static_assert(std::is_trivially_copyable_v<T>);
  const auto bytes = std::bit_cast<std::array<std::uint8_t, sizeof(T)>>(val);
  out.insert(out.end(), bytes.begin(), bytes.end());
}

void append_string(std::vector<std::uint8_t>& out, std::string_view s) {
  const std::uint32_t len = static_cast<std::uint32_t>(s.size());
  append_pod(out, len);
  const auto* ptr = reinterpret_cast<const std::uint8_t*>(s.data());
  out.insert(out.end(), ptr, ptr + s.size());
}

template <class T>
bool read_pod(std::span<const std::uint8_t> data,
              std::size_t& pos,
              T& out) {
  if (pos + sizeof(T) > data.size()) {
    return false;
  }
  std::array<std::uint8_t, sizeof(T)> raw{};
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    raw[i] = data[pos + i];
  }
  out = std::bit_cast<T>(raw);
  pos += sizeof(T);
  return true;
}

bool read_string(std::span<const std::uint8_t> data,
                 std::size_t& pos,
                 std::string& out) {
  std::uint32_t len = 0;
  if (!read_pod(data, pos, len)) {
    return false;
  }
  if (len > 1024 * 1024 || pos + len > data.size()) {
    return false;
  }
  out.assign(reinterpret_cast<const char*>(data.data() + pos), len);
  pos += len;
  return true;
}

}  // namespace detail

std::string normalize_track_title(std::string_view raw) {
  const std::string lowered = detail::lower_ascii(raw);
  const std::string stripped = detail::strip_bracketed_tags(lowered);

  std::string out;
  out.reserve(stripped.size());
  bool prev_space = true;
  for (unsigned char uc : stripped) {
    const char c = static_cast<char>(uc);
    if (detail::is_ascii_alnum(uc) || uc >= 0x80u) {
      out.push_back(c);
      prev_space = false;
    } else if (uc == '\'' && !prev_space) {
      // Preserve apostrophes inside words (e.g., don't vs dont) as word chars?
      // Collapse punctuation for cleaner comparison: keep space separation only.
      continue;
    } else {
      if (!prev_space) {
        out.push_back(' ');
        prev_space = true;
      }
    }
  }
  while (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
  return out;
}

double title_similarity(std::string_view a, std::string_view b) {
  const std::string na = normalize_track_title(a);
  const std::string nb = normalize_track_title(b);
  if (na.empty() && nb.empty()) {
    return 1.0;
  }
  if (na.empty() || nb.empty()) {
    return 0.0;
  }
  if (na == nb) {
    return 1.0;
  }
  const std::size_t max_len = std::max(na.size(), nb.size());
  const std::size_t dist = detail::levenshtein_distance(na, nb);
  const double lev_sim =
      1.0 - static_cast<double>(dist) / static_cast<double>(max_len);
  const double jac_sim = detail::trigram_jaccard(na, nb);
  return std::clamp(0.65 * lev_sim + 0.35 * jac_sim, 0.0, 1.0);
}

bool matches_ad_keywords(std::string_view title,
                         const std::vector<std::string>& keywords) {
  if (title.empty() || keywords.empty()) {
    return false;
  }
  const std::string lower = detail::lower_ascii(title);
  for (const std::string& kw : keywords) {
    std::string trimmed;
    trimmed.reserve(kw.size());
    for (char c : kw) {
      if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
        trimmed.push_back(detail::lower_ascii_char(c));
      }
    }
    if (trimmed.empty()) {
      continue;
    }
    if (detail::contains_keyword_ci(lower, trimmed)) {
      return true;
    }
  }
  return false;
}

class FingerprintVault {
 public:
  struct Posting {
    std::uint32_t block_id = 0;
    std::uint32_t frame_offset = 0;
  };

  struct TitleRecord {
    std::string station_id;
    std::string normalized_title;
    std::int64_t epoch_ms = 0;
  };

  FingerprintVault() = default;

  void set_max_blocks(std::size_t max_blocks) {
    std::lock_guard<std::mutex> lock(mu_);
    max_blocks_ = max_blocks == 0 ? 1 : max_blocks;
    evict_to_limit();
  }

  MatchResult evaluate(
      const dsp::AnalysisWindow& win,
      std::string_view track_title,
      const std::vector<std::string>& ad_keywords) const {
    std::lock_guard<std::mutex> lock(mu_);
    MatchResult result;
    result.novelty_score = 1.0;
    result.hamming_similarity_max = 0.0;
    result.landmark_hit_ratio = 0.0;
    result.metadata_repeat_score = 0.0;

    // 1. Landmark inverted-index lookup with time-delta histogram alignment.
    const std::size_t query_lm_count = win.landmarks.size();
    std::unordered_map<std::uint32_t, std::uint32_t> block_total_hits;
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::int64_t, std::uint32_t>>
        block_delta_hists;

    if (query_lm_count > 0 && !index_.empty()) {
      for (const auto& ql : win.landmarks) {
        const auto it = index_.find(ql.hash);
        if (it == index_.end()) {
          continue;
        }
        for (const Posting& p : it->second) {
          ++block_total_hits[p.block_id];
          const std::int64_t delta =
              static_cast<std::int64_t>(ql.frame_offset) -
              static_cast<std::int64_t>(p.frame_offset);
          ++block_delta_hists[p.block_id][delta];
        }
      }
    }

    // Compute peak alignment count per candidate block.
    struct CandidateScore {
      std::uint32_t block_id = 0;
      std::uint32_t aligned_hits = 0;
      std::uint32_t total_hits = 0;
    };
    std::vector<CandidateScore> landmark_candidates;
    landmark_candidates.reserve(block_delta_hists.size());
    for (const auto& [bid, hist] : block_delta_hists) {
      std::uint32_t best_bin = 0;
      for (const auto& [delta, count] : hist) {
        if (count > best_bin) {
          best_bin = count;
        }
      }
      const std::uint32_t total = block_total_hits[bid];
      if (best_bin > 0) {
        landmark_candidates.push_back(CandidateScore{bid, best_bin, total});
      }
    }

    std::sort(landmark_candidates.begin(), landmark_candidates.end(),
              [](const CandidateScore& a, const CandidateScore& b) {
                if (a.aligned_hits != b.aligned_hits) {
                  return a.aligned_hits > b.aligned_hits;
                }
                if (a.total_hits != b.total_hits) {
                  return a.total_hits > b.total_hits;
                }
                return a.block_id < b.block_id;
              });

    constexpr std::size_t kMaxLandmarkCandidates = 32;
    if (landmark_candidates.size() > kMaxLandmarkCandidates) {
      landmark_candidates.resize(kMaxLandmarkCandidates);
    }

    // Map block id -> index in blocks_.
    auto find_block_index = [&](std::uint32_t bid) -> std::optional<std::size_t> {
      for (std::size_t i = 0; i < blocks_.size(); ++i) {
        if (blocks_[i].id == bid) {
          return i;
        }
      }
      return std::nullopt;
    };

    // Build tested set of block indices.
    std::unordered_set<std::size_t> tested;
    std::vector<std::size_t> to_test;

    for (const auto& cand : landmark_candidates) {
      if (auto idx = find_block_index(cand.block_id)) {
        if (tested.insert(*idx).second) {
          to_test.push_back(*idx);
        }
      }
      // Landmark hit ratio for this candidate.
      const std::size_t min_hits =
          (query_lm_count < 2) ? 1 : 2;
      if (cand.aligned_hits >= min_hits || query_lm_count < 2) {
        const double ratio = std::clamp(
            static_cast<double>(cand.aligned_hits) /
                static_cast<double>(std::max<std::size_t>(1, query_lm_count)),
            0.0, 1.0);
        if (ratio > result.landmark_hit_ratio) {
          result.landmark_hit_ratio = ratio;
        }
      }
    }

    // Also include matched blocks from delta hist if ratio computed directly.
    for (const auto& [bid, hist] : block_delta_hists) {
      std::uint32_t best_bin = 0;
      for (const auto& [delta, count] : hist) {
        if (count > best_bin) {
          best_bin = count;
        }
      }
      const std::size_t min_hits = (query_lm_count < 2) ? 1 : 2;
      if (best_bin >= min_hits || query_lm_count < 2) {
        const double ratio = std::clamp(
            static_cast<double>(best_bin) /
                static_cast<double>(std::max<std::size_t>(1, query_lm_count)),
            0.0, 1.0);
        if (ratio > result.landmark_hit_ratio) {
          result.landmark_hit_ratio = ratio;
        }
      }
      (void)bid;
    }

    // Fast sampled scan of recent blocks so pure sub-FP matches are also caught.
    constexpr std::size_t kRecentScanBlocks = 96;
    if (!blocks_.empty()) {
      const std::size_t n_blocks = blocks_.size();
      const std::size_t scan_count = std::min(n_blocks, kRecentScanBlocks);
      for (std::size_t k = 0; k < scan_count; ++k) {
        const std::size_t idx = n_blocks - 1 - k;
        if (tested.insert(idx).second) {
          to_test.push_back(idx);
        }
      }
    }

    // Evaluate Hamming similarity across candidate blocks and recent scan.
    double best_combined = -1.0;
    double best_hsim = 0.0;
    double best_lm_ratio = 0.0;
    std::size_t best_block_idx = blocks_.size();
    for (std::size_t idx : to_test) {
      const FingerprintBlock& blk = blocks_[idx];
      const double hsim =
          detail::compute_hamming_similarity(win.sub_fps, blk.sub_fps);
      if (hsim > result.hamming_similarity_max) {
        result.hamming_similarity_max = hsim;
      }
      double lm_ratio = 0.0;
      if (auto it = block_delta_hists.find(blk.id);
          it != block_delta_hists.end()) {
        std::uint32_t best_bin = 0;
        for (const auto& [delta, count] : it->second) {
          if (count > best_bin) {
            best_bin = count;
          }
        }
        lm_ratio = std::clamp(
            static_cast<double>(best_bin) /
                static_cast<double>(std::max<std::size_t>(1, query_lm_count)),
            0.0, 1.0);
      }
      const double combined = 0.65 * hsim + 0.35 * lm_ratio;
      if (combined > best_combined) {
        best_combined = combined;
        best_hsim = hsim;
        best_lm_ratio = lm_ratio;
        best_block_idx = idx;
      }
    }

    // 2. Metadata repeat score from recent normalized title history.
    const std::string norm_query = normalize_track_title(track_title);
    if (!norm_query.empty()) {
      for (const TitleRecord& rec : recent_titles_) {
        if (rec.normalized_title.empty()) {
          continue;
        }
        const double sim = title_similarity(norm_query, rec.normalized_title);
        if (sim >= 0.85 && sim > result.metadata_repeat_score) {
          result.metadata_repeat_score = sim;
          if (result.matched_station_id.empty()) {
            result.matched_station_id = rec.station_id;
            result.matched_title = track_title.empty()
                                       ? rec.normalized_title
                                       : std::string(track_title);
          }
        }
      }
      for (const FingerprintBlock& blk : blocks_) {
        if (blk.track_title.empty()) {
          continue;
        }
        const double sim = title_similarity(norm_query, blk.track_title);
        if (sim >= 0.85 && sim > result.metadata_repeat_score) {
          result.metadata_repeat_score = sim;
        }
        if (sim >= 0.85 && result.matched_station_id.empty()) {
          result.matched_station_id = blk.station_id;
          result.matched_title = blk.track_title;
        }
      }
    }

    // Populate matched station/title from best acoustic block if still empty
    // and the acoustic evidence is strong enough (avoids false matches from
    // random baseline similarity).
    if (best_block_idx < blocks_.size() &&
        (best_hsim >= 0.62 || best_lm_ratio >= 0.10) &&
        result.matched_station_id.empty()) {
      result.matched_station_id = blocks_[best_block_idx].station_id;
      result.matched_title = blocks_[best_block_idx].track_title;
    }

    // 3. Combine into novelty_score in [0, 1].
    const double h = result.hamming_similarity_max;
    const double l = result.landmark_hit_ratio;
    const double m = result.metadata_repeat_score;

    // Random 32-bit sub-FP baseline is 0.5; subtract baseline so unrelated
    // audio scores ~0 repeat and maps cleanly to novelty ~1.0.
    const double h_excess = std::clamp((h - 0.55) / 0.45, 0.0, 1.0);
    const double audio_repeat =
        std::clamp(std::max(0.75 * h_excess + 0.55 * l, 0.9 * l), 0.0, 1.0);
    const double repeat_score = std::clamp(std::max(audio_repeat, m), 0.0, 1.0);
    result.novelty_score = std::clamp(1.0 - repeat_score, 0.0, 1.0);

    // 4. Heuristic content type classification.
    const AcousticFeatures& af = win.features;
    if (af.silence_ratio > 0.95 && af.rms_db < -52.0) {
      result.heuristic_type = ContentType::silence;
    } else if (matches_ad_keywords(track_title, ad_keywords)) {
      result.heuristic_type = ContentType::ad;
    } else if (af.loop_periodicity > 0.72) {
      result.heuristic_type = ContentType::jingle;
    } else if (result.novelty_score < 0.45) {
      result.heuristic_type = ContentType::repeat;
    } else if (af.spectral_flatness > 0.35 && af.silence_ratio > 0.12) {
      result.heuristic_type = ContentType::talk;
    } else {
      result.heuristic_type = ContentType::music;
    }

    // Touch matched block in LRU order.
    if (best_block_idx < blocks_.size() && best_combined > 0.1) {
      touch_lru(blocks_[best_block_idx].id);
    }

    return result;
  }

  std::uint32_t record(const dsp::AnalysisWindow& win,
                       std::string_view station_id,
                       std::string_view track_title,
                       bool manually_marked = false) {
    std::lock_guard<std::mutex> lock(mu_);
    FingerprintBlock blk;
    blk.id = next_block_id_++;
    blk.station_id = std::string(station_id);
    blk.track_title = std::string(track_title);
    blk.created_epoch_ms = now_epoch_ms();
    blk.manually_marked = manually_marked;
    blk.sub_fps = win.sub_fps;
    blk.landmarks = win.landmarks;

    const std::uint32_t id = blk.id;
    for (const auto& lm : blk.landmarks) {
      index_[lm.hash].push_back(Posting{id, lm.frame_offset});
    }
    blocks_.push_back(std::move(blk));
    lru_ids_.push_back(id);

    if (!track_title.empty()) {
      record_title_locked(station_id, track_title);
    }

    evict_to_limit();
    return id;
  }

  void record_title(std::string_view station_id, std::string_view track_title) {
    std::lock_guard<std::mutex> lock(mu_);
    record_title_locked(station_id, track_title);
  }

  std::size_t block_count() const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return blocks_.size();
  }

  std::size_t landmark_count() const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return index_.size();
  }

  void clear() {
    std::lock_guard<std::mutex> lock(mu_);
    blocks_.clear();
    index_.clear();
    recent_titles_.clear();
    lru_ids_.clear();
    next_block_id_ = 1;
  }

  std::expected<void, std::string> save_binary(
      const std::filesystem::path& path) const {
    std::vector<std::uint8_t> buf;
    {
      std::lock_guard<std::mutex> lock(mu_);
      buf.reserve(64 + blocks_.size() * 256);

      // Header: magic "PRFP" + version 1.
      constexpr char kMagic[4] = {'P', 'R', 'F', 'P'};
      buf.insert(buf.end(), kMagic, kMagic + 4);
      detail::append_pod<std::uint32_t>(buf, 1u);
      detail::append_pod<std::uint32_t>(buf, next_block_id_);
      detail::append_pod<std::uint32_t>(
          buf, static_cast<std::uint32_t>(blocks_.size()));

      for (const FingerprintBlock& blk : blocks_) {
        detail::append_pod(buf, blk.id);
        detail::append_string(buf, blk.station_id);
        detail::append_string(buf, blk.track_title);
        detail::append_pod(buf, blk.created_epoch_ms);
        const std::uint8_t marked = blk.manually_marked ? 1u : 0u;
        detail::append_pod(buf, marked);
        detail::append_pod(buf,
                           static_cast<std::uint32_t>(blk.sub_fps.size()));
        for (std::uint32_t v : blk.sub_fps) {
          detail::append_pod(buf, v);
        }
        detail::append_pod(
            buf, static_cast<std::uint32_t>(blk.landmarks.size()));
        for (const auto& lm : blk.landmarks) {
          detail::append_pod(buf, lm.hash);
          detail::append_pod(buf, lm.frame_offset);
        }
      }

      // Title history section.
      detail::append_pod(buf,
                         static_cast<std::uint32_t>(recent_titles_.size()));
      for (const TitleRecord& rec : recent_titles_) {
        detail::append_string(buf, rec.station_id);
        detail::append_string(buf, rec.normalized_title);
        detail::append_pod(buf, rec.epoch_ms);
      }
    }

    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
      std::filesystem::create_directories(parent, ec);
      if (ec) {
        return std::unexpected(
            "failed to create directory for fingerprint vault: " +
            ec.message());
      }
    }

    const std::filesystem::path tmp_path =
        path.string() + ".tmp." +
        std::to_string(static_cast<unsigned long long>(now_epoch_ms()));
    {
      std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
      if (!out.is_open()) {
        return std::unexpected("failed to open temp file for fingerprint vault");
      }
      out.write(reinterpret_cast<const char*>(buf.data()),
                static_cast<std::streamsize>(buf.size()));
      out.flush();
      if (!out.good()) {
        out.close();
        std::filesystem::remove(tmp_path, ec);
        return std::unexpected("failed to write fingerprint vault");
      }
    }

    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
      // Retry after removing existing target (for platforms where rename
      // does not overwrite).
      std::error_code rm_ec;
      std::filesystem::remove(path, rm_ec);
      ec.clear();
      std::filesystem::rename(tmp_path, path, ec);
      if (ec) {
        std::filesystem::remove(tmp_path, rm_ec);
        return std::unexpected("failed to commit fingerprint vault: " +
                               ec.message());
      }
    }
    return {};
  }

  std::expected<void, std::string> load_binary(
      const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
      return std::unexpected("failed to open fingerprint vault file");
    }
    const std::streamsize file_size = in.tellg();
    if (file_size < 16) {
      return std::unexpected("fingerprint vault file is truncated");
    }
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(file_size));
    if (!in.read(reinterpret_cast<char*>(buf.data()), file_size)) {
      return std::unexpected("failed to read fingerprint vault file");
    }

    const std::span<const std::uint8_t> data(buf);
    if (buf[0] != 'P' || buf[1] != 'R' || buf[2] != 'F' || buf[3] != 'P') {
      return std::unexpected("invalid fingerprint vault magic");
    }
    std::size_t pos = 4;
    std::uint32_t version = 0;
    if (!detail::read_pod(data, pos, version) || version != 1u) {
      return std::unexpected("unsupported fingerprint vault version");
    }

    std::uint32_t saved_next_id = 1;
    std::uint32_t block_count = 0;
    if (!detail::read_pod(data, pos, saved_next_id) ||
        !detail::read_pod(data, pos, block_count)) {
      return std::unexpected("truncated fingerprint vault header");
    }
    if (block_count > 1000000u) {
      return std::unexpected("corrupt fingerprint vault block count");
    }

    std::vector<FingerprintBlock> new_blocks;
    new_blocks.reserve(block_count);
    std::unordered_map<std::uint32_t, std::vector<Posting>> new_index;
    std::deque<std::uint32_t> new_lru;
    std::uint32_t max_id = 0;

    for (std::uint32_t i = 0; i < block_count; ++i) {
      FingerprintBlock blk;
      std::uint8_t marked = 0;
      std::uint32_t n_subs = 0;
      std::uint32_t n_lms = 0;

      if (!detail::read_pod(data, pos, blk.id) ||
          !detail::read_string(data, pos, blk.station_id) ||
          !detail::read_string(data, pos, blk.track_title) ||
          !detail::read_pod(data, pos, blk.created_epoch_ms) ||
          !detail::read_pod(data, pos, marked) ||
          !detail::read_pod(data, pos, n_subs)) {
        return std::unexpected("truncated fingerprint vault block");
      }
      if (n_subs > 100000u) {
        return std::unexpected("corrupt sub-fingerprint count in vault");
      }
      blk.manually_marked = (marked != 0);
      blk.sub_fps.resize(n_subs);
      if (!blk.sub_fps.empty()) {
        const std::size_t bytes = static_cast<std::size_t>(n_subs) * 4;
        if (pos + bytes > data.size()) {
          return std::unexpected("truncated sub-fingerprint data");
        }
        for (std::size_t j = 0; j < n_subs; ++j) {
          std::uint32_t v = 0;
          if (!detail::read_pod(data, pos, v)) {
            return std::unexpected("truncated sub-fingerprint value");
          }
          blk.sub_fps[j] = v;
        }
      }
      if (!detail::read_pod(data, pos, n_lms) || n_lms > 100000u) {
        return std::unexpected("corrupt landmark count in vault");
      }
      blk.landmarks.reserve(n_lms);
      for (std::uint32_t k = 0; k < n_lms; ++k) {
        dsp::LandmarkHash lm;
        if (!detail::read_pod(data, pos, lm.hash) ||
            !detail::read_pod(data, pos, lm.frame_offset)) {
          return std::unexpected("truncated landmark data in vault");
        }
        new_index[lm.hash].push_back(Posting{blk.id, lm.frame_offset});
        blk.landmarks.push_back(lm);
      }
      if (blk.id > max_id) {
        max_id = blk.id;
      }
      new_lru.push_back(blk.id);
      new_blocks.push_back(std::move(blk));
    }

    std::deque<TitleRecord> new_titles;
    if (pos + 4 <= data.size()) {
      std::uint32_t title_count = 0;
      if (detail::read_pod(data, pos, title_count) &&
          title_count <= kMaxTitleHistory * 4) {
        for (std::uint32_t i = 0; i < title_count; ++i) {
          TitleRecord rec;
          if (!detail::read_string(data, pos, rec.station_id) ||
              !detail::read_string(data, pos, rec.normalized_title) ||
              !detail::read_pod(data, pos, rec.epoch_ms)) {
            return std::unexpected("truncated title history in vault");
          }
          new_titles.push_back(std::move(rec));
        }
      }
    }

    {
      std::lock_guard<std::mutex> lock(mu_);
      blocks_ = std::move(new_blocks);
      index_ = std::move(new_index);
      lru_ids_ = std::move(new_lru);
      recent_titles_ = std::move(new_titles);
      next_block_id_ = std::max(saved_next_id, max_id + 1);
      evict_to_limit();
    }
    return {};
  }

 private:
  static constexpr std::size_t kMaxTitleHistory = 128;

  void record_title_locked(std::string_view station_id, std::string_view track_title) {
    const std::string norm = normalize_track_title(track_title);
    if (norm.empty()) {
      return;
    }
    if (!recent_titles_.empty() &&
        recent_titles_.back().normalized_title == norm &&
        recent_titles_.back().station_id == station_id) {
      recent_titles_.back().epoch_ms = now_epoch_ms();
      return;
    }
    recent_titles_.push_back(TitleRecord{
        .station_id = std::string(station_id),
        .normalized_title = norm,
        .epoch_ms = now_epoch_ms(),
    });
    while (recent_titles_.size() > kMaxTitleHistory) {
      recent_titles_.pop_front();
    }
  }

  void touch_lru(std::uint32_t block_id) const {
    const auto it = std::find(lru_ids_.begin(), lru_ids_.end(), block_id);
    if (it != lru_ids_.end()) {
      lru_ids_.erase(it);
      lru_ids_.push_back(block_id);
    }
  }

  void evict_to_limit() {
    while (blocks_.size() > max_blocks_ && !lru_ids_.empty()) {
      const std::uint32_t victim_id = lru_ids_.front();
      lru_ids_.pop_front();

      const auto it = std::find_if(
          blocks_.begin(), blocks_.end(),
          [victim_id](const FingerprintBlock& b) { return b.id == victim_id; });
      if (it == blocks_.end()) {
        continue;
      }
      // Remove postings from inverted index.
      for (const auto& lm : it->landmarks) {
        const auto idx_it = index_.find(lm.hash);
        if (idx_it == index_.end()) {
          continue;
        }
        auto& postings = idx_it->second;
        std::erase_if(postings, [victim_id](const Posting& p) {
          return p.block_id == victim_id;
        });
        if (postings.empty()) {
          index_.erase(idx_it);
        }
      }
      blocks_.erase(it);
    }
  }

  mutable std::mutex mu_;
  std::vector<FingerprintBlock> blocks_;
  std::unordered_map<std::uint32_t, std::vector<Posting>> index_;
  std::deque<TitleRecord> recent_titles_;
  mutable std::deque<std::uint32_t> lru_ids_;
  std::size_t max_blocks_ = 8000;
  std::uint32_t next_block_id_ = 1;
};

}  // namespace pradio::fingerprint
