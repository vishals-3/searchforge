# searchforge

[![CI](https://github.com/vishals-3/searchforge/actions/workflows/ci.yml/badge.svg)](https://github.com/vishals-3/searchforge/actions/workflows/ci.yml)

An inverted-index search core in header-only C++17 — the layer underneath
Lucene / Elasticsearch / Tantivy-style systems, built from the algorithms:

- **Segments + tombstones + merge**: writes land in an active segment,
  deletes/updates are tombstones, `merge()` compacts all segments and drops
  dead docs (the Lucene model, minus on-disk formats).
- **BM25 ranking** (k1=1.2, b=0.75, Robertson IDF) with global corpus
  statistics across segments, top-k via a bounded min-heap.
- **Phrase queries** from positional postings: terms must occur
  consecutively, in order, verified by binary search over position lists.
- **Delta + varint posting compression** codec for doc-id lists.

## Measured (this machine, Release)

50k synthetic docs, 80 tokens/doc, Zipf-ish vocabulary of 5k terms:

```
indexed 50000 docs in 1.82s (27398 docs/s), segments=13
query 't10'       avg 2.22 ms   (dense term, df=13841)
query 't10 t50'   avg 3.22 ms
query 't500 t2000' avg 0.23 ms  (rare terms)
delta+varint: 16667 ids 66668B raw -> 16667B (4x)
```

Query cost tracks posting-list length, not corpus size: rare-term queries
are ~10x cheaper than dense-term ones on the same index.

## Build & test

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/bench_search
```

CI runs Release + ASan/UBSan. Tests use a `CHECK` macro, not `assert`, so
they still run under `-DNDEBUG`.

## Honest limits

In-memory only (no mmap/on-disk segment format), single-threaded, no
stemming/stopwords, no block-max WAND pruning, phrase scoring is plain BM25
sum over matching docs. See ARCHITECTURE.md.
