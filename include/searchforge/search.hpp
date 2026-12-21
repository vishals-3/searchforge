#pragma once
// searchforge: inverted-index search core (Lucene/Tantivy layer).
// Segments + tombstones + merge, BM25, phrase queries via positions,
// delta+varint posting compression. Header-only C++17, no dependencies.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace searchforge {

inline std::vector<std::string> tokenize(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  for (char ch : text) {
    unsigned char c = static_cast<unsigned char>(ch);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) cur += ch;
    else if (c >= 'A' && c <= 'Z') cur += static_cast<char>(c - 'A' + 'a');
    else if (!cur.empty()) { out.push_back(cur); cur.clear(); }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

// ---- delta + varint codec for posting doc-id lists ----
inline void put_varint(std::vector<uint8_t>& buf, uint64_t v) {
  while (v >= 0x80) { buf.push_back(static_cast<uint8_t>(v | 0x80)); v >>= 7; }
  buf.push_back(static_cast<uint8_t>(v));
}
inline std::vector<uint8_t> encode_deltas(const std::vector<uint32_t>& ids) {
  std::vector<uint8_t> buf;
  uint32_t prev = 0;
  for (uint32_t id : ids) { put_varint(buf, id - prev); prev = id; }
  return buf;
}
inline std::vector<uint32_t> decode_deltas(const std::vector<uint8_t>& buf) {
  std::vector<uint32_t> out;
  uint64_t cur = 0; int shift = 0; uint32_t prev = 0;
  for (uint8_t b : buf) {
    cur |= uint64_t(b & 0x7f) << shift;
    if (b & 0x80) { shift += 7; continue; }
    prev += static_cast<uint32_t>(cur);
    out.push_back(prev);
    cur = 0; shift = 0;
  }
  return out;
}

struct Posting {
  uint32_t doc;
  std::vector<uint32_t> positions;  // tf = positions.size()
};
struct Hit { uint32_t doc; double score; };

struct Segment {
  std::unordered_map<std::string, std::vector<Posting>> postings;
  std::unordered_map<uint32_t, uint32_t> doc_len;
  std::unordered_set<uint32_t> deleted;
  size_t live_docs() const { return doc_len.size() - deleted.size(); }
};

class Index {
 public:
  explicit Index(size_t segment_docs = 1024) : segment_docs_(segment_docs) {
    segments_.emplace_back();
  }
  void add(uint32_t doc, const std::string& text) {
    if (live_.count(doc)) erase(doc);  // update = tombstone + re-add
    // A tombstone in the active segment would hide a re-added doc there.
    if (segments_.back().deleted.count(doc)) segments_.emplace_back();
    auto toks = tokenize(text);
    Segment& s = segments_.back();
    s.doc_len[doc] = static_cast<uint32_t>(toks.size());
    std::unordered_map<std::string, std::vector<uint32_t>> pos;
    for (uint32_t i = 0; i < toks.size(); ++i) pos[toks[i]].push_back(i);
    for (auto& [term, p] : pos) {
      auto& list = s.postings[term];
      // Doc ids usually arrive increasing: append, else insert in order.
      if (list.empty() || list.back().doc < doc) list.push_back({doc, std::move(p)});
      else {
        auto it = std::lower_bound(list.begin(), list.end(), doc,
            [](const Posting& a, uint32_t d) { return a.doc < d; });
        list.insert(it, {doc, std::move(p)});
      }
    }
    live_.insert(doc);
    total_len_ += toks.size();
    if (s.doc_len.size() >= segment_docs_) segments_.emplace_back();
  }
  bool erase(uint32_t doc) {
    if (!live_.erase(doc)) return false;
    for (auto& s : segments_) {
      auto it = s.doc_len.find(doc);
      if (it != s.doc_len.end() && !s.deleted.count(doc)) {
        s.deleted.insert(doc);
        total_len_ -= it->second;
        return true;
      }
    }
    return false;
  }
  // Merge all segments into one, dropping tombstones (Lucene-style).
  void merge() {
    Segment merged;
    for (auto& s : segments_) {
      for (auto& [doc, len] : s.doc_len)
        if (!s.deleted.count(doc)) merged.doc_len[doc] = len;
      for (auto& [term, list] : s.postings)
        for (auto& p : list)
          if (!s.deleted.count(p.doc)) merged.postings[term].push_back(p);
    }
    for (auto& [term, list] : merged.postings)
      std::sort(list.begin(), list.end(),
                [](const Posting& a, const Posting& b) { return a.doc < b.doc; });
    segments_.clear();
    segments_.push_back(std::move(merged));
    segments_.emplace_back();
  }
  size_t live_docs() const { return live_.size(); }
  size_t segments() const { return segments_.size(); }
  double avg_len() const {
    return live_.empty() ? 0.0 : double(total_len_) / live_.size();
  }
  size_t doc_freq(const std::string& term) const {
    size_t df = 0;
    for (auto& s : segments_) {
      auto it = s.postings.find(term);
      if (it == s.postings.end()) continue;
      for (auto& p : it->second) if (!s.deleted.count(p.doc)) ++df;
    }
    return df;
  }
  // BM25 (k1=1.2, b=0.75), OR semantics, top-k via min-heap.
  std::vector<Hit> search(const std::string& query, size_t k = 10) const {
    return score_terms(tokenize(query), k, nullptr);
  }
  // Phrase: terms must occur consecutively, in order. Scored by BM25 sum.
  std::vector<Hit> phrase_search(const std::string& query, size_t k = 10) const {
    auto terms = tokenize(query);
    if (terms.size() < 2) return search(query, k);
    std::unordered_set<uint32_t> ok;
    for (auto& s : segments_) {
      auto it0 = s.postings.find(terms[0]);
      if (it0 == s.postings.end()) continue;
      for (auto& p0 : it0->second) {
        if (s.deleted.count(p0.doc)) continue;
        // position sets for remaining terms in this doc
        std::vector<const std::vector<uint32_t>*> rest;
        bool all = true;
        for (size_t t = 1; t < terms.size() && all; ++t) {
          auto it = s.postings.find(terms[t]);
          const std::vector<uint32_t>* found = nullptr;
          if (it != s.postings.end())
            for (auto& p : it->second)
              if (p.doc == p0.doc) { found = &p.positions; break; }
          if (!found) all = false; else rest.push_back(found);
        }
        if (!all) continue;
        for (uint32_t start : p0.positions) {
          bool match = true;
          for (size_t t = 0; t < rest.size() && match; ++t)
            match = std::binary_search(rest[t]->begin(), rest[t]->end(),
                                        start + uint32_t(t) + 1);
          if (match) { ok.insert(p0.doc); break; }
        }
      }
    }
    return score_terms(terms, k, &ok);
  }

 private:
  std::vector<Hit> score_terms(const std::vector<std::string>& terms, size_t k,
                               const std::unordered_set<uint32_t>* only) const {
    std::unordered_map<uint32_t, double> scores;
    const double n = double(live_.size()), avg = avg_len();
    if (n == 0 || avg == 0) return {};
    std::unordered_set<std::string> uniq(terms.begin(), terms.end());
    for (auto& term : uniq) {
      double df = double(doc_freq(term));
      if (df == 0) continue;
      double idf = std::log(1.0 + (n - df + 0.5) / (df + 0.5));
      for (auto& s : segments_) {
        auto it = s.postings.find(term);
        if (it == s.postings.end()) continue;
        for (auto& p : it->second) {
          if (s.deleted.count(p.doc)) continue;
          if (only && !only->count(p.doc)) continue;
          double tf = double(p.positions.size());
          double len = double(s.doc_len.at(p.doc));
          scores[p.doc] += idf * (tf * 2.2) /
                           (tf + 1.2 * (0.25 + 0.75 * len / avg));
        }
      }
    }
    using Node = std::pair<double, uint32_t>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> heap;
    for (auto& [doc, sc] : scores) {
      heap.push({sc, doc});
      if (heap.size() > k) heap.pop();
    }
    std::vector<Hit> out;
    while (!heap.empty()) { out.push_back({heap.top().second, heap.top().first}); heap.pop(); }
    std::sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) {
      return a.score != b.score ? a.score > b.score : a.doc < b.doc;
    });
    return out;
  }
  size_t segment_docs_;
  std::vector<Segment> segments_;
  std::unordered_set<uint32_t> live_;
  uint64_t total_len_ = 0;
};

}  // namespace searchforge
