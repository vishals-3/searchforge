#include "searchforge/search.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{ if(!(x)){ std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#x); std::exit(1);} }while(0)
#include <iostream>
using namespace searchforge;
static bool has(const std::vector<Hit>& h, uint32_t d) {
  for (auto& x : h) if (x.doc == d) return true;
  return false;
}
int main() {
  // tokenizer + codec
  CHECK(tokenize("Hello, BM25-world! 42") ==
         (std::vector<std::string>{"hello", "bm25", "world", "42"}));
  std::vector<uint32_t> ids{1, 2, 5, 100, 100000};
  CHECK(decode_deltas(encode_deltas(ids)) == ids);
  CHECK(encode_deltas(ids).size() < ids.size() * 4);

  Index ix(2);  // tiny segments to exercise segment logic
  ix.add(1, "the quick brown fox jumps");
  ix.add(2, "quick quick hare runs quick");
  ix.add(3, "brown bear sleeps all winter");
  ix.add(4, "the fox and the hare");
  CHECK(ix.live_docs() == 4);
  CHECK(ix.doc_freq("quick") == 2);

  auto h = ix.search("quick");
  CHECK(h.size() == 2 && h[0].doc == 2);          // higher tf wins
  CHECK(ix.search("nonexistent").empty());
  CHECK(ix.search("fox hare").size() == 3);        // OR semantics

  auto ph = ix.phrase_search("quick brown");
  CHECK(ph.size() == 1 && ph[0].doc == 1);
  CHECK(ix.phrase_search("brown quick").empty());  // order matters
  CHECK(has(ix.phrase_search("the fox"), 4));

  // delete / update / merge
  CHECK(ix.erase(2));
  CHECK(!ix.erase(2));
  CHECK(ix.search("quick").size() == 1);
  ix.add(2, "tortoise wins the race");              // re-add same id
  CHECK(has(ix.search("tortoise"), 2));
  CHECK(ix.search("hare").size() == 1);
  ix.add(1, "completely new content");              // update in place
  CHECK(ix.search("fox").size() == 1);
  CHECK(has(ix.search("completely"), 1));
  size_t before = ix.segments();
  ix.merge();
  CHECK(ix.segments() < before);
  CHECK(ix.live_docs() == 4);
  CHECK(has(ix.search("tortoise"), 2));
  CHECK(ix.doc_freq("the") == 2);  // docs 2 (re-added) and 4

  // top-k truncation + deterministic order
  Index big;
  for (uint32_t i = 0; i < 100; ++i)
    big.add(i, "common term doc" + std::to_string(i % 7));
  auto top = big.search("common", 5);
  CHECK(top.size() == 5);
  for (size_t i = 1; i < top.size(); ++i) CHECK(top[i-1].score >= top[i].score);

  std::cout << "all tests passed\n";
}
