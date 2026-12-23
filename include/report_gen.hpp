#ifndef MINIDB_REPORT_GEN_HPP
#define MINIDB_REPORT_GEN_HPP

#include "engine.hpp"
#include <string>

namespace minidb {

// Generates a self-contained HTML5 + CSS3 visual dashboard report
// (inline SVG B+ Tree diagram, schema explorer, sample rows, and benchmark bars)
// requiring zero external files or JavaScript.
class ReportGenerator {
public:
    static bool generate(
        const DatabaseEngine& engine,
        const BenchmarkResult& bench,
        const std::string& output_path,
        std::string& err);
};

} // namespace minidb

#endif // MINIDB_REPORT_GEN_HPP
