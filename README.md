# MiniDB — Custom Relational Database Engine in C++

![C++11](https://img.shields.io/badge/C%2B%2B-11-00599C?style=flat-square&logo=cplusplus&logoColor=white)
![Zero Dependencies](https://img.shields.io/badge/Dependencies-Zero-34d399?style=flat-square)
![B+ Tree Index](https://img.shields.io/badge/Index-B%2B%20Tree-38bdf8?style=flat-square)
![Tests Passing](https://img.shields.io/badge/Tests-34%2F34%20Passing-brightgreen?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%20%7C%20Linux%20%7C%20macOS-64748b?style=flat-square)

A lightweight, **disk-backed relational database engine** built completely from scratch in **C++11** with **zero external dependencies**. Designed to demonstrate real database internals: **B+ Tree indexing**, **binary storage persistence**, **SQL parsing**, **query optimization (`EXPLAIN`)**, **MySQL/SQLite SQL dump export**, and an interactive **HTML5/CSS3/SVG Web Studio**.

---

## Features

- **Custom Binary Storage Engine (`.mdb` files)**
  - Magic header (`MNDB`), format versioning, schema metadata persistence, and auto-incrementing row IDs.
  - Variable-length record slots with **in-place updates** (when payload fits) and **tombstone deletion**.
  - Full persistence across restarts with automatic B+ Tree index rebuilding on load.
- **From-Scratch B+ Tree Index**
  - Configurable fanout (default order `32`), node splitting, and **linked leaf sibling pointers** for `O(log N + K)` range scans.
  - Unique primary key indexes (`PRIMARY KEY`) and non-unique secondary indexes (`CREATE INDEX`).
  - Renders **ASCII trees** in the terminal (`.tree`) and crisp **inline SVG diagrams** in HTML5/CSS3 reports and Web Studio.
- **SQL Lexer, Recursive-Descent Parser & Executor**
  - `CREATE TABLE`, `CREATE INDEX`, `DROP TABLE`
  - `INSERT INTO ... VALUES (...), (...)` (single & multi-row)
  - `SELECT` with `WHERE` (`=`, `!=`, `<>`, `<`, `<=`, `>`, `>=`, `BETWEEN`, `LIKE`, `AND`, `OR`), `ORDER BY ASC|DESC`, `LIMIT`, and aggregates (`COUNT`, `SUM`, `AVG`, `MIN`, `MAX`)
  - `UPDATE ... SET ... WHERE ...` (keeps B+ Tree indexes synchronized)
  - `DELETE FROM ... WHERE ...`
  - `EXPLAIN SELECT ...`, `SHOW TABLES`, `SHOW INDEXES`, `DESCRIBE <table>`
- **Automatic Query Optimizer**
  - Selects `INDEX_SEEK (B+ Tree)` for equality predicates, `INDEX_RANGE_SCAN (B+ Tree)` for range predicates (`<`, `<=`, `>`, `>=`, `BETWEEN`), and falls back to `FULL_TABLE_SCAN` when no index applies.
- **MySQL / SQLite Interoperability**
  - `.export-sql [file.sql]` exports standard DDL + `CREATE INDEX` + `INSERT` statements ready to import directly into **MySQL** or **SQLite**.
- **Built-in Benchmark & Visual Studio**
  - `--bench [rows]` compares disk-backed **Full Table Scan `O(N)`** vs **B+ Tree Index `O(log N)`** on point lookups and range scans.
  - `--report [out.html]` generates a **standalone HTML5/CSS3/SVG visual report** (zero JS required).
  - `--serve [port]` launches the embedded C++ HTTP server (Winsock2 / POSIX) serving the **HTML5/CSS3 MiniDB Web Studio**.

---

## Quick Start

### Windows (MinGW / g++)
```bat
build.bat
minidb.exe --seed --serve
```
Open **http://127.0.0.1:8080/** in your browser!

### Linux / macOS
```bash
make
./minidb --seed --serve
```

### Run Automated Tests
```bash
make test
```
Or directly on Windows:
```bat
g++ -std=c++11 -O2 -Wall -Wextra -Iinclude src/bplus_tree.cpp src/storage.cpp src/sql_parser.cpp src/engine.cpp src/report_gen.cpp src/server.cpp tests/test_minidb.cpp -o test_minidb.exe -lws2_32
test_minidb.exe
```

---

## CLI Modes & REPL Commands

| Command | Description |
| :--- | :--- |
| `minidb` | Launch interactive SQL REPL |
| `minidb --seed` | Load sample `students` (24 rows) & `orders` (10 rows) tables |
| `minidb --bench 25000` | Benchmark Full Table Scan vs B+ Tree on 25,000 rows |
| `minidb --report docs/minidb_report.html` | Generate standalone HTML5/CSS3/SVG visual report |
| `minidb --export-sql data/dump.sql` | Export MySQL/SQLite-compatible `.sql` dump |
| `minidb --serve 8080` | Start live browser Web Studio on `http://127.0.0.1:8080` |

Inside the REPL:
```sql
minidb> .seed
minidb> SHOW TABLES;
minidb> SELECT * FROM students WHERE id = 141;
minidb> EXPLAIN SELECT * FROM students WHERE id BETWEEN 115 AND 165;
minidb> .tree students id
minidb> .bench 25000
minidb> .report docs/minidb_report.html
minidb> .export-sql data/minidb_dump.sql
```

---

## Project Structure

```
minidb/
├── include/
│   ├── types.hpp          # ColumnType, Value, Row, TableSchema, QueryResult
│   ├── bplus_tree.hpp     # B+ Tree index (insert, remove, range scan, ASCII/SVG/JSON)
│   ├── storage.hpp        # Binary .mdb persistence engine & index manager
│   ├── sql_parser.hpp     # Lexer & recursive-descent SQL parser
│   ├── engine.hpp         # Catalog, optimizer, executor, SQL export, benchmark
│   ├── report_gen.hpp     # Standalone HTML5/CSS3/SVG visual report generator
│   └── server.hpp         # Zero-dependency Winsock2/POSIX HTTP server
├── src/                   # Implementations + main.cpp CLI/REPL
├── web/
│   ├── index.html         # MiniDB Web Studio UI
│   └── style.css          # Responsive dark-mode developer theme
├── tests/
│   └── test_minidb.cpp    # 34 automated unit & persistence checks
├── docs/
│   ├── ARCHITECTURE.md    # Deep-dive internals & interview prep guide
│   └── LINKEDIN_POST.md   # Showcase post & resume bullet templates
├── .github/workflows/
│   └── ci.yml             # Cross-platform Linux + Windows GitHub Actions CI
├── Makefile
└── build.bat
```

---

## Architecture & Interview Notes

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the full binary file layout, B+ Tree splitting diagrams, complexity table, and engineering trade-offs.

---

## Roadmap

- [ ] Write-Ahead Log (WAL) for crash recovery & atomic transactions (`BEGIN`/`COMMIT`/`ROLLBACK`)
- [ ] LRU Buffer Pool page cache
- [ ] `INNER JOIN` support (Nested Loop / Index Nested Loop Join)
- [ ] Table compaction (`VACUUM`) to reclaim tombstone space
- [ ] Secondary indexes on `TEXT` and `DOUBLE` columns

---

## License

MIT License — feel free to learn from, fork, and build upon MiniDB!
