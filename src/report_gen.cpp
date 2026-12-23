#include "report_gen.hpp"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace minidb {

bool ReportGenerator::generate(
    const DatabaseEngine& engine,
    const BenchmarkResult& bench,
    const std::string& output_path,
    std::string& err) {

    std::ofstream ofs(output_path.c_str(), std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) {
        err = "Failed to write HTML report to: " + output_path;
        return false;
    }

    std::vector<std::string> tables = engine.table_names();
    std::vector<IndexInfo> indexes = engine.all_indexes();
    size_t total_rows = 0;
    for (size_t i = 0; i < tables.size(); ++i) {
        const TableStorage* t = engine.get_table(tables[i]);
        if (t) total_rows += t->row_count();
    }

    // Build a small-order visual B+ Tree from the first indexed table for crystal-clear diagram
    std::string tree_svg;
    std::string tree_title = "students.id (Order 6 Visual Snapshot)";
    if (!tables.empty()) {
        const TableStorage* first_t = engine.get_table(tables[0]);
        if (first_t && first_t->schema().primary_key_index >= 0) {
            int pk = first_t->schema().primary_key_index;
            tree_title = first_t->schema().name + "." + first_t->schema().columns[pk].name +
                         " — Order-6 B+ Tree Snapshot";
            BPlusTree viz_tree(6, true);
            const std::vector<uint64_t>& offs = first_t->all_offsets();
            size_t cap = std::min(offs.size(), static_cast<size_t>(40));
            for (size_t i = 0; i < cap; ++i) {
                Row r;
                if (first_t->read_row_at(offs[i], r) && !r.values[pk].is_null &&
                    r.values[pk].type == ColumnType::INT) {
                    viz_tree.insert(r.values[pk].int_val, offs[i]);
                }
            }
            tree_svg = viz_tree.to_svg(10, 4);
        }
    }

    double lookup_max = std::max(bench.full_scan_lookup_ms, bench.btree_lookup_ms);
    if (lookup_max <= 0.0) lookup_max = 1.0;
    double lookup_full_pct = (bench.full_scan_lookup_ms / lookup_max) * 100.0;
    double lookup_idx_pct = std::max(2.0, (bench.btree_lookup_ms / lookup_max) * 100.0);

    double range_max = std::max(bench.full_scan_range_ms, bench.btree_range_ms);
    if (range_max <= 0.0) range_max = 1.0;
    double range_full_pct = (bench.full_scan_range_ms / range_max) * 100.0;
    double range_idx_pct = std::max(2.0, (bench.btree_range_ms / range_max) * 100.0);

    ofs << "<!DOCTYPE html>\n"
        << "<html lang=\"en\">\n<head>\n"
        << "  <meta charset=\"UTF-8\">\n"
        << "  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
        << "  <title>MiniDB — Engine Architecture &amp; Benchmark Report</title>\n"
        << "  <style>\n"
        << "    :root {\n"
        << "      --bg: #0b1120; --surface: #111827; --card: #162033; --border: #25334d;\n"
        << "      --text: #e2e8f0; --muted: #94a3b8; --accent: #38bdf8; --green: #34d399; --amber: #fbbf24;\n"
        << "    }\n"
        << "    * { box-sizing: border-box; margin: 0; padding: 0; }\n"
        << "    body { font-family: 'Segoe UI', system-ui, -apple-system, sans-serif; background: radial-gradient(circle at top right, #162447 0%, var(--bg) 48%); color: var(--text); line-height: 1.55; padding: 2rem 1.25rem 4rem; }\n"
        << "    .wrap { max-width: 1120px; margin: 0 auto; }\n"
        << "    header { display: flex; flex-wrap: wrap; justify-content: space-between; align-items: flex-end; gap: 1rem; border-bottom: 1px solid var(--border); padding-bottom: 1.5rem; margin-bottom: 1.75rem; }\n"
        << "    .brand { display: flex; align-items: center; gap: 0.75rem; }\n"
        << "    .logo { width: 42px; height: 42px; border-radius: 10px; background: linear-gradient(135deg, #0ea5e9, #10b981); display: grid; place-items: center; font-weight: 800; color: #0b1120; font-size: 1.1rem; letter-spacing: -0.04em; }\n"
        << "    h1 { font-size: 1.65rem; letter-spacing: -0.02em; }\n"
        << "    .subtitle { color: var(--muted); font-size: 0.92rem; }\n"
        << "    .badges { display: flex; flex-wrap: wrap; gap: 0.45rem; }\n"
        << "    .badge { font-size: 0.75rem; font-weight: 600; padding: 0.25rem 0.65rem; border-radius: 999px; background: rgba(56,189,248,0.12); border: 1px solid rgba(56,189,248,0.35); color: #7dd3fc; }\n"
        << "    .badge.green { background: rgba(52,211,153,0.12); border-color: rgba(52,211,153,0.35); color: #6ee7b7; }\n"
        << "    .kpis { display: grid; grid-template-columns: repeat(auto-fit, minmax(210px, 1fr)); gap: 1rem; margin-bottom: 1.75rem; }\n"
        << "    .kpi { background: var(--card); border: 1px solid var(--border); border-radius: 12px; padding: 1.1rem 1.2rem; }\n"
        << "    .kpi-label { font-size: 0.75rem; text-transform: uppercase; letter-spacing: 0.06em; color: var(--muted); }\n"
        << "    .kpi-value { font-size: 1.65rem; font-weight: 700; margin-top: 0.25rem; color: var(--text); }\n"
        << "    .kpi-value.accent { color: var(--accent); }\n"
        << "    .kpi-value.green { color: var(--green); }\n"
        << "    .kpi-sub { font-size: 0.8rem; color: var(--muted); margin-top: 0.2rem; }\n"
        << "    section { background: var(--surface); border: 1px solid var(--border); border-radius: 14px; padding: 1.4rem; margin-bottom: 1.5rem; }\n"
        << "    h2 { font-size: 1.12rem; margin-bottom: 0.25rem; display: flex; align-items: center; gap: 0.5rem; }\n"
        << "    .sec-desc { color: var(--muted); font-size: 0.86rem; margin-bottom: 1.1rem; }\n"
        << "    .bench-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 1.25rem; }\n"
        << "    .bench-card { background: var(--card); border: 1px solid var(--border); border-radius: 10px; padding: 1.1rem; }\n"
        << "    .bench-card h3 { font-size: 0.94rem; margin-bottom: 0.85rem; }\n"
        << "    .bar-row { margin-bottom: 0.8rem; }\n"
        << "    .bar-meta { display: flex; justify-content: space-between; font-size: 0.82rem; margin-bottom: 0.3rem; color: #cbd5e1; }\n"
        << "    .bar-track { height: 14px; background: #0f172a; border-radius: 999px; overflow: hidden; border: 1px solid #1e293b; }\n"
        << "    .bar-fill { height: 100%; border-radius: 999px; }\n"
        << "    .bar-scan { background: linear-gradient(90deg, #f97316, #fb7185); }\n"
        << "    .bar-idx { background: linear-gradient(90deg, #06b6d4, #34d399); }\n"
        << "    .speedup { display: inline-block; margin-top: 0.3rem; font-size: 0.8rem; font-weight: 700; color: var(--green); }\n"
        << "    .svg-box { background: #0f172a; border: 1px solid #1e293b; border-radius: 10px; padding: 0.75rem; overflow-x: auto; }\n"
        << "    .btree-svg { width: 100%; height: auto; min-width: 680px; display: block; }\n"
        << "    .legend { display: flex; gap: 1.2rem; flex-wrap: wrap; font-size: 0.78rem; color: var(--muted); margin-top: 0.7rem; }\n"
        << "    .dot { display: inline-block; width: 10px; height: 10px; border-radius: 3px; margin-right: 0.35rem; vertical-align: middle; }\n"
        << "    table { width: 100%; border-collapse: collapse; font-size: 0.85rem; margin-top: 0.5rem; }\n"
        << "    th, td { text-align: left; padding: 0.55rem 0.7rem; border-bottom: 1px solid #1f2b42; }\n"
        << "    th { color: #93c5fd; font-weight: 600; font-size: 0.78rem; text-transform: uppercase; letter-spacing: 0.04em; background: #131e31; }\n"
        << "    tr:hover td { background: rgba(56,189,248,0.04); }\n"
        << "    .mono { font-family: Consolas, 'Cascadia Code', monospace; font-size: 0.82rem; }\n"
        << "    .ddl { background: #0f172a; border: 1px solid #1e293b; border-radius: 8px; padding: 0.6rem 0.85rem; color: #7dd3fc; margin-bottom: 0.8rem; overflow-x: auto; }\n"
        << "    .table-wrap { overflow-x: auto; }\n"
        << "    footer { text-align: center; color: var(--muted); font-size: 0.8rem; margin-top: 2rem; }\n"
        << "  </style>\n"
        << "</head>\n<body>\n<div class=\"wrap\">\n";

    ofs << "  <header>\n"
        << "    <div>\n"
        << "      <div class=\"brand\"><div class=\"logo\">DB</div><div><h1>MiniDB Engine Report</h1>"
        << "<div class=\"subtitle\">Custom Relational Database Engine built from scratch in C++11</div></div></div>\n"
        << "    </div>\n"
        << "    <div class=\"badges\">\n"
        << "      <span class=\"badge\">C++11</span>\n"
        << "      <span class=\"badge\">B+ Tree Index</span>\n"
        << "      <span class=\"badge\">Binary Storage</span>\n"
        << "      <span class=\"badge green\">Zero External Deps</span>\n"
        << "    </div>\n"
        << "  </header>\n";

    // KPI Cards
    ofs << "  <div class=\"kpis\">\n";
    ofs << "    <div class=\"kpi\"><div class=\"kpi-label\">Point Lookup Speedup</div>"
        << "<div class=\"kpi-value green\">" << std::fixed << std::setprecision(1) << bench.lookup_speedup << "x</div>"
        << "<div class=\"kpi-sub\">B+ Tree Seek vs Full Scan</div></div>\n";
    ofs << "    <div class=\"kpi\"><div class=\"kpi-label\">Range Scan Speedup</div>"
        << "<div class=\"kpi-value accent\">" << std::fixed << std::setprecision(1) << bench.range_speedup << "x</div>"
        << "<div class=\"kpi-sub\">Leaf Linked-List Traversal</div></div>\n";
    ofs << "    <div class=\"kpi\"><div class=\"kpi-label\">Benchmark Dataset</div>"
        << "<div class=\"kpi-value\">" << bench.row_count << " rows</div>"
        << "<div class=\"kpi-sub\">B+ Tree Height: " << bench.btree_height
        << " (" << bench.btree_nodes << " nodes)</div></div>\n";
    ofs << "    <div class=\"kpi\"><div class=\"kpi-label\">Catalog Snapshot</div>"
        << "<div class=\"kpi-value\">" << tables.size() << " tables</div>"
        << "<div class=\"kpi-sub\">" << total_rows << " rows &middot; " << indexes.size() << " B+ Tree indexes</div></div>\n";
    ofs << "  </div>\n";

    // Benchmark Section
    ofs << "  <section>\n"
        << "    <h2>Performance Benchmark: Full Table Scan vs. B+ Tree Index</h2>\n"
        << "    <p class=\"sec-desc\">Measured directly on disk-backed <code>.mdb</code> binary storage ("
        << bench.row_count << " rows inserted in " << std::fixed << std::setprecision(1) << bench.insert_ms << " ms).</p>\n"
        << "    <div class=\"bench-grid\">\n";

    ofs << "      <div class=\"bench-card\">\n"
        << "        <h3>" << bench.lookup_queries << " Random Point Lookups (WHERE id = ?)</h3>\n"
        << "        <div class=\"bar-row\"><div class=\"bar-meta\"><span>Full Table Scan O(N)</span><span class=\"mono\">"
        << std::fixed << std::setprecision(2) << bench.full_scan_lookup_ms << " ms</span></div>"
        << "<div class=\"bar-track\"><div class=\"bar-fill bar-scan\" style=\"width:" << lookup_full_pct << "%\"></div></div></div>\n"
        << "        <div class=\"bar-row\"><div class=\"bar-meta\"><span>B+ Tree Index Seek O(log N)</span><span class=\"mono\">"
        << std::fixed << std::setprecision(2) << bench.btree_lookup_ms << " ms</span></div>"
        << "<div class=\"bar-track\"><div class=\"bar-fill bar-idx\" style=\"width:" << lookup_idx_pct << "%\"></div></div></div>\n"
        << "        <div class=\"speedup\">&#9889; " << std::fixed << std::setprecision(1) << bench.lookup_speedup << "x faster with B+ Tree</div>\n"
        << "      </div>\n";

    ofs << "      <div class=\"bench-card\">\n"
        << "        <h3>" << bench.range_queries << " Range Scans (BETWEEN x AND x+100)</h3>\n"
        << "        <div class=\"bar-row\"><div class=\"bar-meta\"><span>Full Table Scan O(N)</span><span class=\"mono\">"
        << std::fixed << std::setprecision(2) << bench.full_scan_range_ms << " ms</span></div>"
        << "<div class=\"bar-track\"><div class=\"bar-fill bar-scan\" style=\"width:" << range_full_pct << "%\"></div></div></div>\n"
        << "        <div class=\"bar-row\"><div class=\"bar-meta\"><span>B+ Tree Range Scan O(log N + K)</span><span class=\"mono\">"
        << std::fixed << std::setprecision(2) << bench.btree_range_ms << " ms</span></div>"
        << "<div class=\"bar-track\"><div class=\"bar-fill bar-idx\" style=\"width:" << range_idx_pct << "%\"></div></div></div>\n"
        << "        <div class=\"speedup\">&#9889; " << std::fixed << std::setprecision(1) << bench.range_speedup << "x faster with leaf linked-list</div>\n"
        << "      </div>\n";

    ofs << "    </div>\n  </section>\n";

    // B+ Tree Visualizer
    if (!tree_svg.empty()) {
        ofs << "  <section>\n"
            << "    <h2>B+ Tree Index Visualizer</h2>\n"
            << "    <p class=\"sec-desc\">Live SVG rendered directly by MiniDB C++ engine for <code>"
            << html_escape(tree_title) << "</code>. Dashed arrows show linked leaf sibling pointers used for range queries.</p>\n"
            << "    <div class=\"svg-box\">\n" << tree_svg << "    </div>\n"
            << "    <div class=\"legend\">"
            << "<span><i class=\"dot\" style=\"background:#1e3a5f;border:1px solid #38bdf8\"></i>Root Node</span>"
            << "<span><i class=\"dot\" style=\"background:#1e293b;border:1px solid #64748b\"></i>Internal Node</span>"
            << "<span><i class=\"dot\" style=\"background:#0f2e2b;border:1px solid #34d399\"></i>Leaf Node (sorted keys + disk offsets)</span>"
            << "</div>\n  </section>\n";
    }

    // Schema & Sample Tables
    for (size_t i = 0; i < tables.size(); ++i) {
        const TableStorage* t = engine.get_table(tables[i]);
        if (!t) continue;
        ofs << "  <section>\n"
            << "    <h2>Table: " << html_escape(t->schema().name)
            << " <span class=\"badge\">" << t->row_count() << " rows</span></h2>\n"
            << "    <div class=\"ddl mono\">" << html_escape(t->schema().to_ddl()) << "</div>\n"
            << "    <div class=\"table-wrap\"><table><thead><tr>\n";
        for (size_t c = 0; c < t->schema().columns.size(); ++c) {
            ofs << "      <th>" << html_escape(t->schema().columns[c].name)
                << " <span style=\"color:#64748b;font-weight:400\">"
                << column_type_to_string(t->schema().columns[c].type) << "</span></th>\n";
        }
        ofs << "    </tr></thead><tbody>\n";

        const std::vector<uint64_t>& offs = t->all_offsets();
        size_t show = std::min(offs.size(), static_cast<size_t>(12));
        for (size_t r = 0; r < show; ++r) {
            Row row;
            if (!t->read_row_at(offs[r], row)) continue;
            ofs << "      <tr>";
            for (size_t c = 0; c < row.values.size(); ++c) {
                ofs << "<td class=\"mono\">" << html_escape(row.values[c].to_string()) << "</td>";
            }
            ofs << "</tr>\n";
        }
        ofs << "    </tbody></table></div>\n  </section>\n";
    }

    ofs << "  <footer>Generated automatically by <strong>MiniDB</strong> (C++11 &middot; B+ Tree &middot; Binary Storage &middot; Pure HTML5/CSS3/SVG Report)</footer>\n"
        << "</div>\n</body>\n</html>\n";

    ofs.flush();
    return true;
}

} // namespace minidb
