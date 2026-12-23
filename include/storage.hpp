#ifndef MINIDB_STORAGE_HPP
#define MINIDB_STORAGE_HPP

#include "types.hpp"
#include "bplus_tree.hpp"
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace minidb {

// Manages one table's binary persistence (.mdb file), live row offsets,
// and its associated B+ Tree indexes (PK + secondary INT indexes).
//
// Binary file format:
//   [4 bytes] Magic "MNDB"
//   [4 bytes] Version (uint32_t = 1)
//   [4 bytes] Table name length + bytes
//   [4 bytes] Column count
//   For each column:
//     [4 bytes] Name length + bytes
//     [1 byte]  ColumnType
//     [1 byte]  is_primary_key
//     [1 byte]  is_indexed
//   [8 bytes] next_row_id (uint64_t)
//   Followed by sequential variable-length record slots:
//     [1 byte]  alive flag (1 = active, 0 = tombstone/deleted)
//     [4 bytes] slot_capacity (bytes allocated for payload)
//     [4 bytes] payload_len (bytes used in payload)
//     [8 bytes] row_id
//     [payload_len bytes] encoded column values
//     [padding bytes up to slot_capacity]
struct DiskSlotInfo {
    uint64_t offset;
    bool alive;
    uint32_t slot_capacity;
    uint32_t payload_len;
    uint64_t row_id;
    std::string preview;

    DiskSlotInfo()
        : offset(0), alive(false), slot_capacity(0), payload_len(0), row_id(0) {}
};

class TableStorage {
public:
    TableStorage(const TableSchema& schema, const std::string& file_path, int btree_order = BPlusTree::DEFAULT_ORDER);
    ~TableStorage();

    // Creates a brand-new .mdb file and writes header.
    bool create_file(std::string& err);

    // Opens an existing .mdb file, reads schema + scans active slots to rebuild indexes.
    static std::unique_ptr<TableStorage> open_file(const std::string& file_path, std::string& err, int btree_order = BPlusTree::DEFAULT_ORDER);

    // Row operations
    bool insert_row(const std::vector<Value>& values, uint64_t& out_row_id, std::string& err);
    bool read_row_at(uint64_t offset, Row& out_row) const;
    bool update_row_at(uint64_t offset, const std::vector<Value>& new_values, uint64_t& out_new_offset, std::string& err);
    bool delete_row_at(uint64_t offset, std::string& err);

    // Returns all live row offsets for full table scans.
    const std::vector<uint64_t>& all_offsets() const { return live_offsets_; }
    size_t row_count() const { return live_offsets_.size(); }
    uint64_t next_row_id() const { return next_row_id_; }

    // Index management
    bool create_index(const std::string& index_name, const std::string& col_name, std::string& err, int custom_order = 0);
    bool has_index_on(int col_idx) const;
    BPlusTree* get_index(int col_idx);
    const BPlusTree* get_index(int col_idx) const;
    std::string get_index_name(int col_idx) const;
    std::vector<IndexInfo> list_indexes() const;

    // Schema / file info
    const TableSchema& schema() const { return schema_; }
    const std::string& file_path() const { return file_path_; }
    uint64_t file_size_bytes() const;
    uint64_t header_size_bytes() const { return data_start_pos_; }
    std::vector<DiskSlotInfo> inspect_disk_slots(size_t max_slots = 120) const;

    // Flushes pending writes to OS.
    void flush();

private:
    struct IndexEntry {
        std::string name;
        int col_idx;
        std::unique_ptr<BPlusTree> tree;
    };

    TableSchema schema_;
    std::string file_path_;
    mutable std::fstream file_;
    uint64_t next_row_id_;
    uint64_t next_row_id_pos_; // Byte position of next_row_id in header
    uint64_t data_start_pos_;  // Byte position of first record slot
    int btree_order_;

    std::vector<uint64_t> live_offsets_;
    std::unordered_map<uint64_t, size_t> offset_to_pos_; // O(1) removal from live_offsets_
    std::map<int, IndexEntry> indexes_; // col_idx -> BPlusTree index

    static std::vector<uint8_t> serialize_values(const std::vector<Value>& values);
    static bool deserialize_values(const std::vector<uint8_t>& buf, const TableSchema& schema, std::vector<Value>& out_values);
    void persist_header_next_id();
    void persist_schema_flags();
    void init_default_indexes(int order);
    void register_offset(uint64_t offset);
    void unregister_offset(uint64_t offset);
};

} // namespace minidb

#endif // MINIDB_STORAGE_HPP
