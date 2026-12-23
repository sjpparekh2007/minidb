#ifndef MINIDB_TYPES_HPP
#define MINIDB_TYPES_HPP

#include <cstdint>
#include <string>
#include <vector>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cctype>

namespace minidb {

enum class ColumnType : uint8_t {
    INT = 1,
    DOUBLE = 2,
    TEXT = 3
};

inline std::string column_type_to_string(ColumnType t) {
    switch (t) {
        case ColumnType::INT:    return "INT";
        case ColumnType::DOUBLE: return "DOUBLE";
        case ColumnType::TEXT:   return "TEXT";
    }
    return "UNKNOWN";
}

inline std::string to_upper(const std::string& s) {
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[i])));
    }
    return out;
}

inline std::string to_lower(const std::string& s) {
    std::string out = s;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(out[i])));
    }
    return out;
}

inline std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

inline std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    std::ostringstream oss;
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c);
                    out += oss.str();
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

inline std::string html_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); ++i) {
        switch (s[i]) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '\"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default:   out.push_back(s[i]);
        }
    }
    return out;
}

struct Value {
    ColumnType type;
    bool is_null;
    int64_t int_val;
    double double_val;
    std::string text_val;

    Value() : type(ColumnType::INT), is_null(true), int_val(0), double_val(0.0) {}

    static Value make_null(ColumnType t = ColumnType::INT) {
        Value v;
        v.type = t;
        v.is_null = true;
        return v;
    }

    static Value make_int(int64_t x) {
        Value v;
        v.type = ColumnType::INT;
        v.is_null = false;
        v.int_val = x;
        v.double_val = static_cast<double>(x);
        return v;
    }

    static Value make_double(double x) {
        Value v;
        v.type = ColumnType::DOUBLE;
        v.is_null = false;
        v.double_val = x;
        v.int_val = static_cast<int64_t>(x);
        return v;
    }

    static Value make_text(const std::string& s) {
        Value v;
        v.type = ColumnType::TEXT;
        v.is_null = false;
        v.text_val = s;
        return v;
    }

    double as_number() const {
        if (type == ColumnType::INT) return static_cast<double>(int_val);
        if (type == ColumnType::DOUBLE) return double_val;
        return 0.0;
    }

    std::string to_string() const {
        if (is_null) return "NULL";
        std::ostringstream oss;
        switch (type) {
            case ColumnType::INT:
                oss << int_val;
                return oss.str();
            case ColumnType::DOUBLE: {
                oss << std::fixed << std::setprecision(4) << double_val;
                std::string s = oss.str();
                size_t dot = s.find('.');
                if (dot != std::string::npos) {
                    while (s.size() > dot + 2 && s.back() == '0') s.pop_back();
                }
                return s;
            }
            case ColumnType::TEXT:
                return text_val;
        }
        return "";
    }

    std::string to_sql_literal() const {
        if (is_null) return "NULL";
        if (type == ColumnType::TEXT) {
            std::string esc;
            esc.reserve(text_val.size() + 2);
            esc.push_back('\'');
            for (size_t i = 0; i < text_val.size(); ++i) {
                if (text_val[i] == '\'') esc += "''";
                else esc.push_back(text_val[i]);
            }
            esc.push_back('\'');
            return esc;
        }
        return to_string();
    }

    // Returns -1 if *this < other, 0 if equal, +1 if *this > other
    int compare(const Value& other) const {
        if (is_null && other.is_null) return 0;
        if (is_null) return -1;
        if (other.is_null) return 1;

        if (type == ColumnType::INT && other.type == ColumnType::INT) {
            if (int_val < other.int_val) return -1;
            if (int_val > other.int_val) return 1;
            return 0;
        }
        if ((type == ColumnType::INT || type == ColumnType::DOUBLE) &&
            (other.type == ColumnType::INT || other.type == ColumnType::DOUBLE)) {
            double a = as_number();
            double b = other.as_number();
            if (a < b) return -1;
            if (a > b) return 1;
            return 0;
        }
        std::string a = (type == ColumnType::TEXT) ? text_val : to_string();
        std::string b = (other.type == ColumnType::TEXT) ? other.text_val : other.to_string();
        if (a < b) return -1;
        if (a > b) return 1;
        return 0;
    }
};

struct ColumnDef {
    std::string name;
    ColumnType type;
    bool is_primary_key;
    bool is_indexed;

    ColumnDef() : type(ColumnType::INT), is_primary_key(false), is_indexed(false) {}
    ColumnDef(const std::string& n, ColumnType t, bool pk = false, bool idx = false)
        : name(n), type(t), is_primary_key(pk), is_indexed(idx || pk) {}
};

struct TableSchema {
    std::string name;
    std::vector<ColumnDef> columns;
    int primary_key_index; // -1 if none

    TableSchema() : primary_key_index(-1) {}

    int find_column(const std::string& col_name) const {
        std::string target = to_lower(col_name);
        for (size_t i = 0; i < columns.size(); ++i) {
            if (to_lower(columns[i].name) == target) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    std::string to_ddl() const {
        std::ostringstream oss;
        oss << "CREATE TABLE " << name << " (";
        for (size_t i = 0; i < columns.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << columns[i].name << " " << column_type_to_string(columns[i].type);
            if (columns[i].is_primary_key) oss << " PRIMARY KEY";
        }
        oss << ");";
        return oss.str();
    }
};

struct Row {
    uint64_t row_id;
    std::vector<Value> values;
    Row() : row_id(0) {}
};

struct IndexInfo {
    std::string name;
    std::string table_name;
    std::string column_name;
    bool is_unique;
    size_t key_count;
    size_t height;
    size_t node_count;
    int order;
};

struct QueryPlan {
    std::string operation;   // INDEX_SEEK, INDEX_RANGE_SCAN, FULL_TABLE_SCAN, etc.
    std::string table_name;
    std::string index_name;
    std::string filter_desc;
    size_t total_rows;
    size_t rows_scanned;
    size_t rows_returned;
    double elapsed_ms;

    QueryPlan() : total_rows(0), rows_scanned(0), rows_returned(0), elapsed_ms(0.0) {}
};

struct QueryResult {
    bool success;
    std::string message;
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
    size_t affected_rows;
    QueryPlan plan;

    QueryResult() : success(true), affected_rows(0) {}

    static QueryResult ok(const std::string& msg, size_t affected = 0) {
        QueryResult r;
        r.success = true;
        r.message = msg;
        r.affected_rows = affected;
        return r;
    }

    static QueryResult error(const std::string& msg) {
        QueryResult r;
        r.success = false;
        r.message = msg;
        return r;
    }
};

struct BenchmarkResult {
    size_t row_count;
    size_t lookup_queries;
    size_t range_queries;
    double insert_ms;
    double full_scan_lookup_ms;
    double btree_lookup_ms;
    double full_scan_range_ms;
    double btree_range_ms;
    double lookup_speedup;
    double range_speedup;
    size_t btree_height;
    size_t btree_nodes;

    BenchmarkResult()
        : row_count(0), lookup_queries(0), range_queries(0),
          insert_ms(0), full_scan_lookup_ms(0), btree_lookup_ms(0),
          full_scan_range_ms(0), btree_range_ms(0),
          lookup_speedup(0), range_speedup(0),
          btree_height(0), btree_nodes(0) {}
};

} // namespace minidb

#endif // MINIDB_TYPES_HPP
