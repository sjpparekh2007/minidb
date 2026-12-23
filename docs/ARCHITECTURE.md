# MiniDB Architecture & Interview Prep Guide

This document explains every internal component of **MiniDB** so you can confidently walk interviewers through design choices, data structures, and trade-offs.

---

## 1. High-Level Architecture

```
SQL Query / CLI REPL / Browser Web Studio (HTML5 + CSS3)
                     │
                     ▼
        ┌────────────────────────┐
        │   SqlParser (Lexer +   │  Tokenizes & parses SQL into AST
        │ Recursive Descent AST) │  (CREATE, INSERT, SELECT, UPDATE, DELETE, EXPLAIN...)
        └────────────┬───────────┘
                     ▼
        ┌────────────────────────┐
        │    DatabaseEngine      │  Catalog manager, Type coercion, Query Planner
        │   & Query Optimizer    │  (chooses INDEX_SEEK / RANGE_SCAN vs FULL_SCAN)
        └──────┬──────────┬──────┘
               │          │
       ┌───────▼──┐    ┌──▼──────────┐
       │ BPlusTree│    │TableStorage │  Binary .mdb file format
       │  Index   │    │  (Disk I/O) │  (Header + variable record slots + tombstones)
       └──────────┘    └─────────────┘
```

---

## 2. On-Disk Binary File Format (`data/<table>.mdb`)

Each table lives in its own binary `.mdb` file:

| Section | Size | Description |
| :--- | :--- | :--- |
| Magic Header | 4 bytes | ASCII `"MNDB"` for format validation |
| Format Version | `uint32_t` (4B) | Currently `1` |
| Table Name | `uint32_t len` + bytes | Table identifier |
| Column Count | `uint32_t` (4B) | Number of columns |
| Column Definitions | variable | Name, `ColumnType` (`INT`/`DOUBLE`/`TEXT`), `is_primary_key`, `is_indexed` |
| `next_row_id` | `uint64_t` (8B) | Auto-incrementing internal row ID updated on insert |
| Record Slots | sequential | `[1B alive][4B slot_capacity][4B payload_len][8B row_id][payload bytes]` |

### Why Variable-Length Slots + Tombstones?
- **`INSERT`:** Appends at EOF in **O(1)** time and records the byte offset in the B+ Tree index.
- **`SELECT` via Index:** Looks up the exact byte offset in **O(log N)** via the B+ Tree, then performs a single `seekg(offset)` read!
- **`UPDATE`:** If the new serialized row fits within `slot_capacity`, it overwrites **in-place** (zero file growth). If it grows larger, the old slot is marked dead (`alive = 0`), the new row is appended at EOF, and the B+ Tree pointer is updated.
- **`DELETE`:** Marks `alive = 0` in-place (tombstone) and removes the key from active B+ Tree indexes.

---

## 3. B+ Tree Index (`include/bplus_tree.hpp`)

- **Default Fanout (Order):** `32` (up to `31` keys per node) — keeps tree height tiny even for tens of thousands of rows (e.g. 50,000 rows fit in height **4**!).
- **Internal Nodes:** Store only separator keys and child pointers (high fanout).
- **Leaf Nodes:** Store sorted `(key, vector<file_offset>)` entries and maintain a **`next` sibling pointer** forming a singly linked list across all leaves.
- **Unique vs Non-Unique:** Primary keys enforce uniqueness; secondary indexes (created via `CREATE INDEX`) store a list of offsets per key to support duplicate values (e.g. multiple students with `year = 3`).
- **Range Queries (`BETWEEN`, `<`, `<=`, `>`, `>=`):** Traverse down to the starting leaf in `O(log N)`, then follow `leaf->next` pointers sequentially until the upper bound — **O(log N + K)** instead of scanning all `N` rows!

---

## 4. Time Complexity Summary

| Operation | Full Table Scan | With B+ Tree Index |
| :--- | :--- | :--- |
| Point Lookup (`WHERE id = x`) | `O(N)` | `O(log N)` |
| Range Scan (`BETWEEN a AND b`) | `O(N)` | `O(log N + K)` |
| Insert | `O(1)` | `O(log N)` |
| Update (by PK) | `O(N)` | `O(log N)` |
| Delete (by PK) | `O(N)` | `O(log N)` |

---

## 5. Honest Design Trade-Offs (Great Interview Answers!)

1. **Lazy deletion on B+ Tree underflow:** Removing keys erases them from leaf nodes without full sibling borrow/merge rebalancing. This keeps the deletion code concise and reliable while maintaining sorted leaf invariants; a `VACUUM`/compaction command rebuilds the tree cleanly if heavy churn occurs.
2. **Indexes rebuilt on startup:** Opening a `.mdb` file scans record slots once to rebuild B+ Tree indexes in memory. This guarantees zero index/data desynchronization and takes only milliseconds for typical datasets.
3. **Single-threaded local HTTP server:** `HttpServer` handles requests sequentially using raw Winsock2 / POSIX sockets with zero external libraries — ideal for a local developer studio and easy to reason about without race conditions.
4. **No ACID Write-Ahead Log (WAL) or transactions yet:** Listed cleanly as next roadmap items (WAL crash recovery, buffer pool LRU cache, `JOIN` support, and B+ Tree disk-page persistence).
