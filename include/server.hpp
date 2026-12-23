#ifndef MINIDB_SERVER_HPP
#define MINIDB_SERVER_HPP

#include "engine.hpp"
#include <string>

namespace minidb {

// Lightweight zero-dependency single-threaded HTTP/1.1 server
// (Winsock2 on Windows, POSIX sockets on Linux/macOS) that serves
// the HTML5/CSS3 MiniDB Web Studio and a JSON REST API.
class HttpServer {
public:
    HttpServer(DatabaseEngine& engine, const std::string& web_dir = "web", int port = 8080);
    bool run(std::string& err);

private:
    DatabaseEngine& engine_;
    std::string web_dir_;
    int port_;
    BenchmarkResult last_bench_;
    bool has_bench_;

    struct HttpRequest {
        std::string method;
        std::string path;
        std::string query;
        std::string body;
    };

    struct HttpResponse {
        int status_code;
        std::string status_text;
        std::string content_type;
        std::string body;
    };

    HttpResponse handle_request(const HttpRequest& req);
    HttpResponse handle_api_status();
    HttpResponse handle_api_tables();
    HttpResponse handle_api_query(const std::string& body);
    HttpResponse handle_api_tree(const std::string& query);
    HttpResponse handle_api_disk(const std::string& query);
    HttpResponse handle_api_benchmark(const std::string& query);
    HttpResponse handle_api_seed();
    HttpResponse serve_static_file(const std::string& rel_path, const std::string& content_type);

    static std::string get_query_param(const std::string& query, const std::string& key);
    static std::string url_decode(const std::string& in);
    static std::string extract_json_string(const std::string& json, const std::string& key);
    static std::string build_result_json(const QueryResult& res);
    static std::string build_bench_json(const BenchmarkResult& b);
};

} // namespace minidb

#endif // MINIDB_SERVER_HPP
