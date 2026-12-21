#include "searchforge/search.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <random>
using namespace searchforge;
int main() {
  std::mt19937 rng(7);
  const int kDocs = 50000, kVocab = 5000;
  // Zipf-ish term sampling: rank via pow(uniform, 3)
  auto term = [&]() {
    double u = std::uniform_real_distribution<double>(0, 1)(rng);
    return "t" + std::to_string(int(std::pow(u, 3.0) * kVocab));
  };
  Index ix(4096);
  auto t0 = std::chrono::steady_clock::now();
  for (int d = 0; d < kDocs; ++d) {
    std::string text;
    for (int i = 0; i < 80; ++i) { text += term(); text += ' '; }
    ix.add(d, text);
  }
  auto t1 = std::chrono::steady_clock::now();
  double idx_s = std::chrono::duration<double>(t1 - t0).count();
  std::cout << "indexed " << kDocs << " docs in " << idx_s << "s ("
            << int(kDocs / idx_s) << " docs/s), segments=" << ix.segments() << "\n";

  for (const char* q : {"t10", "t10 t50", "t500 t2000"}) {
    auto s = std::chrono::steady_clock::now();
    size_t hits = 0;
    for (int i = 0; i < 200; ++i) hits += ix.search(q, 10).size();
    double ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - s).count() / 200;
    std::cout << "query '" << q << "' df=" << ix.doc_freq("t10")
              << " avg " << ms << " ms, hits/run=" << hits / 200 << "\n";
  }
  // posting compression on a dense term
  std::vector<uint32_t> ids;
  for (uint32_t i = 0; i < 50000; i += 3) ids.push_back(i);
  auto enc = encode_deltas(ids);
  std::cout << "delta+varint: " << ids.size() << " ids " << ids.size() * 4
            << "B raw -> " << enc.size() << "B ("
            << double(ids.size() * 4) / enc.size() << "x)\n";
  ix.merge();
  std::cout << "after merge segments=" << ix.segments()
            << " live=" << ix.live_docs() << "\n";
}
