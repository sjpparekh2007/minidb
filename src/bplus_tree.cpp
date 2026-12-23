#include "bplus_tree.hpp"
#include "types.hpp"
#include <algorithm>
#include <queue>
#include <sstream>

namespace minidb {

BPlusTree::BPlusTree(int order, bool unique)
    : order_(order < 4 ? 4 : order),
      max_keys_((order < 4 ? 4 : order) - 1),
      unique_(unique),
      root_(new Node(true)),
      key_count_(0),
      node_count_(1) {}

BPlusTree::~BPlusTree() {
    destroy(root_);
}

void BPlusTree::destroy(Node* node) {
    if (!node) return;
    if (!node->is_leaf) {
        for (size_t i = 0; i < node->children.size(); ++i) {
            destroy(node->children[i]);
        }
    }
    delete node;
}

void BPlusTree::clear() {
    destroy(root_);
    root_ = new Node(true);
    key_count_ = 0;
    node_count_ = 1;
}

BPlusTree::Node* BPlusTree::find_leaf(int64_t key, size_t* nodes_visited) const {
    Node* curr = root_;
    while (curr && !curr->is_leaf) {
        if (nodes_visited) ++(*nodes_visited);
        // First index where key < curr->keys[idx]
        std::vector<int64_t>::const_iterator it =
            std::upper_bound(curr->keys.begin(), curr->keys.end(), key);
        size_t idx = static_cast<size_t>(it - curr->keys.begin());
        curr = curr->children[idx];
    }
    if (nodes_visited && curr) ++(*nodes_visited);
    return curr;
}

bool BPlusTree::insert(int64_t key, uint64_t offset) {
    SplitResult res = insert_recursive(root_, key, offset);
    if (!res.inserted) return false;
    if (res.split) {
        Node* new_root = new Node(false);
        new_root->keys.push_back(res.promoted_key);
        new_root->children.push_back(root_);
        new_root->children.push_back(res.new_node);
        root_ = new_root;
        ++node_count_;
    }
    return true;
}

BPlusTree::SplitResult BPlusTree::insert_recursive(Node* node, int64_t key, uint64_t offset) {
    SplitResult res;

    if (node->is_leaf) {
        // Binary search for key in leaf
        size_t lo = 0, hi = node->entries.size();
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (node->entries[mid].key < key) lo = mid + 1;
            else hi = mid;
        }

        if (lo < node->entries.size() && node->entries[lo].key == key) {
            if (unique_) {
                res.inserted = false;
                return res;
            }
            node->entries[lo].offsets.push_back(offset);
            ++key_count_;
            return res;
        }

        LeafEntry entry;
        entry.key = key;
        entry.offsets.push_back(offset);
        node->entries.insert(node->entries.begin() + static_cast<long>(lo), entry);
        node->keys.insert(node->keys.begin() + static_cast<long>(lo), key);
        ++key_count_;

        if (static_cast<int>(node->entries.size()) > max_keys_) {
            size_t split_idx = node->entries.size() / 2;
            Node* new_leaf = new Node(true);
            new_leaf->entries.assign(
                node->entries.begin() + static_cast<long>(split_idx),
                node->entries.end());
            new_leaf->keys.assign(
                node->keys.begin() + static_cast<long>(split_idx),
                node->keys.end());

            node->entries.erase(
                node->entries.begin() + static_cast<long>(split_idx),
                node->entries.end());
            node->keys.erase(
                node->keys.begin() + static_cast<long>(split_idx),
                node->keys.end());

            new_leaf->next = node->next;
            node->next = new_leaf;
            ++node_count_;

            res.split = true;
            res.promoted_key = new_leaf->entries[0].key;
            res.new_node = new_leaf;
        }
        return res;
    }

    // Internal node
    std::vector<int64_t>::iterator it =
        std::upper_bound(node->keys.begin(), node->keys.end(), key);
    size_t child_idx = static_cast<size_t>(it - node->keys.begin());

    SplitResult child_res = insert_recursive(node->children[child_idx], key, offset);
    if (!child_res.inserted) {
        res.inserted = false;
        return res;
    }

    if (child_res.split) {
        node->keys.insert(
            node->keys.begin() + static_cast<long>(child_idx),
            child_res.promoted_key);
        node->children.insert(
            node->children.begin() + static_cast<long>(child_idx + 1),
            child_res.new_node);

        if (static_cast<int>(node->keys.size()) > max_keys_) {
            size_t mid = node->keys.size() / 2;
            int64_t promoted = node->keys[mid];

            Node* new_internal = new Node(false);
            new_internal->keys.assign(
                node->keys.begin() + static_cast<long>(mid + 1),
                node->keys.end());
            new_internal->children.assign(
                node->children.begin() + static_cast<long>(mid + 1),
                node->children.end());

            node->keys.erase(
                node->keys.begin() + static_cast<long>(mid),
                node->keys.end());
            node->children.erase(
                node->children.begin() + static_cast<long>(mid + 1),
                node->children.end());

            ++node_count_;
            res.split = true;
            res.promoted_key = promoted;
            res.new_node = new_internal;
        }
    }

    return res;
}

bool BPlusTree::remove(int64_t key, uint64_t offset) {
    Node* leaf = find_leaf(key);
    if (!leaf) return false;

    size_t lo = 0, hi = leaf->entries.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (leaf->entries[mid].key < key) lo = mid + 1;
        else hi = mid;
    }

    if (lo >= leaf->entries.size() || leaf->entries[lo].key != key) {
        return false;
    }

    std::vector<uint64_t>& offs = leaf->entries[lo].offsets;
    for (size_t i = 0; i < offs.size(); ++i) {
        if (offs[i] == offset) {
            offs.erase(offs.begin() + static_cast<long>(i));
            --key_count_;
            if (offs.empty()) {
                leaf->entries.erase(leaf->entries.begin() + static_cast<long>(lo));
                leaf->keys.erase(leaf->keys.begin() + static_cast<long>(lo));
            }
            return true;
        }
    }
    return false;
}

bool BPlusTree::update_offset(int64_t key, uint64_t old_offset, uint64_t new_offset) {
    Node* leaf = find_leaf(key);
    if (!leaf) return false;

    size_t lo = 0, hi = leaf->entries.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (leaf->entries[mid].key < key) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= leaf->entries.size() || leaf->entries[lo].key != key) {
        return false;
    }

    std::vector<uint64_t>& offs = leaf->entries[lo].offsets;
    for (size_t i = 0; i < offs.size(); ++i) {
        if (offs[i] == old_offset) {
            offs[i] = new_offset;
            return true;
        }
    }
    return false;
}

std::vector<uint64_t> BPlusTree::search(int64_t key, size_t* nodes_visited) const {
    if (nodes_visited) *nodes_visited = 0;
    Node* leaf = find_leaf(key, nodes_visited);
    if (!leaf) return std::vector<uint64_t>();

    size_t lo = 0, hi = leaf->entries.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (leaf->entries[mid].key < key) lo = mid + 1;
        else hi = mid;
    }

    if (lo < leaf->entries.size() && leaf->entries[lo].key == key) {
        return leaf->entries[lo].offsets;
    }
    return std::vector<uint64_t>();
}

bool BPlusTree::contains(int64_t key) const {
    return !search(key).empty();
}

std::vector<uint64_t> BPlusTree::range_search(
    bool has_min, int64_t min_key, bool min_inclusive,
    bool has_max, int64_t max_key, bool max_inclusive,
    size_t* nodes_visited) const {

    std::vector<uint64_t> result;
    if (nodes_visited) *nodes_visited = 0;

    Node* leaf = nullptr;
    if (has_min) {
        leaf = find_leaf(min_key, nodes_visited);
    } else {
        leaf = root_;
        while (leaf && !leaf->is_leaf) {
            if (nodes_visited) ++(*nodes_visited);
            leaf = leaf->children[0];
        }
        if (nodes_visited && leaf) ++(*nodes_visited);
    }

    bool first_leaf = true;
    while (leaf) {
        if (!first_leaf && nodes_visited) ++(*nodes_visited);
        first_leaf = false;

        for (size_t i = 0; i < leaf->entries.size(); ++i) {
            int64_t k = leaf->entries[i].key;
            if (has_min) {
                if (min_inclusive ? (k < min_key) : (k <= min_key)) continue;
            }
            if (has_max) {
                if (max_inclusive ? (k > max_key) : (k >= max_key)) return result;
            }
            const std::vector<uint64_t>& offs = leaf->entries[i].offsets;
            result.insert(result.end(), offs.begin(), offs.end());
        }
        leaf = leaf->next;
    }

    return result;
}

size_t BPlusTree::height() const {
    size_t h = 0;
    Node* curr = root_;
    while (curr) {
        ++h;
        if (curr->is_leaf) break;
        curr = curr->children.empty() ? nullptr : curr->children[0];
    }
    return h;
}

size_t BPlusTree::node_count() const {
    return node_count_;
}

size_t BPlusTree::key_count() const {
    return key_count_;
}

void BPlusTree::collect_levels(std::vector<std::vector<Node*> >& levels, size_t max_depth) const {
    if (!root_) return;
    std::vector<Node*> current;
    current.push_back(root_);
    size_t depth = 0;
    while (!current.empty() && depth < max_depth) {
        levels.push_back(current);
        std::vector<Node*> next_level;
        for (size_t i = 0; i < current.size(); ++i) {
            if (!current[i]->is_leaf) {
                for (size_t c = 0; c < current[i]->children.size(); ++c) {
                    next_level.push_back(current[i]->children[c]);
                }
            }
        }
        current = next_level;
        ++depth;
    }
}

std::string BPlusTree::to_ascii(size_t max_nodes_per_level) const {
    std::vector<std::vector<Node*> > levels;
    collect_levels(levels, 6);

    std::ostringstream oss;
    oss << "B+ Tree (order=" << order_
        << ", height=" << height()
        << ", nodes=" << node_count_
        << ", keys=" << key_count_
        << ", " << (unique_ ? "UNIQUE" : "NON-UNIQUE") << ")\n";

    for (size_t lv = 0; lv < levels.size(); ++lv) {
        const std::vector<Node*>& nodes = levels[lv];
        bool is_leaf = (!nodes.empty() && nodes[0]->is_leaf);
        oss << "  L" << lv << (is_leaf ? " [leaf]: " : " [int ]: ");
        size_t shown = std::min(nodes.size(), max_nodes_per_level);
        for (size_t i = 0; i < shown; ++i) {
            if (i > 0) oss << (is_leaf ? " -> " : "  ");
            oss << "[";
            const std::vector<int64_t>& ks = nodes[i]->keys;
            size_t kshow = std::min(ks.size(), static_cast<size_t>(6));
            for (size_t k = 0; k < kshow; ++k) {
                if (k > 0) oss << "|";
                oss << ks[k];
            }
            if (ks.size() > kshow) oss << "|..+" << (ks.size() - kshow);
            oss << "]";
        }
        if (nodes.size() > shown) {
            oss << "  ... (+" << (nodes.size() - shown) << " more nodes)";
        }
        oss << "\n";
    }
    return oss.str();
}

std::string BPlusTree::to_json(size_t max_nodes_per_level, size_t max_depth) const {
    std::vector<std::vector<Node*> > levels;
    collect_levels(levels, max_depth);

    std::ostringstream oss;
    oss << "{\"order\":" << order_
        << ",\"height\":" << height()
        << ",\"nodeCount\":" << node_count_
        << ",\"keyCount\":" << key_count_
        << ",\"unique\":" << (unique_ ? "true" : "false")
        << ",\"levels\":[";

    for (size_t lv = 0; lv < levels.size(); ++lv) {
        if (lv > 0) oss << ",";
        const std::vector<Node*>& nodes = levels[lv];
        size_t shown = std::min(nodes.size(), max_nodes_per_level);
        oss << "{\"level\":" << lv
            << ",\"totalNodes\":" << nodes.size()
            << ",\"isLeaf\":" << ((!nodes.empty() && nodes[0]->is_leaf) ? "true" : "false")
            << ",\"nodes\":[";
        for (size_t i = 0; i < shown; ++i) {
            if (i > 0) oss << ",";
            oss << "{\"keys\":[";
            const std::vector<int64_t>& ks = nodes[i]->keys;
            size_t kshow = std::min(ks.size(), static_cast<size_t>(6));
            for (size_t k = 0; k < kshow; ++k) {
                if (k > 0) oss << ",";
                oss << ks[k];
            }
            oss << "],\"totalKeys\":" << ks.size()
                << ",\"childCount\":" << nodes[i]->children.size() << "}";
        }
        oss << "]}";
    }
    oss << "]}";
    return oss.str();
}

std::string BPlusTree::to_svg(size_t max_nodes_per_level, size_t max_depth) const {
    std::vector<std::vector<Node*> > levels;
    collect_levels(levels, max_depth);
    if (levels.empty()) return "";

    const int level_height = 84;
    const int top_pad = 36;
    const int bottom_pad = 36;
    const int node_h = 34;
    const int svg_w = 980;
    const int svg_h = top_pad + bottom_pad + static_cast<int>(levels.size()) * level_height - 30;

    struct Box { int x, y, w, h; Node* node; };
    std::vector<std::vector<Box> > boxes(levels.size());

    // Layout each level centered horizontally
    for (size_t lv = 0; lv < levels.size(); ++lv) {
        const std::vector<Node*>& nodes = levels[lv];
        size_t shown = std::min(nodes.size(), max_nodes_per_level);
        bool truncated = nodes.size() > shown;
        int slots = static_cast<int>(shown);
        if (slots == 0) continue;

        int avail_w = svg_w - 60 - (truncated ? 58 : 0);
        int gap = 12;
        int raw_w = (avail_w - gap * (slots - 1)) / slots;
        int box_w = std::max(58, std::min(168, raw_w));
        int total_row_w = slots * box_w + (slots - 1) * gap;
        int start_x = (svg_w - total_row_w - (truncated ? 58 : 0)) / 2;
        int y = top_pad + static_cast<int>(lv) * level_height;

        for (size_t i = 0; i < shown; ++i) {
            Box b;
            b.x = start_x + static_cast<int>(i) * (box_w + gap);
            b.y = y;
            b.w = box_w;
            b.h = node_h;
            b.node = nodes[i];
            boxes[lv].push_back(b);
        }
    }

    std::ostringstream oss;
    oss << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " << svg_w << " " << svg_h
        << "\" class=\"btree-svg\" role=\"img\" aria-label=\"B+ Tree Index Structure\">\n";
    oss << "  <defs>\n"
        << "    <marker id=\"leafArrow\" viewBox=\"0 0 10 10\" refX=\"8\" refY=\"5\" markerWidth=\"6\" markerHeight=\"6\" orient=\"auto-start-reverse\">\n"
        << "      <path d=\"M 0 1 L 10 5 L 0 9 z\" fill=\"#34d399\"/>\n"
        << "    </marker>\n"
        << "  </defs>\n";

    // Draw parent -> child edges
    for (size_t lv = 0; lv + 1 < boxes.size(); ++lv) {
        for (size_t p = 0; p < boxes[lv].size(); ++p) {
            const Box& pb = boxes[lv][p];
            if (pb.node->is_leaf) continue;
            for (size_t c = 0; c < pb.node->children.size(); ++c) {
                Node* target = pb.node->children[c];
                for (size_t q = 0; q < boxes[lv + 1].size(); ++q) {
                    if (boxes[lv + 1][q].node == target) {
                        const Box& cb = boxes[lv + 1][q];
                        int x1 = pb.x + pb.w / 2;
                        int y1 = pb.y + pb.h;
                        int x2 = cb.x + cb.w / 2;
                        int y2 = cb.y;
                        oss << "  <line x1=\"" << x1 << "\" y1=\"" << y1
                            << "\" x2=\"" << x2 << "\" y2=\"" << y2
                            << "\" stroke=\"#475569\" stroke-width=\"1.5\" opacity=\"0.85\"/>\n";
                        break;
                    }
                }
            }
        }
    }

    // Draw sibling leaf pointers
    for (size_t lv = 0; lv < boxes.size(); ++lv) {
        if (boxes[lv].empty() || !boxes[lv][0].node->is_leaf) continue;
        for (size_t i = 0; i + 1 < boxes[lv].size(); ++i) {
            const Box& a = boxes[lv][i];
            const Box& b = boxes[lv][i + 1];
            int y = a.y + a.h / 2;
            oss << "  <line x1=\"" << (a.x + a.w + 1) << "\" y1=\"" << y
                << "\" x2=\"" << (b.x - 2) << "\" y2=\"" << y
                << "\" stroke=\"#34d399\" stroke-width=\"1.6\" stroke-dasharray=\"3,2\" marker-end=\"url(#leafArrow)\"/>\n";
        }
    }

    // Draw nodes
    for (size_t lv = 0; lv < boxes.size(); ++lv) {
        bool is_leaf = (!boxes[lv].empty() && boxes[lv][0].node->is_leaf);
        bool is_root = (lv == 0);
        for (size_t i = 0; i < boxes[lv].size(); ++i) {
            const Box& b = boxes[lv][i];
            const char* fill = is_root ? "#1e3a5f" : (is_leaf ? "#0f2e2b" : "#1e293b");
            const char* stroke = is_root ? "#38bdf8" : (is_leaf ? "#34d399" : "#64748b");
            oss << "  <rect x=\"" << b.x << "\" y=\"" << b.y
                << "\" width=\"" << b.w << "\" height=\"" << b.h
                << "\" rx=\"7\" fill=\"" << fill << "\" stroke=\"" << stroke << "\" stroke-width=\"1.5\"/>\n";

            // Build concise label
            const std::vector<int64_t>& ks = b.node->keys;
            std::ostringstream lbl;
            size_t max_k = (b.w >= 130) ? 4 : (b.w >= 90 ? 3 : 2);
            if (ks.empty()) {
                lbl << "empty";
            } else {
                size_t kshow = std::min(ks.size(), max_k);
                for (size_t k = 0; k < kshow; ++k) {
                    if (k > 0) lbl << " | ";
                    lbl << ks[k];
                }
                if (ks.size() > kshow) lbl << " ..";
            }
            oss << "  <text x=\"" << (b.x + b.w / 2) << "\" y=\"" << (b.y + 21)
                << "\" text-anchor=\"middle\" fill=\"#e2e8f0\" font-family=\"Consolas, monospace\" font-size=\"11\">"
                << html_escape(lbl.str()) << "</text>\n";
        }
        // Truncation badge
        if (levels[lv].size() > boxes[lv].size() && !boxes[lv].empty()) {
            const Box& last = boxes[lv].back();
            int extra = static_cast<int>(levels[lv].size() - boxes[lv].size());
            oss << "  <text x=\"" << (last.x + last.w + 10) << "\" y=\"" << (last.y + 21)
                << "\" fill=\"#94a3b8\" font-family=\"Consolas, monospace\" font-size=\"11\">+"
                << extra << "</text>\n";
        }
        // Level label on left
        if (!boxes[lv].empty()) {
            oss << "  <text x=\"12\" y=\"" << (boxes[lv][0].y + 21)
                << "\" fill=\"#64748b\" font-family=\"system-ui, sans-serif\" font-size=\"10\" font-weight=\"600\">"
                << (is_root ? "ROOT" : (is_leaf ? "LEAF" : "INT")) << "</text>\n";
        }
    }

    oss << "</svg>\n";
    return oss.str();
}

} // namespace minidb
