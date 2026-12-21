# Architecture

## Why segments
Immutable-ish segments make writes append-only and deletes O(1) tombstones;
the cost is query fan-out across segments and dead space until merge.
`merge()` pays that back: one segment, tombstones dropped, postings
re-sorted. Updates are delete+add, so a doc id may exist in several
segments with only the newest copy live — `erase` therefore scans for the
non-tombstoned copy, and re-adding into a segment that holds the tombstone
forces a fresh segment so the tombstone cannot hide the new copy.

## Ranking
BM25 with corpus-global df / avg-length maintained across segments, so
scores are comparable regardless of which segment a doc landed in. Top-k
uses a size-k min-heap: O(matches log k), not O(matches log matches).

## Phrases
Positional postings (tf = position count, so no separate tf field). Phrase
check anchors on the first term's positions and binary-searches
start+1, start+2, ... in the other terms' position lists for that doc.

## Compression
Doc-id lists are sorted, so deltas are small; varint encodes most deltas
in one byte (measured 4x vs raw uint32 on a dense list). The codec is
standalone — wiring it into segment storage is the natural next step,
along with block-max indexes for WAND pruning of dense terms.
