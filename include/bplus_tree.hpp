#ifndef MINIDB_BPLUS_TREE_HPP
#define MINIDB_BPLUS_TREE_HPP

#include <cstdint>
#include <vector>
#include <string>

namespace minidb {

// B+ Tree mapping int64_t keys -> list of record file offsets (uint64_t).
// Supports both unique primary key indexes and non-unique secondary indexes.
// Leaf nodes are linked via `next` pointers for O(log N + K) range scans.
class BPlusTree {
public:
    static const int DEFAULT_ORDER = 32; // High fanout for fast real-world performance

    struct LeafEntry {
        int64_t key;
        std::vector<uint64_t> offsets;
    };

    struct Node {
        bool is_leaf;
        std::vector<int64_t> keys;         // Separator keys for internal nodes; entry keys mirrored in leaves
        std::vector<Node*> children;       // Used only when !is_leaf (size = keys.size() + 1)
        std::vector<LeafEntry> entries;    // Used only when is_leaf
        Node* next;                        // Sibling leaf pointer for fast range scans

        explicit Node(bool leaf) : is_leaf(leaf), next(nullptr) {}
    };

    explicit BPlusTree(int order = DEFAULT_ORDER, bool unique = true);
    ~BPlusTree();

    BPlusTree(const BPlusTree&) = delete;
    BPlusTree& operator=(const BPlusTree&) = delete;

    // Inserts key -> file offset. Returns false if unique violation occurs.
    bool insert(int64_t key, uint64_t offset);

    // Removes a specific (key, offset) pair. Returns true if removed.
    bool remove(int64_t key, uint64_t offset);

    // Updates an existing offset for key (useful when a row moves on disk).
    bool update_offset(int64_t key, uint64_t old_offset, uint64_t new_offset);

    // Exact match lookup. Returns all matching offsets (1 if unique).
    std::vector<uint64_t> search(int64_t key, size_t* nodes_visited = nullptr) const;

    // Check if key exists.
    bool contains(int64_t key) const;

    // Range lookup: inclusive flags allow <, <=, >, >=, and BETWEEN.
    std::vector<uint64_t> range_search(
        bool has_min, int64_t min_key, bool min_inclusive,
        bool has_max, int64_t max_key, bool max_inclusive,
        size_t* nodes_visited = nullptr) const;

    // Clears the tree completely.
    void clear();

    // Tree metrics for EXPLAIN, .tree, and visualizations.
    size_t height() const;
    size_t node_count() const;
    size_t key_count() const;
    int order() const { return order_; }
    bool is_unique() const { return unique_; }

    // Visual representations (ASCII for terminal, SVG for HTML5 reports, JSON for web studio).
    std::string to_ascii(size_t max_nodes_per_level = 12) const;
    std::string to_json(size_t max_nodes_per_level = 16, size_t max_depth = 4) const;
    std::string to_svg(size_t max_nodes_per_level = 12, size_t max_depth = 4) const;

private:
    int order_;
    int max_keys_;
    bool unique_;
    Node* root_;
    size_t key_count_;
    size_t node_count_;

    void destroy(Node* node);
    Node* find_leaf(int64_t key, size_t* nodes_visited = nullptr) const;

    struct SplitResult {
        bool split;
        int64_t promoted_key;
        Node* new_node;
        bool inserted;
        SplitResult() : split(false), promoted_key(0), new_node(nullptr), inserted(true) {}
    };

    SplitResult insert_recursive(Node* node, int64_t key, uint64_t offset);
    void collect_levels(std::vector<std::vector<Node*> >& levels, size_t max_depth) const;
};

} // namespace minidb

#endif // MINIDB_BPLUS_TREE_HPP
