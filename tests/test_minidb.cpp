#include "engine.hpp"
#include "bplus_tree.hpp"
#include "report_gen.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace minidb;

namespace {
int g_passed = 0;

void check(bool cond, const std::string& label) {
    if (!cond) {
        std::cerr << "[FAIL] " << label << "\n";
        std::exit(1);
    }
    ++g_passed;
    std::cout << "[PASS] " << label << "\n";
}

void test_bplus_tree() {
    BPlusTree tree(4, true); // small order forces frequent splits
    const int N = 500;
    for (int i = 1; i <= N; ++i) {
        // Pseudo-random insertion order
        int key = ((i * 73) % N) + 1;
        bool ok = tree.insert(key, static_cast<uint64_t>(key * 100));
        if (!ok) check(false, "B+Tree insert unique key");
    }
    check(true, "B+Tree inserted 500 unique keys");
    check(tree.key_count() == N, "B+Tree key_count == 500");
    check(!tree.insert(42, 999999), "B+Tree rejects duplicate unique key");
    check(tree.height() >= 3, "B+Tree height grows with splits");

    for (int k = 1; k <= N; ++k) {
        std::vector<uint64_t> r = tree.search(k);
        if (r.size() != 1 || r[0] != static_cast<uint64_t>(k * 100)) {
            check(false, "B+Tree exact lookup");
        }
    }
    check(true, "B+Tree all 500 exact lookups match");

    std::vector<uint64_t> rng = tree.range_search(true, 100, true, true, 199, true);
    check(rng.size() == 100, "B+Tree inclusive range search [100..199]");

    check(tree.remove(150, 15000), "B+Tree delete existing key 150");
    check(tree.search(150).empty(), "B+Tree deleted key not found");
    check(tree.key_count() == N - 1, "B+Tree key_count decremented after delete");

    std::string svg = tree.to_svg(10, 4);
    check(svg.find("<svg") != std::string::npos && svg.find("leafArrow") != std::string::npos,
          "B+Tree SVG visualization generated");
}

void test_engine_crud_and_persistence() {
    const std::string dir = "test_data_tmp";
    std::string err;

    {
        DatabaseEngine db(dir);
        check(db.open(err), "Engine open");
        check(db.execute("DROP TABLE users;").success || true, "Cleanup drop if exists");

        QueryResult r = db.execute("CREATE TABLE users (id INT PRIMARY KEY, name TEXT, age INT, score DOUBLE);");
        check(r.success, "CREATE TABLE users");

        r = db.execute("CREATE INDEX idx_users_age ON users (age);");
        check(r.success, "CREATE INDEX idx_users_age");

        r = db.execute(
            "INSERT INTO users (id, name, age, score) VALUES "
            "(10, 'Alice', 21, 9.1),"
            "(20, 'Bob', 22, 8.4),"
            "(30, 'Charlie', 21, 9.6),"
            "(40, 'Diana', 24, 8.9);");
        check(r.success && r.affected_rows == 4, "Multi-row INSERT (4 rows)");

        // Unique PK enforcement
        r = db.execute("INSERT INTO users VALUES (20, 'Dup', 25, 5.0);");
        check(!r.success, "Reject duplicate PRIMARY KEY");

        // Index seek optimizer check
        r = db.execute("SELECT name FROM users WHERE id = 30;");
        check(r.success && r.rows.size() == 1 && r.rows[0][0] == "Charlie", "SELECT WHERE id = 30");
        check(r.plan.operation.find("INDEX_SEEK") != std::string::npos, "Query plan uses INDEX_SEEK");

        // Secondary index seek
        r = db.execute("SELECT name FROM users WHERE age = 21 ORDER BY name ASC;");
        check(r.success && r.rows.size() == 2 && r.rows[0][0] == "Alice" && r.rows[1][0] == "Charlie",
              "Secondary index seek + ORDER BY ASC");

        // Range scan
        r = db.execute("SELECT id FROM users WHERE id BETWEEN 15 AND 35;");
        check(r.success && r.rows.size() == 2, "BETWEEN range scan");
        check(r.plan.operation.find("INDEX_RANGE_SCAN") != std::string::npos, "Query plan uses INDEX_RANGE_SCAN");

        // LIKE operator
        r = db.execute("SELECT name FROM users WHERE name LIKE 'a%';");
        check(r.success && r.rows.size() == 1 && r.rows[0][0] == "Alice", "Case-insensitive LIKE");

        // Aggregates
        r = db.execute("SELECT COUNT(*), MAX(score), MIN(age) FROM users;");
        check(r.success && r.rows[0][0] == "4" && r.rows[0][2] == "21", "Aggregates COUNT/MAX/MIN");

        // UPDATE growing payload size (triggers append + B+ Tree offset update)
        r = db.execute("UPDATE users SET name = 'Alexander The Great Updated Name' WHERE id = 10;");
        check(r.success && r.affected_rows == 1, "UPDATE row with larger payload");

        // DELETE row
        r = db.execute("DELETE FROM users WHERE id = 20;");
        check(r.success && r.affected_rows == 1, "DELETE row by PK");

        // SQL dump export
        check(db.export_sql_dump(dir + "/dump.sql", err), "Export MySQL/SQLite-compatible SQL dump");
    }

    // Reopen from disk to prove binary persistence & index rebuild!
    {
        DatabaseEngine db2(dir);
        check(db2.open(err), "Reopen engine from disk");

        QueryResult r = db2.execute("SELECT name FROM users WHERE id = 10;");
        check(r.success && r.rows.size() == 1 && r.rows[0][0] == "Alexander The Great Updated Name",
              "Persistence: updated row survived restart");

        r = db2.execute("SELECT * FROM users WHERE id = 20;");
        check(r.success && r.rows.empty(), "Persistence: deleted tombstone stayed deleted");

        r = db2.execute("SELECT COUNT(*) FROM users;");
        check(r.success && r.rows[0][0] == "3", "Persistence: row count == 3 after restart");

        r = db2.execute("EXPLAIN SELECT * FROM users WHERE id = 30;");
        check(r.success && r.plan.operation.find("INDEX_SEEK") != std::string::npos,
              "Persistence: B+ Tree index rebuilt automatically");

        // Test benchmark & report generator
        BenchmarkResult br = db2.run_benchmark(5000, 100, 40);
        check(br.lookup_speedup > 1.0, "Benchmark completed with positive B+ Tree speedup");
        check(ReportGenerator::generate(db2, br, dir + "/report.html", err), "HTML5/CSS3 report generation");

        check(db2.execute("DROP TABLE users;").success, "DROP TABLE users");
    }

    std::remove((dir + "/dump.sql").c_str());
    std::remove((dir + "/report.html").c_str());
}

} // namespace

int main() {
    std::cout << "=== Running MiniDB Test Suite ===\n";
    test_bplus_tree();
    test_engine_crud_and_persistence();
    std::cout << "=== ALL TESTS PASSED (" << g_passed << " checks) ===\n";
    return 0;
}
