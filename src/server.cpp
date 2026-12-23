#include "server.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_t;
#define INVALID_SOCK INVALID_SOCKET
#define CLOSE_SOCK closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int socket_t;
#define INVALID_SOCK (-1)
#define CLOSE_SOCK close
#endif

namespace minidb {

HttpServer::HttpServer(DatabaseEngine& engine, const std::string& web_dir, int port)
    : engine_(engine), web_dir_(web_dir), port_(port), has_bench_(false) {}

std::string HttpServer::url_decode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size()) {
            std::string hex = in.substr(i + 1, 2);
            char ch = static_cast<char>(std::strtol(hex.c_str(), nullptr, 16));
            out.push_back(ch);
            i += 2;
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string HttpServer::get_query_param(const std::string& query, const std::string& key) {
    std::string needle = key + "=";
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        std::string pair = (amp == std::string::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        if (pair.compare(0, needle.size(), needle) == 0) {
            return url_decode(pair.substr(needle.size()));
        }
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return "";
}

std::string HttpServer::extract_json_string(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return "";
    pos = json.find('\"', pos + 1);
    if (pos == std::string::npos) return "";
    ++pos;

    std::string out;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '\\' && pos < json.size()) {
            char next = json[pos++];
            switch (next) {
                case '\"': out.push_back('\"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(next); break;
            }
        } else if (c == '\"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string HttpServer::build_result_json(const QueryResult& res) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3);
    oss << "{\"success\":" << (res.success ? "true" : "false")
        << ",\"message\":\"" << json_escape(res.message) << "\""
        << ",\"affectedRows\":" << res.affected_rows
        << ",\"columns\":[";
    for (size_t c = 0; c < res.columns.size(); ++c) {
        if (c > 0) oss << ",";
        oss << "\"" << json_escape(res.columns[c]) << "\"";
    }
    oss << "],\"rows\":[";
    size_t limit = std::min(res.rows.size(), static_cast<size_t>(250));
    for (size_t r = 0; r < limit; ++r) {
        if (r > 0) oss << ",";
        oss << "[";
        for (size_t c = 0; c < res.rows[r].size(); ++c) {
            if (c > 0) oss << ",";
            oss << "\"" << json_escape(res.rows[r][c]) << "\"";
        }
        oss << "]";
    }
    oss << "],\"truncated\":" << (res.rows.size() > limit ? "true" : "false")
        << ",\"totalResultRows\":" << res.rows.size()
        << ",\"plan\":{"
        << "\"operation\":\"" << json_escape(res.plan.operation) << "\","
        << "\"table\":\"" << json_escape(res.plan.table_name) << "\","
        << "\"index\":\"" << json_escape(res.plan.index_name) << "\","
        << "\"filter\":\"" << json_escape(res.plan.filter_desc) << "\","
        << "\"totalRows\":" << res.plan.total_rows << ","
        << "\"rowsScanned\":" << res.plan.rows_scanned << ","
        << "\"rowsReturned\":" << res.plan.rows_returned << ","
        << "\"elapsedMs\":" << res.plan.elapsed_ms
        << "}}";
    return oss.str();
}

std::string HttpServer::build_bench_json(const BenchmarkResult& b) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3);
    oss << "{\"rowCount\":" << b.row_count
        << ",\"lookupQueries\":" << b.lookup_queries
        << ",\"rangeQueries\":" << b.range_queries
        << ",\"insertMs\":" << b.insert_ms
        << ",\"fullScanLookupMs\":" << b.full_scan_lookup_ms
        << ",\"btreeLookupMs\":" << b.btree_lookup_ms
        << ",\"fullScanRangeMs\":" << b.full_scan_range_ms
        << ",\"btreeRangeMs\":" << b.btree_range_ms
        << ",\"lookupSpeedup\":" << b.lookup_speedup
        << ",\"rangeSpeedup\":" << b.range_speedup
        << ",\"btreeHeight\":" << b.btree_height
        << ",\"btreeNodes\":" << b.btree_nodes
        << "}";
    return oss.str();
}

HttpServer::HttpResponse HttpServer::serve_static_file(const std::string& rel_path, const std::string& content_type) {
    HttpResponse resp;
    std::string full = web_dir_ + "/" + rel_path;
    std::ifstream ifs(full.c_str(), std::ios::in | std::ios::binary);
    if (!ifs.is_open()) {
        resp.status_code = 404;
        resp.status_text = "Not Found";
        resp.content_type = "text/plain";
        resp.body = "File not found: " + rel_path;
        return resp;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    resp.status_code = 200;
    resp.status_text = "OK";
    resp.content_type = content_type;
    resp.body = oss.str();
    return resp;
}

HttpServer::HttpResponse HttpServer::handle_api_status() {
    HttpResponse resp{200, "OK", "application/json", ""};
    std::vector<std::string> tables = engine_.table_names();
    std::vector<IndexInfo> idxs = engine_.all_indexes();
    size_t rows = 0;
    for (size_t i = 0; i < tables.size(); ++i) {
        const TableStorage* t = engine_.get_table(tables[i]);
        if (t) rows += t->row_count();
    }
    std::ostringstream oss;
    oss << "{\"engine\":\"MiniDB\",\"version\":\"1.0\",\"standard\":\"C++11\","
        << "\"tableCount\":" << tables.size()
        << ",\"totalRows\":" << rows
        << ",\"indexCount\":" << idxs.size()
        << ",\"hasBench\":" << (has_bench_ ? "true" : "false")
        << "}";
    resp.body = oss.str();
    return resp;
}

HttpServer::HttpResponse HttpServer::handle_api_tables() {
    HttpResponse resp{200, "OK", "application/json", ""};
    std::vector<std::string> names = engine_.table_names();
    std::ostringstream oss;
    oss << "{\"tables\":[";
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) oss << ",";
        const TableStorage* t = engine_.get_table(names[i]);
        if (!t) continue;
        oss << "{\"name\":\"" << json_escape(t->schema().name) << "\""
            << ",\"rows\":" << t->row_count()
            << ",\"sizeBytes\":" << t->file_size_bytes()
            << ",\"ddl\":\"" << json_escape(t->schema().to_ddl()) << "\""
            << ",\"columns\":[";
        for (size_t c = 0; c < t->schema().columns.size(); ++c) {
            if (c > 0) oss << ",";
            const ColumnDef& col = t->schema().columns[c];
            oss << "{\"name\":\"" << json_escape(col.name) << "\""
                << ",\"type\":\"" << column_type_to_string(col.type) << "\""
                << ",\"primaryKey\":" << (col.is_primary_key ? "true" : "false")
                << ",\"indexed\":" << (t->has_index_on(static_cast<int>(c)) ? "true" : "false")
                << "}";
        }
        oss << "]}";
    }
    oss << "]}";
    resp.body = oss.str();
    return resp;
}

HttpServer::HttpResponse HttpServer::handle_api_query(const std::string& body) {
    std::string sql = extract_json_string(body, "sql");
    if (trim(sql).empty()) {
        return {400, "Bad Request", "application/json",
                "{\"success\":false,\"message\":\"Missing SQL query.\"}"};
    }
    QueryResult res = engine_.execute(sql);
    return {200, "OK", "application/json", build_result_json(res)};
}

HttpServer::HttpResponse HttpServer::handle_api_tree(const std::string& query) {
    std::string table_name = get_query_param(query, "table");
    std::string col_name = get_query_param(query, "col");
    std::vector<std::string> names = engine_.table_names();
    if (table_name.empty() && !names.empty()) table_name = names[0];

    const TableStorage* t = engine_.get_table(table_name);
    if (!t) {
        return {404, "Not Found", "application/json",
                "{\"success\":false,\"message\":\"Table not found.\"}"};
    }

    int col_idx = -1;
    if (!col_name.empty()) {
        col_idx = t->schema().find_column(col_name);
    } else if (t->schema().primary_key_index >= 0) {
        col_idx = t->schema().primary_key_index;
    }

    if (col_idx < 0 || !t->has_index_on(col_idx)) {
        return {404, "Not Found", "application/json",
                "{\"success\":false,\"message\":\"No B+ Tree index on selected column.\"}"};
    }

    // Build an order-6 visual snapshot for clear multi-level rendering when row count is moderate
    const BPlusTree* real_tree = t->get_index(col_idx);
    BPlusTree viz_tree(6, real_tree->is_unique());
    const std::vector<uint64_t>& offs = t->all_offsets();
    std::vector<int64_t> sample_keys;
    size_t cap = std::min(offs.size(), static_cast<size_t>(48));
    for (size_t i = 0; i < cap; ++i) {
        Row r;
        if (t->read_row_at(offs[i], r) && !r.values[col_idx].is_null &&
            r.values[col_idx].type == ColumnType::INT) {
            viz_tree.insert(r.values[col_idx].int_val, offs[i]);
            sample_keys.push_back(r.values[col_idx].int_val);
        }
    }

    std::ostringstream keys_json;
    keys_json << "[";
    for (size_t i = 0; i < sample_keys.size(); ++i) {
        if (i > 0) keys_json << ",";
        keys_json << sample_keys[i];
    }
    keys_json << "]";

    std::ostringstream oss;
    oss << "{\"success\":true"
        << ",\"table\":\"" << json_escape(t->schema().name) << "\""
        << ",\"column\":\"" << json_escape(t->schema().columns[col_idx].name) << "\""
        << ",\"indexName\":\"" << json_escape(t->get_index_name(col_idx)) << "\""
        << ",\"realStats\":{\"order\":" << real_tree->order()
        << ",\"height\":" << real_tree->height()
        << ",\"nodes\":" << real_tree->node_count()
        << ",\"keys\":" << real_tree->key_count() << "}"
        << ",\"keys\":" << keys_json.str()
        << ",\"svg\":\"" << json_escape(viz_tree.to_svg(10, 4)) << "\""
        << "}";
    return {200, "OK", "application/json", oss.str()};
}

HttpServer::HttpResponse HttpServer::handle_api_disk(const std::string& query) {
    std::string table_name = get_query_param(query, "table");
    std::vector<std::string> names = engine_.table_names();
    if (table_name.empty() && !names.empty()) table_name = names[0];

    const TableStorage* t = engine_.get_table(table_name);
    if (!t) {
        return {404, "Not Found", "application/json",
                "{\"success\":false,\"message\":\"Table not found.\"}"};
    }

    std::vector<DiskSlotInfo> slots = t->inspect_disk_slots(160);
    size_t active_count = 0;
    size_t tombstone_count = 0;
    uint64_t active_bytes = 0;
    uint64_t wasted_bytes = 0;
    for (size_t i = 0; i < slots.size(); ++i) {
        uint64_t total_slot = 17 + static_cast<uint64_t>(slots[i].slot_capacity);
        if (slots[i].alive) {
            ++active_count;
            active_bytes += total_slot;
            wasted_bytes += static_cast<uint64_t>(slots[i].slot_capacity - slots[i].payload_len);
        } else {
            ++tombstone_count;
            wasted_bytes += total_slot;
        }
    }

    std::ostringstream oss;
    oss << "{\"success\":true"
        << ",\"table\":\"" << json_escape(t->schema().name) << "\""
        << ",\"filePath\":\"" << json_escape(t->file_path()) << "\""
        << ",\"magic\":\"MNDB\""
        << ",\"version\":1"
        << ",\"headerBytes\":" << t->header_size_bytes()
        << ",\"fileSizeBytes\":" << t->file_size_bytes()
        << ",\"activeSlots\":" << active_count
        << ",\"tombstoneSlots\":" << tombstone_count
        << ",\"activeBytes\":" << active_bytes
        << ",\"wastedBytes\":" << wasted_bytes
        << ",\"slots\":[";
    for (size_t i = 0; i < slots.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"offset\":" << slots[i].offset
            << ",\"alive\":" << (slots[i].alive ? "true" : "false")
            << ",\"slotCapacity\":" << slots[i].slot_capacity
            << ",\"payloadLen\":" << slots[i].payload_len
            << ",\"rowId\":" << slots[i].row_id
            << ",\"preview\":\"" << json_escape(slots[i].preview) << "\""
            << "}";
    }
    oss << "]}";
    return {200, "OK", "application/json", oss.str()};
}

HttpServer::HttpResponse HttpServer::handle_api_benchmark(const std::string& query) {
    std::string rows_str = get_query_param(query, "rows");
    size_t rows = 20000;
    if (!rows_str.empty()) {
        long long parsed = std::strtoll(rows_str.c_str(), nullptr, 10);
        if (parsed >= 100 && parsed <= 200000) rows = static_cast<size_t>(parsed);
    }
    last_bench_ = engine_.run_benchmark(rows, 500, 100);
    has_bench_ = true;
    return {200, "OK", "application/json", build_bench_json(last_bench_)};
}

HttpServer::HttpResponse HttpServer::handle_api_seed() {
    QueryResult res = engine_.seed_demo_data();
    return {200, "OK", "application/json", build_result_json(res)};
}

HttpServer::HttpResponse HttpServer::handle_request(const HttpRequest& req) {
    if (req.method == "OPTIONS") {
        return {204, "No Content", "text/plain", ""};
    }
    if (req.method == "GET" && (req.path == "/" || req.path == "/index.html")) {
        return serve_static_file("index.html", "text/html; charset=utf-8");
    }
    if (req.method == "GET" && req.path == "/style.css") {
        return serve_static_file("style.css", "text/css; charset=utf-8");
    }
    if (req.method == "GET" && req.path == "/app.js") {
        return serve_static_file("app.js", "application/javascript; charset=utf-8");
    }
    if (req.method == "GET" && req.path == "/api/status") {
        return handle_api_status();
    }
    if (req.method == "GET" && req.path == "/api/tables") {
        return handle_api_tables();
    }
    if (req.method == "POST" && req.path == "/api/query") {
        return handle_api_query(req.body);
    }
    if (req.method == "GET" && req.path == "/api/tree") {
        return handle_api_tree(req.query);
    }
    if (req.method == "GET" && req.path == "/api/disk") {
        return handle_api_disk(req.query);
    }
    if (req.method == "GET" && req.path == "/api/benchmark") {
        return handle_api_benchmark(req.query);
    }
    if (req.method == "POST" && req.path == "/api/seed") {
        return handle_api_seed();
    }
    return {404, "Not Found", "application/json",
            "{\"success\":false,\"message\":\"Endpoint not found.\"}"};
}

bool HttpServer::run(std::string& err) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        err = "WSAStartup failed.";
        return false;
    }
#endif

    socket_t server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == INVALID_SOCK) {
        err = "Failed to create TCP socket.";
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<unsigned short>(port_));

    if (bind(server_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        err = "Failed to bind port (it may already be in use).";
        CLOSE_SOCK(server_fd);
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    if (listen(server_fd, 16) != 0) {
        err = "Failed to listen on socket.";
        CLOSE_SOCK(server_fd);
#ifdef _WIN32
        WSACleanup();
#endif
        return false;
    }

    std::cout << "MiniDB Web Studio running at http://127.0.0.1:" << port_ << "/\n"
              << "Press Ctrl+C to stop.\n" << std::flush;

    while (true) {
        sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);
        socket_t client_fd = accept(server_fd, reinterpret_cast<sockaddr*>(&client_addr), &client_len);
        if (client_fd == INVALID_SOCK) continue;

        // Read HTTP request headers + body
        std::string raw;
        char buf[4096];
        size_t header_end = std::string::npos;
        size_t content_length = 0;

        while (raw.size() < 256 * 1024) {
            int n = recv(client_fd, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.append(buf, n);
            if (header_end == std::string::npos) {
                header_end = raw.find("\r\n\r\n");
                if (header_end != std::string::npos) {
                    std::string headers_lower = to_lower(raw.substr(0, header_end));
                    size_t cl_pos = headers_lower.find("content-length:");
                    if (cl_pos != std::string::npos) {
                        size_t line_end = headers_lower.find("\r\n", cl_pos);
                        std::string cl_val = trim(headers_lower.substr(cl_pos + 15, line_end - (cl_pos + 15)));
                        content_length = static_cast<size_t>(std::strtoul(cl_val.c_str(), nullptr, 10));
                    }
                }
            }
            if (header_end != std::string::npos && raw.size() >= header_end + 4 + content_length) {
                break;
            }
        }

        if (header_end != std::string::npos) {
            HttpRequest req;
            std::istringstream iss(raw.substr(0, raw.find("\r\n")));
            std::string target;
            iss >> req.method >> target;
            size_t qpos = target.find('?');
            if (qpos != std::string::npos) {
                req.path = target.substr(0, qpos);
                req.query = target.substr(qpos + 1);
            } else {
                req.path = target;
            }
            req.body = raw.substr(header_end + 4);

            HttpResponse resp = handle_request(req);
            std::ostringstream out;
            out << "HTTP/1.1 " << resp.status_code << " " << resp.status_text << "\r\n"
                << "Content-Type: " << resp.content_type << "\r\n"
                << "Content-Length: " << resp.body.size() << "\r\n"
                << "Connection: close\r\n"
                << "Access-Control-Allow-Origin: *\r\n"
                << "Access-Control-Allow-Headers: Content-Type\r\n"
                << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                << "\r\n"
                << resp.body;

            std::string resp_str = out.str();
            size_t sent = 0;
            while (sent < resp_str.size()) {
                int s = send(client_fd, resp_str.data() + sent,
                             static_cast<int>(resp_str.size() - sent), 0);
                if (s <= 0) break;
                sent += static_cast<size_t>(s);
            }
        }

        CLOSE_SOCK(client_fd);
    }

    CLOSE_SOCK(server_fd);
#ifdef _WIN32
    WSACleanup();
#endif
    return true;
}

} // namespace minidb
