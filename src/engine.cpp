#include "engine.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace minidb {

namespace {
double ms_since(std::chrono::high_resolution_clock::time_point start) {
    auto end = std::chrono::high_resolution_clock::now();
    return std::chrono::duration<double, std::milli>(end - start).count();
}

// Splits a string on semicolons outside of single/double quotes and -- comments.
std::vector<std::string> split_sql_statements(const std::string& input) {
    std::vector<std::string> stmts;
    std::string cur;
    bool in_single = false;
    bool in_double = false;
    bool in_comment = false;

    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (in_comment) {
            if (c == '\n') {
                in_comment = false;
                cur.push_back(c);
            }
            continue;
        }
        if (!in_single && !in_double && c == '-' && i + 1 < input.size() && input[i + 1] == '-') {
            in_comment = true;
            ++i;
            continue;
        }
        if (c == '\'' && !in_double) {
            in_single = !in_single;
            cur.push_back(c);
            continue;
        }
        if (c == '\"' && !in_single) {
            in_double = !in_double;
            cur.push_back(c);
            continue;
        }
        if (c == ';' && !in_single && !in_double) {
            std::string trimmed = trim(cur);
            if (!trimmed.empty()) stmts.push_back(trimmed);
            cur.clear();
            continue;
        }
        cur.push_back(c);
    }
    std::string trimmed = trim(cur);
    if (!trimmed.empty()) stmts.push_back(trimmed);
    return stmts;
}
} // namespace

DatabaseEngine::DatabaseEngine(const std::string& data_dir, int btree_order)
    : data_dir_(data_dir), btree_order_(btree_order) {}

DatabaseEngine::~DatabaseEngine() {}

bool DatabaseEngine::ensure_dir_exists(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return _mkdir(path.c_str()) == 0 || GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return true;
    return mkdir(path.c_str(), 0755) == 0;
#endif
}

std::vector<std::string> DatabaseEngine::list_mdb_files(const std::string& dir) {
    std::vector<std::string> files;
#ifdef _WIN32
    std::string pattern = dir + "\\*.mdb";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                files.push_back(dir + "/" + std::string(fd.cFileName));
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR* d = opendir(dir.c_str());
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != nullptr) {
            std::string name = ent->d_name;
            if (name.size() > 4 && name.substr(name.size() - 4) == ".mdb") {
                files.push_back(dir + "/" + name);
            }
        }
        closedir(d);
    }
#endif
    std::sort(files.begin(), files.end());
    return files;
}

bool DatabaseEngine::delete_file(const std::string& path) {
    return std::remove(path.c_str()) == 0;
}

bool DatabaseEngine::open(std::string& err) {
    if (!ensure_dir_exists(data_dir_)) {
        err = "Failed to create or access data directory: " + data_dir_;
        return false;
    }
    tables_.clear();
    std::vector<std::string> files = list_mdb_files(data_dir_);
    for (size_t i = 0; i < files.size(); ++i) {
        std::string load_err;
        std::unique_ptr<TableStorage> ts = TableStorage::open_file(files[i], load_err, btree_order_);
        if (ts) {
            std::string key = to_lower(ts->schema().name);
            tables_[key] = std::move(ts);
        }
    }
    return true;
}

std::vector<std::string> DatabaseEngine::table_names() const {
    std::vector<std::string> names;
    for (std::map<std::string, std::unique_ptr<TableStorage> >::const_iterator it = tables_.begin();
         it != tables_.end(); ++it) {
        names.push_back(it->second->schema().name);
    }
    return names;
}

const TableStorage* DatabaseEngine::get_table(const std::string& name) const {
    std::map<std::string, std::unique_ptr<TableStorage> >::const_iterator it = tables_.find(to_lower(name));
    return (it == tables_.end()) ? nullptr : it->second.get();
}

TableStorage* DatabaseEngine::get_table(const std::string& name) {
    std::map<std::string, std::unique_ptr<TableStorage> >::iterator it = tables_.find(to_lower(name));
    return (it == tables_.end()) ? nullptr : it->second.get();
}

std::vector<IndexInfo> DatabaseEngine::all_indexes() const {
    std::vector<IndexInfo> out;
    for (std::map<std::string, std::unique_ptr<TableStorage> >::const_iterator it = tables_.begin();
         it != tables_.end(); ++it) {
        std::vector<IndexInfo> list = it->second->list_indexes();
        out.insert(out.end(), list.begin(), list.end());
    }
    return out;
}

QueryResult DatabaseEngine::execute(const std::string& sql) {
    std::vector<std::string> stmts = split_sql_statements(sql);
    if (stmts.empty()) {
        return QueryResult::error("Empty SQL statement.");
    }

    QueryResult last_res;
    size_t total_affected = 0;
    auto total_start = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < stmts.size(); ++i) {
        ParsedStatement stmt;
        std::string parse_err;
        if (!SqlParser::parse(stmts[i], stmt, parse_err)) {
            return QueryResult::error(parse_err);
        }

        switch (stmt.type) {
            case StmtType::CREATE_TABLE: last_res = exec_create_table(stmt); break;
            case StmtType::CREATE_INDEX: last_res = exec_create_index(stmt); break;
            case StmtType::DROP_TABLE:   last_res = exec_drop_table(stmt); break;
            case StmtType::INSERT:       last_res = exec_insert(stmt); break;
            case StmtType::SELECT:       last_res = exec_select(stmt, stmt.is_explain); break;
            case StmtType::UPDATE:       last_res = exec_update(stmt); break;
            case StmtType::DELETE_STMT:  last_res = exec_delete(stmt); break;
            case StmtType::SHOW_TABLES:  last_res = exec_show_tables(); break;
            case StmtType::SHOW_INDEXES: last_res = exec_show_indexes(stmt); break;
            case StmtType::DESCRIBE:     last_res = exec_describe(stmt); break;
            default:                     last_res = QueryResult::error("Unsupported statement."); break;
        }

        if (!last_res.success) return last_res;
        total_affected += last_res.affected_rows;
    }

    if (stmts.size() > 1) {
        last_res.plan.elapsed_ms = ms_since(total_start);
        if (last_res.columns.empty()) {
            std::ostringstream oss;
            oss << "Executed " << stmts.size() << " statements (" << total_affected << " rows affected).";
            last_res.message = oss.str();
            last_res.affected_rows = total_affected;
        }
    }
    return last_res;
}

bool DatabaseEngine::coerce_value(ColumnType target, Value& val, std::string& err) {
    if (val.is_null) {
        val.type = target;
        return true;
    }
    if (val.type == target) return true;
    if (target == ColumnType::DOUBLE && val.type == ColumnType::INT) {
        val = Value::make_double(static_cast<double>(val.int_val));
        return true;
    }
    if (target == ColumnType::INT && val.type == ColumnType::DOUBLE) {
        val = Value::make_int(static_cast<int64_t>(val.double_val));
        return true;
    }
    if (target == ColumnType::TEXT) {
        val = Value::make_text(val.to_string());
        return true;
    }
    err = "Type mismatch: cannot store " + column_type_to_string(val.type) +
          " into " + column_type_to_string(target) + " column.";
    return false;
}

QueryResult DatabaseEngine::exec_create_table(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    std::string key = to_lower(stmt.table_name);
    if (tables_.find(key) != tables_.end()) {
        return QueryResult::error("Table '" + stmt.table_name + "' already exists.");
    }
    if (stmt.columns.empty()) {
        return QueryResult::error("Table must have at least one column.");
    }

    // Check duplicate column names & single PK
    int pk_count = 0;
    for (size_t i = 0; i < stmt.columns.size(); ++i) {
        if (stmt.columns[i].is_primary_key) ++pk_count;
        for (size_t j = i + 1; j < stmt.columns.size(); ++j) {
            if (to_lower(stmt.columns[i].name) == to_lower(stmt.columns[j].name)) {
                return QueryResult::error("Duplicate column name '" + stmt.columns[i].name + "'.");
            }
        }
    }
    if (pk_count > 1) {
        return QueryResult::error("Only one PRIMARY KEY column is supported per table.");
    }

    TableSchema schema;
    schema.name = stmt.table_name;
    schema.columns = stmt.columns;

    std::string file_path = data_dir_ + "/" + key + ".mdb";
    std::unique_ptr<TableStorage> ts(new TableStorage(schema, file_path, btree_order_));
    std::string err;
    if (!ts->create_file(err)) {
        return QueryResult::error(err);
    }

    tables_[key] = std::move(ts);
    QueryResult res = QueryResult::ok("Table '" + stmt.table_name + "' created.");
    res.plan.operation = "CREATE_TABLE";
    res.plan.table_name = stmt.table_name;
    res.plan.elapsed_ms = ms_since(start);
    return res;
}

QueryResult DatabaseEngine::exec_create_index(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    std::string err;
    if (!table->create_index(stmt.index_name, stmt.index_column, err)) {
        return QueryResult::error(err);
    }
    QueryResult res = QueryResult::ok(
        "B+ Tree index '" + stmt.index_name + "' created on " +
        stmt.table_name + "(" + stmt.index_column + ").");
    res.plan.operation = "CREATE_INDEX";
    res.plan.table_name = stmt.table_name;
    res.plan.index_name = stmt.index_name;
    res.plan.elapsed_ms = ms_since(start);
    return res;
}

QueryResult DatabaseEngine::exec_drop_table(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    std::string key = to_lower(stmt.table_name);
    std::map<std::string, std::unique_ptr<TableStorage> >::iterator it = tables_.find(key);
    if (it == tables_.end()) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    std::string path = it->second->file_path();
    tables_.erase(it);
    delete_file(path);

    QueryResult res = QueryResult::ok("Table '" + stmt.table_name + "' dropped.");
    res.plan.operation = "DROP_TABLE";
    res.plan.table_name = stmt.table_name;
    res.plan.elapsed_ms = ms_since(start);
    return res;
}

QueryResult DatabaseEngine::exec_insert(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }

    const TableSchema& schema = table->schema();
    std::vector<int> col_map;

    if (stmt.insert_columns.empty()) {
        for (size_t i = 0; i < schema.columns.size(); ++i) {
            col_map.push_back(static_cast<int>(i));
        }
    } else {
        for (size_t i = 0; i < stmt.insert_columns.size(); ++i) {
            int idx = schema.find_column(stmt.insert_columns[i]);
            if (idx < 0) {
                return QueryResult::error("Unknown column '" + stmt.insert_columns[i] +
                                          "' in table '" + schema.name + "'.");
            }
            col_map.push_back(idx);
        }
    }

    size_t inserted = 0;
    for (size_t r = 0; r < stmt.insert_rows.size(); ++r) {
        const std::vector<Value>& tuple = stmt.insert_rows[r];
        if (tuple.size() != col_map.size()) {
            return QueryResult::error("VALUES count does not match column count.");
        }

        std::vector<Value> row_vals(schema.columns.size());
        for (size_t c = 0; c < schema.columns.size(); ++c) {
            row_vals[c] = Value::make_null(schema.columns[c].type);
        }
        for (size_t c = 0; c < col_map.size(); ++c) {
            Value v = tuple[c];
            std::string coerce_err;
            if (!coerce_value(schema.columns[col_map[c]].type, v, coerce_err)) {
                return QueryResult::error(coerce_err);
            }
            row_vals[col_map[c]] = v;
        }

        uint64_t row_id = 0;
        std::string err;
        if (!table->insert_row(row_vals, row_id, err)) {
            return QueryResult::error(err);
        }
        ++inserted;
    }
    table->flush();

    std::ostringstream oss;
    oss << inserted << " row(s) inserted into '" << schema.name << "'.";
    QueryResult res = QueryResult::ok(oss.str(), inserted);
    res.plan.operation = "INSERT";
    res.plan.table_name = schema.name;
    res.plan.total_rows = table->row_count();
    res.plan.rows_returned = inserted;
    res.plan.elapsed_ms = ms_since(start);
    return res;
}

std::vector<uint64_t> DatabaseEngine::fetch_candidates(
    const TableStorage& table,
    const std::vector<Condition>& conds,
    QueryPlan& plan) const {

    plan.table_name = table.schema().name;
    plan.total_rows = table.row_count();
    plan.operation = "FULL_TABLE_SCAN";
    plan.index_name = "none";

    // Build readable filter description
    if (!conds.empty()) {
        std::ostringstream fdesc;
        for (size_t i = 0; i < conds.size(); ++i) {
            if (i > 0) fdesc << " " << conds[i].connector << " ";
            fdesc << conds[i].column << " " << SqlParser::cond_op_to_string(conds[i].op)
                  << " " << conds[i].value.to_sql_literal();
            if (conds[i].op == CondOp::BETWEEN) {
                fdesc << " AND " << conds[i].value2.to_sql_literal();
            }
        }
        plan.filter_desc = fdesc.str();
    }

    // Check if there is any OR connector — skip single-index shortcut if OR is present
    bool has_or = false;
    for (size_t i = 1; i < conds.size(); ++i) {
        if (conds[i].connector == "OR") {
            has_or = true;
            break;
        }
    }

    if (!has_or) {
        // Priority 1: Equality seek on indexed INT column (best selectivity)
        for (size_t i = 0; i < conds.size(); ++i) {
            const Condition& c = conds[i];
            if (c.op != CondOp::EQ || c.value.is_null || c.value.type != ColumnType::INT) continue;
            int col_idx = table.schema().find_column(c.column);
            if (col_idx >= 0 && table.has_index_on(col_idx)) {
                const BPlusTree* tree = table.get_index(col_idx);
                plan.operation = "INDEX_SEEK (B+ Tree)";
                plan.index_name = table.get_index_name(col_idx);
                std::vector<uint64_t> offs = tree->search(c.value.int_val);
                plan.rows_scanned = offs.size();
                return offs;
            }
        }

        // Priority 2: Range scan on indexed INT column
        for (size_t i = 0; i < conds.size(); ++i) {
            const Condition& c = conds[i];
            if (c.value.is_null || c.value.type != ColumnType::INT) continue;
            int col_idx = table.schema().find_column(c.column);
            if (col_idx < 0 || !table.has_index_on(col_idx)) continue;

            const BPlusTree* tree = table.get_index(col_idx);
            if (c.op == CondOp::BETWEEN && !c.value2.is_null && c.value2.type == ColumnType::INT) {
                plan.operation = "INDEX_RANGE_SCAN (B+ Tree)";
                plan.index_name = table.get_index_name(col_idx);
                std::vector<uint64_t> offs = tree->range_search(
                    true, c.value.int_val, true,
                    true, c.value2.int_val, true);
                plan.rows_scanned = offs.size();
                return offs;
            }
            if (c.op == CondOp::GT || c.op == CondOp::GTE) {
                plan.operation = "INDEX_RANGE_SCAN (B+ Tree)";
                plan.index_name = table.get_index_name(col_idx);
                // Combine with matching upper bound on same column if present
                bool has_max = false;
                int64_t max_k = 0;
                bool max_inc = true;
                for (size_t j = 0; j < conds.size(); ++j) {
                    if (j == i) continue;
                    if (to_lower(conds[j].column) == to_lower(c.column) &&
                        !conds[j].value.is_null && conds[j].value.type == ColumnType::INT &&
                        (conds[j].op == CondOp::LT || conds[j].op == CondOp::LTE)) {
                        has_max = true;
                        max_k = conds[j].value.int_val;
                        max_inc = (conds[j].op == CondOp::LTE);
                        break;
                    }
                }
                std::vector<uint64_t> offs = tree->range_search(
                    true, c.value.int_val, c.op == CondOp::GTE,
                    has_max, max_k, max_inc);
                plan.rows_scanned = offs.size();
                return offs;
            }
            if (c.op == CondOp::LT || c.op == CondOp::LTE) {
                plan.operation = "INDEX_RANGE_SCAN (B+ Tree)";
                plan.index_name = table.get_index_name(col_idx);
                std::vector<uint64_t> offs = tree->range_search(
                    false, 0, true,
                    true, c.value.int_val, c.op == CondOp::LTE);
                plan.rows_scanned = offs.size();
                return offs;
            }
        }
    }

    plan.rows_scanned = table.row_count();
    return table.all_offsets();
}

bool DatabaseEngine::match_like(const std::string& text, const std::string& pattern) {
    // Case-insensitive SQL LIKE supporting '%' (any sequence) and '_' (single char)
    std::string t = to_lower(text);
    std::string p = to_lower(pattern);
    size_t ti = 0, pi = 0;
    size_t star_idx = std::string::npos;
    size_t match_idx = 0;

    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '_' || p[pi] == t[ti])) {
            ++ti; ++pi;
        } else if (pi < p.size() && p[pi] == '%') {
            star_idx = pi++;
            match_idx = ti;
        } else if (star_idx != std::string::npos) {
            pi = star_idx + 1;
            ti = ++match_idx;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '%') ++pi;
    return pi == p.size();
}

bool DatabaseEngine::evaluate_conditions(
    const TableSchema& schema,
    const Row& row,
    const std::vector<Condition>& conds) {

    if (conds.empty()) return true;

    bool acc = false;
    for (size_t i = 0; i < conds.size(); ++i) {
        const Condition& c = conds[i];
        int col_idx = schema.find_column(c.column);
        bool single = false;
        if (col_idx >= 0) {
            const Value& v = row.values[col_idx];
            switch (c.op) {
                case CondOp::EQ:      single = (v.compare(c.value) == 0); break;
                case CondOp::NEQ:     single = (v.compare(c.value) != 0); break;
                case CondOp::LT:      single = (!v.is_null && !c.value.is_null && v.compare(c.value) < 0); break;
                case CondOp::LTE:     single = (!v.is_null && !c.value.is_null && v.compare(c.value) <= 0); break;
                case CondOp::GT:      single = (!v.is_null && !c.value.is_null && v.compare(c.value) > 0); break;
                case CondOp::GTE:     single = (!v.is_null && !c.value.is_null && v.compare(c.value) >= 0); break;
                case CondOp::BETWEEN:
                    single = (!v.is_null && !c.value.is_null && !c.value2.is_null &&
                              v.compare(c.value) >= 0 && v.compare(c.value2) <= 0);
                    break;
                case CondOp::LIKE:
                    single = (!v.is_null && match_like(v.to_string(), c.value.to_string()));
                    break;
            }
        }
        if (i == 0) acc = single;
        else if (c.connector == "OR") acc = acc || single;
        else acc = acc && single;
    }
    return acc;
}

QueryResult DatabaseEngine::exec_select(const ParsedStatement& stmt, bool explain_only) {
    auto start = std::chrono::high_resolution_clock::now();
    const TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    const TableSchema& schema = table->schema();

    // Validate WHERE columns
    for (size_t i = 0; i < stmt.where_conditions.size(); ++i) {
        if (schema.find_column(stmt.where_conditions[i].column) < 0) {
            return QueryResult::error("Unknown column '" + stmt.where_conditions[i].column +
                                      "' in WHERE clause.");
        }
    }

    QueryPlan plan;
    std::vector<uint64_t> candidates = fetch_candidates(*table, stmt.where_conditions, plan);

    if (explain_only) {
        plan.elapsed_ms = ms_since(start);
        QueryResult res;
        res.success = true;
        res.plan = plan;
        res.columns = {"Property", "Value"};
        std::ostringstream s_tot, s_scan, s_pct, s_ms;
        s_tot << plan.total_rows;
        s_scan << plan.rows_scanned;
        double pct = (plan.total_rows > 0)
            ? (100.0 * static_cast<double>(plan.rows_scanned) / static_cast<double>(plan.total_rows))
            : 0.0;
        s_pct << std::fixed << std::setprecision(2) << pct << "%";
        s_ms << std::fixed << std::setprecision(3) << plan.elapsed_ms << " ms";

        res.rows.push_back({"Operation", plan.operation});
        res.rows.push_back({"Table", plan.table_name});
        res.rows.push_back({"Index Used", plan.index_name});
        res.rows.push_back({"Filter", plan.filter_desc.empty() ? "(none)" : plan.filter_desc});
        res.rows.push_back({"Total Rows", s_tot.str()});
        res.rows.push_back({"Candidate Rows Scanned", s_scan.str() + " (" + s_pct.str() + ")"});
        res.rows.push_back({"Planner Time", s_ms.str()});
        res.message = "Query plan generated.";
        return res;
    }

    // Read & filter rows
    std::vector<Row> matched;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Row row;
        if (table->read_row_at(candidates[i], row)) {
            if (evaluate_conditions(schema, row, stmt.where_conditions)) {
                matched.push_back(row);
            }
        }
    }

    // Detect aggregate query
    bool has_agg = false;
    for (size_t i = 0; i < stmt.select_items.size(); ++i) {
        if (!stmt.select_items[i].agg_func.empty()) {
            has_agg = true;
            break;
        }
    }

    QueryResult res;
    res.success = true;

    if (has_agg) {
        std::vector<std::string> agg_row;
        for (size_t i = 0; i < stmt.select_items.size(); ++i) {
            const SelectItem& item = stmt.select_items[i];
            std::string col_label = item.alias.empty()
                ? (item.agg_func.empty() ? item.column : (item.agg_func + "(" + item.column + ")"))
                : item.alias;
            res.columns.push_back(col_label);

            if (item.agg_func == "COUNT") {
                if (item.column == "*") {
                    std::ostringstream oss; oss << matched.size();
                    agg_row.push_back(oss.str());
                } else {
                    int idx = schema.find_column(item.column);
                    if (idx < 0) return QueryResult::error("Unknown column '" + item.column + "'.");
                    size_t cnt = 0;
                    for (size_t r = 0; r < matched.size(); ++r) {
                        if (!matched[r].values[idx].is_null) ++cnt;
                    }
                    std::ostringstream oss; oss << cnt;
                    agg_row.push_back(oss.str());
                }
            } else if (item.agg_func == "SUM" || item.agg_func == "AVG") {
                int idx = schema.find_column(item.column);
                if (idx < 0) return QueryResult::error("Unknown column '" + item.column + "'.");
                double sum = 0.0;
                size_t cnt = 0;
                for (size_t r = 0; r < matched.size(); ++r) {
                    if (!matched[r].values[idx].is_null) {
                        sum += matched[r].values[idx].as_number();
                        ++cnt;
                    }
                }
                if (cnt == 0) {
                    agg_row.push_back("NULL");
                } else {
                    double out_v = (item.agg_func == "AVG") ? (sum / static_cast<double>(cnt)) : sum;
                    agg_row.push_back(Value::make_double(out_v).to_string());
                }
            } else if (item.agg_func == "MIN" || item.agg_func == "MAX") {
                int idx = schema.find_column(item.column);
                if (idx < 0) return QueryResult::error("Unknown column '" + item.column + "'.");
                bool found = false;
                Value best;
                for (size_t r = 0; r < matched.size(); ++r) {
                    const Value& v = matched[r].values[idx];
                    if (v.is_null) continue;
                    if (!found) { best = v; found = true; }
                    else if (item.agg_func == "MIN" && v.compare(best) < 0) best = v;
                    else if (item.agg_func == "MAX" && v.compare(best) > 0) best = v;
                }
                agg_row.push_back(found ? best.to_string() : "NULL");
            } else {
                int idx = schema.find_column(item.column);
                if (idx < 0) return QueryResult::error("Unknown column '" + item.column + "'.");
                agg_row.push_back(matched.empty() ? "NULL" : matched[0].values[idx].to_string());
            }
        }
        res.rows.push_back(agg_row);
    } else {
        // ORDER BY
        if (stmt.has_order_by) {
            int order_idx = schema.find_column(stmt.order_by_col);
            if (order_idx < 0) {
                return QueryResult::error("Unknown column '" + stmt.order_by_col + "' in ORDER BY.");
            }
            bool desc = stmt.order_desc;
            std::sort(matched.begin(), matched.end(), [order_idx, desc](const Row& a, const Row& b) {
                int cmp = a.values[order_idx].compare(b.values[order_idx]);
                return desc ? (cmp > 0) : (cmp < 0);
            });
        }

        // LIMIT
        size_t limit = stmt.has_limit ? std::min(stmt.limit_value, matched.size()) : matched.size();

        // Projection columns
        std::vector<int> proj_idx;
        for (size_t i = 0; i < stmt.select_items.size(); ++i) {
            const SelectItem& item = stmt.select_items[i];
            if (item.is_star) {
                for (size_t c = 0; c < schema.columns.size(); ++c) {
                    res.columns.push_back(schema.columns[c].name);
                    proj_idx.push_back(static_cast<int>(c));
                }
            } else {
                int idx = schema.find_column(item.column);
                if (idx < 0) {
                    return QueryResult::error("Unknown column '" + item.column + "'.");
                }
                res.columns.push_back(item.alias.empty() ? schema.columns[idx].name : item.alias);
                proj_idx.push_back(idx);
            }
        }

        res.rows.reserve(limit);
        for (size_t r = 0; r < limit; ++r) {
            std::vector<std::string> out_row;
            out_row.reserve(proj_idx.size());
            for (size_t c = 0; c < proj_idx.size(); ++c) {
                out_row.push_back(matched[r].values[proj_idx[c]].to_string());
            }
            res.rows.push_back(out_row);
        }
    }

    plan.rows_returned = res.rows.size();
    plan.elapsed_ms = ms_since(start);
    res.plan = plan;

    std::ostringstream oss;
    oss << res.rows.size() << " row(s) returned in "
        << std::fixed << std::setprecision(3) << plan.elapsed_ms << " ms ["
        << plan.operation << "]";
    res.message = oss.str();
    return res;
}

QueryResult DatabaseEngine::exec_update(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    const TableSchema& schema = table->schema();

    // Validate assignments
    std::vector<std::pair<int, Value> > updates;
    for (size_t i = 0; i < stmt.assignments.size(); ++i) {
        int col_idx = schema.find_column(stmt.assignments[i].column);
        if (col_idx < 0) {
            return QueryResult::error("Unknown column '" + stmt.assignments[i].column + "' in SET.");
        }
        Value v = stmt.assignments[i].value;
        std::string err;
        if (!coerce_value(schema.columns[col_idx].type, v, err)) {
            return QueryResult::error(err);
        }
        updates.push_back(std::make_pair(col_idx, v));
    }

    QueryPlan plan;
    std::vector<uint64_t> candidates = fetch_candidates(*table, stmt.where_conditions, plan);
    std::vector<std::pair<uint64_t, Row> > to_update;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Row row;
        if (table->read_row_at(candidates[i], row) &&
            evaluate_conditions(schema, row, stmt.where_conditions)) {
            to_update.push_back(std::make_pair(candidates[i], row));
        }
    }

    size_t updated = 0;
    for (size_t i = 0; i < to_update.size(); ++i) {
        std::vector<Value> new_vals = to_update[i].second.values;
        for (size_t u = 0; u < updates.size(); ++u) {
            new_vals[updates[u].first] = updates[u].second;
        }
        uint64_t new_off = 0;
        std::string err;
        if (!table->update_row_at(to_update[i].first, new_vals, new_off, err)) {
            return QueryResult::error(err);
        }
        ++updated;
    }

    plan.rows_returned = updated;
    plan.elapsed_ms = ms_since(start);
    std::ostringstream oss;
    oss << updated << " row(s) updated in '" << schema.name << "'.";
    QueryResult res = QueryResult::ok(oss.str(), updated);
    res.plan = plan;
    return res;
}

QueryResult DatabaseEngine::exec_delete(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    const TableSchema& schema = table->schema();

    QueryPlan plan;
    std::vector<uint64_t> candidates = fetch_candidates(*table, stmt.where_conditions, plan);
    std::vector<uint64_t> to_delete;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Row row;
        if (table->read_row_at(candidates[i], row) &&
            evaluate_conditions(schema, row, stmt.where_conditions)) {
            to_delete.push_back(candidates[i]);
        }
    }

    size_t deleted = 0;
    for (size_t i = 0; i < to_delete.size(); ++i) {
        std::string err;
        if (!table->delete_row_at(to_delete[i], err)) {
            return QueryResult::error(err);
        }
        ++deleted;
    }

    plan.rows_returned = deleted;
    plan.elapsed_ms = ms_since(start);
    std::ostringstream oss;
    oss << deleted << " row(s) deleted from '" << schema.name << "'.";
    QueryResult res = QueryResult::ok(oss.str(), deleted);
    res.plan = plan;
    return res;
}

QueryResult DatabaseEngine::exec_show_tables() {
    auto start = std::chrono::high_resolution_clock::now();
    QueryResult res;
    res.success = true;
    res.columns = {"Table", "Rows", "Columns", "Indexes", "Disk Size"};
    for (std::map<std::string, std::unique_ptr<TableStorage> >::const_iterator it = tables_.begin();
         it != tables_.end(); ++it) {
        const TableStorage& t = *it->second;
        std::ostringstream sr, sc, si, sb;
        sr << t.row_count();
        sc << t.schema().columns.size();
        si << t.list_indexes().size();
        uint64_t bytes = t.file_size_bytes();
        if (bytes >= 1024 * 1024) {
            sb << std::fixed << std::setprecision(2) << (bytes / (1024.0 * 1024.0)) << " MB";
        } else if (bytes >= 1024) {
            sb << std::fixed << std::setprecision(1) << (bytes / 1024.0) << " KB";
        } else {
            sb << bytes << " B";
        }
        res.rows.push_back({t.schema().name, sr.str(), sc.str(), si.str(), sb.str()});
    }
    res.plan.operation = "SHOW_TABLES";
    res.plan.elapsed_ms = ms_since(start);
    std::ostringstream oss;
    oss << res.rows.size() << " table(s).";
    res.message = oss.str();
    return res;
}

QueryResult DatabaseEngine::exec_show_indexes(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    QueryResult res;
    res.success = true;
    res.columns = {"Index", "Table", "Column", "Type", "Height", "Nodes", "Keys"};
    std::vector<IndexInfo> list = all_indexes();
    for (size_t i = 0; i < list.size(); ++i) {
        if (!stmt.table_name.empty() && to_lower(list[i].table_name) != to_lower(stmt.table_name)) {
            continue;
        }
        std::ostringstream sh, sn, sk;
        sh << list[i].height;
        sn << list[i].node_count;
        sk << list[i].key_count;
        res.rows.push_back({
            list[i].name,
            list[i].table_name,
            list[i].column_name,
            list[i].is_unique ? "B+TREE UNIQUE" : "B+TREE",
            sh.str(),
            sn.str(),
            sk.str()
        });
    }
    res.plan.operation = "SHOW_INDEXES";
    res.plan.elapsed_ms = ms_since(start);
    std::ostringstream oss;
    oss << res.rows.size() << " index(es).";
    res.message = oss.str();
    return res;
}

QueryResult DatabaseEngine::exec_describe(const ParsedStatement& stmt) {
    auto start = std::chrono::high_resolution_clock::now();
    const TableStorage* table = get_table(stmt.table_name);
    if (!table) {
        return QueryResult::error("Table '" + stmt.table_name + "' does not exist.");
    }
    QueryResult res;
    res.success = true;
    res.columns = {"Column", "Type", "Key", "B+ Tree Index"};
    const TableSchema& s = table->schema();
    for (size_t i = 0; i < s.columns.size(); ++i) {
        std::string idx_name = table->has_index_on(static_cast<int>(i))
            ? table->get_index_name(static_cast<int>(i)) : "-";
        res.rows.push_back({
            s.columns[i].name,
            column_type_to_string(s.columns[i].type),
            s.columns[i].is_primary_key ? "PRIMARY KEY" : "",
            idx_name
        });
    }
    res.plan.operation = "DESCRIBE";
    res.plan.table_name = s.name;
    res.plan.elapsed_ms = ms_since(start);
    res.message = "Schema for '" + s.name + "'.";
    return res;
}

QueryResult DatabaseEngine::seed_demo_data() {
    auto start = std::chrono::high_resolution_clock::now();

    if (!get_table("students")) {
        execute("CREATE TABLE students (id INT PRIMARY KEY, name TEXT, dept TEXT, year INT, cgpa DOUBLE);");
        execute("CREATE INDEX idx_students_year ON students (year);");
        execute(
            "INSERT INTO students (id, name, dept, year, cgpa) VALUES "
            "(101, 'Aarav Sharma', 'CSE', 3, 9.12),"
            "(104, 'Priya Nair', 'CSE', 4, 9.45),"
            "(107, 'Rohan Verma', 'ECE', 2, 8.34),"
            "(112, 'Sneha Reddy', 'CSE', 3, 9.28),"
            "(115, 'Kabir Patel', 'IT', 4, 8.76),"
            "(119, 'Ananya Iyer', 'AIDS', 2, 9.05),"
            "(123, 'Vikram Singh', 'MECH', 3, 7.92),"
            "(128, 'Meera Krishnan', 'CSE', 1, 8.88),"
            "(132, 'Aditya Rao', 'ECE', 4, 8.61),"
            "(136, 'Divya Menon', 'IT', 2, 8.95),"
            "(141, 'Siddharth Joshi', 'CSE', 3, 9.54),"
            "(145, 'Neha Gupta', 'AIDS', 4, 9.19),"
            "(149, 'Arjun Mehta', 'CSE', 1, 8.40),"
            "(153, 'Kavya Desai', 'ECE', 3, 8.73),"
            "(158, 'Rahul Kulkarni', 'IT', 4, 8.21),"
            "(162, 'Ishita Banerjee', 'CSE', 2, 9.37),"
            "(167, 'Pranav Chawla', 'MECH', 1, 7.65),"
            "(171, 'Riya Malhotra', 'AIDS', 3, 9.08),"
            "(176, 'Nikhil Bansal', 'CSE', 4, 8.84),"
            "(180, 'Tanvi Kapoor', 'IT', 2, 9.11),"
            "(184, 'Devansh Tiwari', 'ECE', 3, 8.47),"
            "(189, 'Sanya Arora', 'CSE', 4, 9.62),"
            "(193, 'Karthik Subramanian', 'AIDS', 1, 8.99),"
            "(198, 'Pooja Bhatia', 'CSE', 2, 8.66);"
        );
    }

    if (!get_table("orders")) {
        execute("CREATE TABLE orders (order_id INT PRIMARY KEY, customer TEXT, product TEXT, quantity INT, total DOUBLE);");
        execute("CREATE INDEX idx_orders_qty ON orders (quantity);");
        execute(
            "INSERT INTO orders (order_id, customer, product, quantity, total) VALUES "
            "(5001, 'Aarav Sharma', 'Mechanical Keyboard', 1, 4999.00),"
            "(5004, 'Priya Nair', '27-inch QHD Monitor', 1, 18999.50),"
            "(5009, 'Rohan Verma', 'USB-C Hub', 2, 2798.00),"
            "(5012, 'Sneha Reddy', 'NVMe SSD 1TB', 1, 6499.00),"
            "(5018, 'Kabir Patel', 'Laptop Stand', 3, 4197.00),"
            "(5023, 'Ananya Iyer', 'Wireless Mouse', 2, 3198.00),"
            "(5029, 'Vikram Singh', 'Ethernet Cable 5m', 5, 1495.00),"
            "(5034, 'Siddharth Joshi', 'Raspberry Pi 5', 1, 7299.00),"
            "(5040, 'Neha Gupta', 'Noise-Canceling Headset', 1, 8999.00),"
            "(5045, 'Ishita Banerjee', 'HDMI 2.1 Cable', 4, 2396.00);"
        );
    }

    QueryResult res = QueryResult::ok("Demo database seeded with 'students' (24 rows) and 'orders' (10 rows).");
    res.plan.operation = "SEED_DEMO";
    res.plan.elapsed_ms = ms_since(start);
    return res;
}

bool DatabaseEngine::export_sql_dump(const std::string& out_path, std::string& err) const {
    std::ofstream ofs(out_path.c_str(), std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) {
        err = "Failed to open SQL dump file for writing: " + out_path;
        return false;
    }

    ofs << "-- MiniDB SQL Export (MySQL & SQLite Compatible)\n";
    ofs << "-- Tables: " << tables_.size() << "\n\n";

    for (std::map<std::string, std::unique_ptr<TableStorage> >::const_iterator it = tables_.begin();
         it != tables_.end(); ++it) {
        const TableStorage& t = *it->second;
        const TableSchema& s = t.schema();
        ofs << "-- Table: " << s.name << "\n";
        ofs << s.to_ddl() << "\n";

        std::vector<IndexInfo> idxs = t.list_indexes();
        for (size_t i = 0; i < idxs.size(); ++i) {
            if (!idxs[i].is_unique) {
                ofs << "CREATE INDEX " << idxs[i].name
                    << " ON " << s.name << " (" << idxs[i].column_name << ");\n";
            }
        }

        const std::vector<uint64_t>& offs = t.all_offsets();
        for (size_t r = 0; r < offs.size(); ++r) {
            Row row;
            if (!t.read_row_at(offs[r], row)) continue;
            ofs << "INSERT INTO " << s.name << " VALUES (";
            for (size_t c = 0; c < row.values.size(); ++c) {
                if (c > 0) ofs << ", ";
                ofs << row.values[c].to_sql_literal();
            }
            ofs << ");\n";
        }
        ofs << "\n";
    }

    ofs.flush();
    return true;
}

BenchmarkResult DatabaseEngine::run_benchmark(size_t row_count, size_t lookup_queries, size_t range_queries) {
    BenchmarkResult br;
    br.row_count = row_count;
    br.lookup_queries = lookup_queries;
    br.range_queries = range_queries;

    if (row_count < 100) row_count = 100;
    const std::string bench_name = "__minidb_bench";
    std::string drop_sql = "DROP TABLE " + bench_name + ";";
    if (get_table(bench_name)) execute(drop_sql);

    TableSchema schema;
    schema.name = bench_name;
    schema.columns.push_back(ColumnDef("id", ColumnType::INT, true, true));
    schema.columns.push_back(ColumnDef("score", ColumnType::INT, false, false));
    schema.columns.push_back(ColumnDef("tag", ColumnType::TEXT, false, false));

    std::string path = data_dir_ + "/" + bench_name + ".mdb";
    std::unique_ptr<TableStorage> ts(new TableStorage(schema, path, btree_order_));
    std::string err;
    if (!ts->create_file(err)) return br;

    // 1. Bulk insert benchmark
    auto t0 = std::chrono::high_resolution_clock::now();
    for (size_t i = 1; i <= row_count; ++i) {
        std::vector<Value> vals(3);
        vals[0] = Value::make_int(static_cast<int64_t>(i));
        vals[1] = Value::make_int(static_cast<int64_t>((i * 37) % 1000));
        vals[2] = Value::make_text("row_item");
        uint64_t rid = 0;
        ts->insert_row(vals, rid, err);
    }
    ts->flush();
    br.insert_ms = ms_since(t0);

    const BPlusTree* pk_tree = ts->get_index(0);
    br.btree_height = pk_tree->height();
    br.btree_nodes = pk_tree->node_count();

    // Deterministic lookup keys spread across the entire table (especially tail)
    std::vector<int64_t> keys;
    keys.reserve(lookup_queries);
    unsigned int seed = 20261222u;
    for (size_t q = 0; q < lookup_queries; ++q) {
        seed = seed * 1664525u + 1013904223u;
        int64_t k = static_cast<int64_t>((seed % row_count) + 1);
        keys.push_back(k);
    }

    // 2. Full Table Scan point lookups
    const std::vector<uint64_t>& offs = ts->all_offsets();
    volatile size_t sink = 0;
    auto t1 = std::chrono::high_resolution_clock::now();
    for (size_t q = 0; q < lookup_queries; ++q) {
        int64_t target = keys[q];
        Row r;
        for (size_t i = 0; i < offs.size(); ++i) {
            if (ts->read_row_at(offs[i], r) && r.values[0].int_val == target) {
                sink += static_cast<size_t>(r.row_id);
                break;
            }
        }
    }
    br.full_scan_lookup_ms = ms_since(t1);

    // 3. B+ Tree Index Seek point lookups
    auto t2 = std::chrono::high_resolution_clock::now();
    for (size_t q = 0; q < lookup_queries; ++q) {
        std::vector<uint64_t> hit = pk_tree->search(keys[q]);
        if (!hit.empty()) {
            Row r;
            if (ts->read_row_at(hit[0], r)) {
                sink += static_cast<size_t>(r.row_id);
            }
        }
    }
    br.btree_lookup_ms = ms_since(t2);

    // 4. Range scan comparison (window of 100 keys)
    int64_t window = 100;
    std::vector<int64_t> range_starts;
    for (size_t q = 0; q < range_queries; ++q) {
        seed = seed * 1664525u + 1013904223u;
        int64_t lo = static_cast<int64_t>((seed % (row_count - window)) + 1);
        range_starts.push_back(lo);
    }

    auto t3 = std::chrono::high_resolution_clock::now();
    for (size_t q = 0; q < range_queries; ++q) {
        int64_t lo = range_starts[q];
        int64_t hi = lo + window;
        Row r;
        for (size_t i = 0; i < offs.size(); ++i) {
            if (ts->read_row_at(offs[i], r) && r.values[0].int_val >= lo && r.values[0].int_val <= hi) {
                sink += 1;
            }
        }
    }
    br.full_scan_range_ms = ms_since(t3);

    auto t4 = std::chrono::high_resolution_clock::now();
    for (size_t q = 0; q < range_queries; ++q) {
        int64_t lo = range_starts[q];
        int64_t hi = lo + window;
        std::vector<uint64_t> hits = pk_tree->range_search(true, lo, true, true, hi, true);
        Row r;
        for (size_t h = 0; h < hits.size(); ++h) {
            if (ts->read_row_at(hits[h], r)) {
                sink += 1;
            }
        }
    }
    br.btree_range_ms = ms_since(t4);
    (void)sink;

    br.lookup_speedup = (br.btree_lookup_ms > 0.001) ? (br.full_scan_lookup_ms / br.btree_lookup_ms) : 0.0;
    br.range_speedup = (br.btree_range_ms > 0.001) ? (br.full_scan_range_ms / br.btree_range_ms) : 0.0;

    // Clean up temporary benchmark table file
    ts.reset();
    delete_file(path);
    return br;
}

std::string DatabaseEngine::format_result_table(const QueryResult& res, size_t max_rows) {
    if (!res.success) {
        return "ERROR: " + res.message + "\n";
    }
    if (res.columns.empty()) {
        return res.message + "\n";
    }

    size_t ncols = res.columns.size();
    std::vector<size_t> widths(ncols, 0);
    for (size_t c = 0; c < ncols; ++c) {
        widths[c] = res.columns[c].size();
    }
    size_t show = std::min(res.rows.size(), max_rows);
    for (size_t r = 0; r < show; ++r) {
        for (size_t c = 0; c < ncols && c < res.rows[r].size(); ++c) {
            if (res.rows[r][c].size() > widths[c]) widths[c] = res.rows[r][c].size();
        }
    }
    for (size_t c = 0; c < ncols; ++c) {
        if (widths[c] > 32) widths[c] = 32;
    }

    auto make_sep = [&widths]() {
        std::string s = "+";
        for (size_t c = 0; c < widths.size(); ++c) {
            s += std::string(widths[c] + 2, '-') + "+";
        }
        return s;
    };

    std::ostringstream oss;
    std::string sep = make_sep();
    oss << sep << "\n|";
    for (size_t c = 0; c < ncols; ++c) {
        std::string val = res.columns[c];
        if (val.size() > widths[c]) val = val.substr(0, widths[c] - 2) + "..";
        oss << " " << std::left << std::setw(static_cast<int>(widths[c])) << val << " |";
    }
    oss << "\n" << sep << "\n";

    for (size_t r = 0; r < show; ++r) {
        oss << "|";
        for (size_t c = 0; c < ncols; ++c) {
            std::string val = (c < res.rows[r].size()) ? res.rows[r][c] : "";
            if (val.size() > widths[c]) val = val.substr(0, widths[c] - 2) + "..";
            oss << " " << std::left << std::setw(static_cast<int>(widths[c])) << val << " |";
        }
        oss << "\n";
    }
    oss << sep << "\n";
    if (res.rows.size() > show) {
        oss << "... (" << (res.rows.size() - show) << " more rows not shown)\n";
    }
    oss << res.message << "\n";
    return oss.str();
}

} // namespace minidb
