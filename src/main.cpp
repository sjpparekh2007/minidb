#include "engine.hpp"
#include "report_gen.hpp"
#include "server.hpp"
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

using namespace minidb;

namespace {

void print_banner() {
    std::cout << "\n"
              << "  __  __ _       _ ____  ____  \n"
              << " |  \\/  (_)_ __ (_)  _ \\| __ ) \n"
              << " | |\\/| | | '_ \\| | | | |  _ \\ \n"
              << " | |  | | | | | | | |_| | |_) |\n"
              << " |_|  |_|_|_| |_|_|____/|____/ \n"
              << "  Custom Relational DB Engine (C++11 | B+ Tree | Binary Storage)\n"
              << "  Type .help for commands or SQL statements ending with ';'.\n\n";
}

void print_help() {
    std::cout << "SQL Statements:\n"
              << "  CREATE TABLE t (id INT PRIMARY KEY, name TEXT, score DOUBLE);\n"
              << "  CREATE INDEX idx_name ON t (col);\n"
              << "  INSERT INTO t (cols) VALUES (...), (...);\n"
              << "  SELECT * | cols | COUNT/SUM/AVG/MIN/MAX FROM t [WHERE ...] [ORDER BY col ASC|DESC] [LIMIT n];\n"
              << "  UPDATE t SET col = val [WHERE ...];\n"
              << "  DELETE FROM t [WHERE ...];\n"
              << "  EXPLAIN SELECT ... FROM t WHERE ...;\n"
              << "  SHOW TABLES;  |  SHOW INDEXES;  |  DESCRIBE t;  |  DROP TABLE t;\n\n"
              << "REPL Commands:\n"
              << "  .help                   Show this help\n"
              << "  .tables                 List all tables\n"
              << "  .schema [table]         Show CREATE TABLE DDL\n"
              << "  .tree <table> [col]     Visualize B+ Tree levels in ASCII\n"
              << "  .seed                   Load demo tables (students & orders)\n"
              << "  .bench [rows]           Benchmark Full Scan vs B+ Tree (default 50000)\n"
              << "  .report [file.html]     Generate standalone HTML5/CSS3 visual report\n"
              << "  .export-sql [file.sql]  Export MySQL/SQLite-compatible SQL dump\n"
              << "  .exit / .quit           Quit MiniDB\n\n";
}

void print_bench(const BenchmarkResult& b) {
    std::cout << "\n=== MiniDB Benchmark (" << b.row_count << " rows, B+ Tree height="
              << b.btree_height << ", nodes=" << b.btree_nodes << ") ===\n";
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "  Bulk Insert (" << b.row_count << " rows):      " << b.insert_ms << " ms\n";
    std::cout << "  Point Lookups (" << b.lookup_queries << " queries):\n"
              << "    Full Table Scan O(N):         " << b.full_scan_lookup_ms << " ms\n"
              << "    B+ Tree Index Seek O(log N):  " << b.btree_lookup_ms << " ms"
              << "  --> " << std::setprecision(1) << b.lookup_speedup << "x faster\n";
    std::cout << std::setprecision(2);
    std::cout << "  Range Scans (" << b.range_queries << " x 100-row window):\n"
              << "    Full Table Scan O(N):         " << b.full_scan_range_ms << " ms\n"
              << "    B+ Tree Leaf Scan O(logN+K):  " << b.btree_range_ms << " ms"
              << "  --> " << std::setprecision(1) << b.range_speedup << "x faster\n\n";
}

} // namespace

int main(int argc, char* argv[]) {
    std::string data_dir = "data";
    std::string web_dir = "web";
    std::string run_file;
    std::string report_path;
    std::string export_path;
    bool mode_bench = false;
    bool mode_serve = false;
    bool mode_seed = false;
    size_t bench_rows = 50000;
    int port = 8080;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--data" && i + 1 < argc) data_dir = argv[++i];
        else if (arg == "--web" && i + 1 < argc) web_dir = argv[++i];
        else if (arg == "--file" && i + 1 < argc) run_file = argv[++i];
        else if (arg == "--bench") {
            mode_bench = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                long long v = std::strtoll(argv[++i], nullptr, 10);
                if (v >= 100) bench_rows = static_cast<size_t>(v);
            }
        } else if (arg == "--report") {
            report_path = "docs/minidb_report.html";
            if (i + 1 < argc && argv[i + 1][0] != '-') report_path = argv[++i];
        } else if (arg == "--export-sql") {
            export_path = "data/minidb_dump.sql";
            if (i + 1 < argc && argv[i + 1][0] != '-') export_path = argv[++i];
        } else if (arg == "--serve") {
            mode_serve = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') port = std::atoi(argv[++i]);
        } else if (arg == "--seed") {
            mode_seed = true;
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: minidb [options]\n"
                      << "  --data <dir>           Storage directory (default: data)\n"
                      << "  --seed                 Seed demo tables if missing\n"
                      << "  --file <script.sql>    Execute SQL script file\n"
                      << "  --bench [rows]         Run Full Scan vs B+ Tree benchmark\n"
                      << "  --report [out.html]    Generate standalone HTML5/CSS3 report\n"
                      << "  --export-sql [out.sql] Export MySQL/SQLite-compatible SQL dump\n"
                      << "  --serve [port]         Launch MiniDB Web Studio (default port: 8080)\n"
                      << "  --web <dir>            Static web directory (default: web)\n";
            return 0;
        }
    }

    DatabaseEngine engine(data_dir);
    std::string err;
    if (!engine.open(err)) {
        std::cerr << "Startup error: " << err << "\n";
        return 1;
    }

    if (mode_seed) {
        QueryResult res = engine.seed_demo_data();
        std::cout << res.message << "\n";
    }

    if (!run_file.empty()) {
        std::ifstream ifs(run_file.c_str());
        if (!ifs.is_open()) {
            std::cerr << "Failed to open SQL file: " << run_file << "\n";
            return 1;
        }
        std::ostringstream oss;
        oss << ifs.rdbuf();
        QueryResult res = engine.execute(oss.str());
        std::cout << DatabaseEngine::format_result_table(res);
        return res.success ? 0 : 1;
    }

    if (!export_path.empty()) {
        if (!engine.export_sql_dump(export_path, err)) {
            std::cerr << "Export error: " << err << "\n";
            return 1;
        }
        std::cout << "Exported MySQL/SQLite-compatible SQL dump to: " << export_path << "\n";
    }

    if (mode_bench && report_path.empty()) {
        BenchmarkResult br = engine.run_benchmark(bench_rows, 1000, 200);
        print_bench(br);
        if (!mode_serve) return 0;
    }

    if (!report_path.empty()) {
        if (engine.table_names().empty()) {
            engine.seed_demo_data();
        }
        std::cout << "Running benchmark (" << bench_rows << " rows) for HTML report...\n";
        BenchmarkResult br = engine.run_benchmark(bench_rows, 1000, 200);
        print_bench(br);
        if (!ReportGenerator::generate(engine, br, report_path, err)) {
            std::cerr << "Report error: " << err << "\n";
            return 1;
        }
        std::cout << "HTML5/CSS3 visual report generated: " << report_path << "\n";
        if (!mode_serve) return 0;
    }

    if (mode_serve) {
        if (engine.table_names().empty()) {
            engine.seed_demo_data();
        }
        HttpServer server(engine, web_dir, port);
        if (!server.run(err)) {
            std::cerr << "Server error: " << err << "\n";
            return 1;
        }
        return 0;
    }

    if (!export_path.empty() && !mode_bench && !mode_serve) {
        return 0;
    }

    // Interactive SQL REPL
    print_banner();
    std::string line;
    std::string buffer;

    while (true) {
        std::cout << (buffer.empty() ? "minidb> " : "   ...> ") << std::flush;
        if (!std::getline(std::cin, line)) {
            std::cout << "\n";
            break;
        }
        std::string trimmed = trim(line);
        if (trimmed.empty()) continue;

        if (buffer.empty() && trimmed[0] == '.') {
            std::istringstream iss(trimmed);
            std::string cmd;
            iss >> cmd;
            std::string lower_cmd = to_lower(cmd);

            if (lower_cmd == ".exit" || lower_cmd == ".quit") {
                std::cout << "Bye!\n";
                break;
            } else if (lower_cmd == ".help") {
                print_help();
            } else if (lower_cmd == ".tables") {
                std::cout << DatabaseEngine::format_result_table(engine.execute("SHOW TABLES;"));
            } else if (lower_cmd == ".seed") {
                std::cout << engine.seed_demo_data().message << "\n";
            } else if (lower_cmd == ".schema") {
                std::string tname;
                iss >> tname;
                std::vector<std::string> names = engine.table_names();
                for (size_t i = 0; i < names.size(); ++i) {
                    if (tname.empty() || to_lower(tname) == to_lower(names[i])) {
                        const TableStorage* t = engine.get_table(names[i]);
                        if (t) std::cout << t->schema().to_ddl() << "\n";
                    }
                }
            } else if (lower_cmd == ".tree") {
                std::string tname, cname;
                iss >> tname >> cname;
                const TableStorage* t = engine.get_table(tname);
                if (!t) {
                    std::cout << "Usage: .tree <table> [column]\n";
                } else {
                    int idx = cname.empty() ? t->schema().primary_key_index : t->schema().find_column(cname);
                    if (idx < 0 || !t->has_index_on(idx)) {
                        std::cout << "No B+ Tree index found on that column.\n";
                    } else {
                        BPlusTree viz(6, t->get_index(idx)->is_unique());
                        const std::vector<uint64_t>& offs = t->all_offsets();
                        size_t cap = std::min(offs.size(), static_cast<size_t>(48));
                        for (size_t i = 0; i < cap; ++i) {
                            Row r;
                            if (t->read_row_at(offs[i], r) && !r.values[idx].is_null) {
                                viz.insert(r.values[idx].int_val, offs[i]);
                            }
                        }
                        std::cout << "Real Index Stats: order=" << t->get_index(idx)->order()
                                  << ", height=" << t->get_index(idx)->height()
                                  << ", nodes=" << t->get_index(idx)->node_count()
                                  << ", keys=" << t->get_index(idx)->key_count() << "\n";
                        std::cout << viz.to_ascii(12);
                    }
                }
            } else if (lower_cmd == ".bench") {
                size_t rows = 50000;
                iss >> rows;
                if (rows < 100) rows = 100;
                std::cout << "Benchmarking " << rows << " rows...\n";
                print_bench(engine.run_benchmark(rows, 1000, 200));
            } else if (lower_cmd == ".report") {
                std::string out = "docs/minidb_report.html";
                iss >> out;
                BenchmarkResult br = engine.run_benchmark(25000, 500, 100);
                if (ReportGenerator::generate(engine, br, out, err)) {
                    std::cout << "Report generated: " << out << "\n";
                } else {
                    std::cout << "ERROR: " << err << "\n";
                }
            } else if (lower_cmd == ".export-sql") {
                std::string out = "data/minidb_dump.sql";
                iss >> out;
                if (engine.export_sql_dump(out, err)) {
                    std::cout << "Exported SQL dump to: " << out << "\n";
                } else {
                    std::cout << "ERROR: " << err << "\n";
                }
            } else {
                std::cout << "Unknown command '" << cmd << "'. Type .help for options.\n";
            }
            continue;
        }

        buffer += line + "\n";
        if (trimmed.back() == ';') {
            QueryResult res = engine.execute(buffer);
            std::cout << DatabaseEngine::format_result_table(res);
            buffer.clear();
        }
    }

    return 0;
}
