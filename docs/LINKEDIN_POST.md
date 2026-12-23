# LinkedIn Post & Resume Bullet Templates

*(Replace the `XXx` numbers below with the exact numbers printed by `minidb.exe --bench 25000`!)*

---

## Ready-to-Post LinkedIn Showcase

Most of us use SQL databases every day—so I decided to build one **from scratch** to truly understand what happens beneath `SELECT * FROM table WHERE id = ?`.

Introducing **MiniDB** — a custom relational database engine built in **C++11** with **zero external dependencies**.

What's inside:
- **From-scratch B+ Tree Indexing** (configurable fanout, node splitting, sibling leaf linked-list for fast range scans)
- **Custom Binary Disk Storage Engine** (`.mdb` format with magic header, variable-length slots, in-place updates & tombstone deletes)
- **Hand-written SQL Lexer & Recursive-Descent Parser** (`CREATE TABLE`, `CREATE INDEX`, `INSERT`, `SELECT`, `WHERE`, `BETWEEN`, `LIKE`, `ORDER BY`, `LIMIT`, Aggregates, `UPDATE`, `DELETE`, `EXPLAIN`)
- **Query Optimizer** that automatically picks `INDEX_SEEK` / `INDEX_RANGE_SCAN` over `FULL_TABLE_SCAN`
- **Live Browser SQL Studio & Standalone Report** (embedded C++ HTTP server using raw sockets + HTML5/CSS3/SVG B+ Tree visualizer)
- **MySQL / SQLite-compatible `.sql` dump export**

Benchmark result on **25,000 disk-backed rows**:
- Point lookups (`WHERE id = ?`): **XXx faster** with B+ Tree Index Seek vs Full Table Scan
- Range scans (`BETWEEN x AND x+100`): **XXx faster** via leaf linked-list traversal

Next on the roadmap: Write-Ahead Log (WAL) for crash recovery, LRU Buffer Pool, and `INNER JOIN`.

Source code & architecture deep-dive on GitHub: `<YOUR_GITHUB_REPO_URL>`

#CPlusPlus #DatabaseInternals #DBMS #DataStructures #BPlusTree #SQL #SoftwareEngineering #ComputerScience #OpenSource #BuildInPublic

---

## Resume Bullet Points (Copy-Paste Ready)

- **MiniDB — Custom Relational Database Engine** *(C++11, SQL, B+ Tree, DBMS, HTML5/CSS3, Winsock2)*
  - Engineered a zero-dependency disk-backed relational database engine in C++11 with a custom binary `.mdb` storage format, variable-length record slots, in-place updates, and tombstone deletion.
  - Implemented a B+ Tree index (unique primary & non-unique secondary indexes) with linked leaf nodes and a query optimizer supporting `EXPLAIN`, achieving **XXx faster** point lookups and **XXx faster** range scans over full table scans on 25K+ rows.
  - Built a recursive-descent SQL parser (`CREATE`, `INSERT`, `SELECT`, `UPDATE`, `DELETE`, aggregates, `LIKE`, `BETWEEN`), MySQL/SQLite-compatible SQL dump exporter, embedded HTTP server, and HTML5/CSS3/SVG B+ Tree visualizer.
