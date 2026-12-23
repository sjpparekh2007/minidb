#ifndef MINIDB_ENGINE_HPP
#define MINIDB_ENGINE_HPP

#include "types.hpp"
#include "storage.hpp"
#include "sql_parser.hpp"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace minidb {

// High-level relational database engine managing catalog, tables,
// query optimization (B+ Tree Index Seek / Range Scan vs Full Scan),
// execution, SQL dump export (MySQL/SQLite compatible), and benchmarks.
class DatabaseEngine {
public:
    explicit DatabaseEngine(const std::string& data_dir = "data", int btree_order = BPlusTree::DEFAULT_ORDER);
    ~DatabaseEngine();

    // Loads all existing .mdb table files from data_dir.
    bool open(std::string& err);

    // Executes one or more semicolon-separated SQL statements.
    QueryResult execute(const std::string& sql);

    // Catalog & metadata inspection
    std::vector<std::string> table_names() const;
    const TableStorage* get_table(const std::string& name) const;
    TableStorage* get_table(const std::string& name);
    std::vector<IndexInfo> all_indexes() const;
    std::string data_dir() const { return data_dir_; }

    // Loads a rich showcase dataset (students, courses, enrollments/orders) for instant demos.
    QueryResult seed_demo_data();

    // Exports schema + INSERT statements compatible with MySQL and SQLite.
    bool export_sql_dump(const std::string& out_path, std::string& err) const;

    // Runs a real Full Table Scan vs B+ Tree Index benchmark on a temporary table.
    BenchmarkResult run_benchmark(size_t row_count = 50000, size_t lookup_queries = 1000, size_t range_queries = 200);

    // Helper for formatting QueryResult as an aligned ASCII table.
    static std::string format_result_table(const QueryResult& res, size_t max_rows = 50);

private:
    std::string data_dir_;
    int btree_order_;
    std::map<std::string, std::unique_ptr<TableStorage> > tables_; // lowercase table name -> storage

    static bool ensure_dir_exists(const std::string& path);
    static std::vector<std::string> list_mdb_files(const std::string& dir);
    static bool delete_file(const std::string& path);

    QueryResult exec_create_table(const ParsedStatement& stmt);
    QueryResult exec_create_index(const ParsedStatement& stmt);
    QueryResult exec_drop_table(const ParsedStatement& stmt);
    QueryResult exec_insert(const ParsedStatement& stmt);
    QueryResult exec_select(const ParsedStatement& stmt, bool explain_only);
    QueryResult exec_update(const ParsedStatement& stmt);
    QueryResult exec_delete(const ParsedStatement& stmt);
    QueryResult exec_show_tables();
    QueryResult exec_show_indexes(const ParsedStatement& stmt);
    QueryResult exec_describe(const ParsedStatement& stmt);

    // Candidate row fetching with automatic B+ Tree index optimizer
    std::vector<uint64_t> fetch_candidates(
        const TableStorage& table,
        const std::vector<Condition>& conds,
        QueryPlan& plan) const;

    static bool evaluate_conditions(
        const TableSchema& schema,
        const Row& row,
        const std::vector<Condition>& conds);

    static bool match_like(const std::string& text, const std::string& pattern);
    static bool coerce_value(ColumnType target, Value& val, std::string& err);
};

} // namespace minidb

#endif // MINIDB_ENGINE_HPP
