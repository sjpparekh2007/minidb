#include "storage.hpp"
#include <cstring>
#include <sstream>

namespace minidb {

namespace {
const char MAGIC[4] = {'M', 'N', 'D', 'B'};
const uint32_t FORMAT_VERSION = 1;

template <typename T>
void write_raw(std::ostream& os, const T& val) {
    os.write(reinterpret_cast<const char*>(&val), sizeof(T));
}

template <typename T>
bool read_raw(std::istream& is, T& val) {
    is.read(reinterpret_cast<char*>(&val), sizeof(T));
    return static_cast<bool>(is);
}

void write_string(std::ostream& os, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    write_raw(os, len);
    if (len > 0) os.write(s.data(), len);
}

bool read_string(std::istream& is, std::string& s) {
    uint32_t len = 0;
    if (!read_raw(is, len)) return false;
    if (len > 16 * 1024 * 1024) return false; // sanity bound
    s.resize(len);
    if (len > 0) {
        is.read(&s[0], len);
        if (!is) return false;
    }
    return true;
}

template <typename T>
void append_bytes(std::vector<uint8_t>& buf, const T& val) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&val);
    buf.insert(buf.end(), p, p + sizeof(T));
}

template <typename T>
bool consume_bytes(const std::vector<uint8_t>& buf, size_t& pos, T& val) {
    if (pos + sizeof(T) > buf.size()) return false;
    std::memcpy(&val, &buf[pos], sizeof(T));
    pos += sizeof(T);
    return true;
}
} // namespace

TableStorage::TableStorage(const TableSchema& schema, const std::string& file_path, int btree_order)
    : schema_(schema),
      file_path_(file_path),
      next_row_id_(1),
      next_row_id_pos_(0),
      data_start_pos_(0),
      btree_order_(btree_order) {
    // Recompute primary_key_index to be safe
    schema_.primary_key_index = -1;
    for (size_t i = 0; i < schema_.columns.size(); ++i) {
        if (schema_.columns[i].is_primary_key) {
            schema_.primary_key_index = static_cast<int>(i);
            schema_.columns[i].is_indexed = true;
            break;
        }
    }
}

TableStorage::~TableStorage() {
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

void TableStorage::init_default_indexes(int order) {
    indexes_.clear();
    for (size_t i = 0; i < schema_.columns.size(); ++i) {
        const ColumnDef& col = schema_.columns[i];
        if (col.type == ColumnType::INT && (col.is_primary_key || col.is_indexed)) {
            IndexEntry entry;
            entry.col_idx = static_cast<int>(i);
            entry.name = col.is_primary_key
                ? ("pk_" + schema_.name + "_" + col.name)
                : ("idx_" + schema_.name + "_" + col.name);
            entry.tree.reset(new BPlusTree(order, col.is_primary_key));
            indexes_[entry.col_idx] = std::move(entry);
        }
    }
}

bool TableStorage::create_file(std::string& err) {
    file_.open(file_path_.c_str(), std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file_.is_open()) {
        err = "Failed to create storage file: " + file_path_;
        return false;
    }

    // Header
    file_.write(MAGIC, 4);
    write_raw(file_, FORMAT_VERSION);
    write_string(file_, schema_.name);

    uint32_t col_count = static_cast<uint32_t>(schema_.columns.size());
    write_raw(file_, col_count);

    for (size_t i = 0; i < schema_.columns.size(); ++i) {
        const ColumnDef& c = schema_.columns[i];
        write_string(file_, c.name);
        uint8_t t = static_cast<uint8_t>(c.type);
        uint8_t pk = c.is_primary_key ? 1 : 0;
        uint8_t idx = c.is_indexed ? 1 : 0;
        write_raw(file_, t);
        write_raw(file_, pk);
        write_raw(file_, idx);
    }

    next_row_id_ = 1;
    next_row_id_pos_ = static_cast<uint64_t>(file_.tellp());
    write_raw(file_, next_row_id_);
    data_start_pos_ = static_cast<uint64_t>(file_.tellp());
    file_.flush();

    init_default_indexes(btree_order_);
    return true;
}

std::unique_ptr<TableStorage> TableStorage::open_file(const std::string& file_path, std::string& err, int btree_order) {
    std::fstream f(file_path.c_str(), std::ios::in | std::ios::out | std::ios::binary);
    if (!f.is_open()) {
        err = "Failed to open storage file: " + file_path;
        return std::unique_ptr<TableStorage>();
    }

    char magic[4];
    f.read(magic, 4);
    if (!f || std::memcmp(magic, MAGIC, 4) != 0) {
        err = "Invalid MiniDB file magic in: " + file_path;
        return std::unique_ptr<TableStorage>();
    }

    uint32_t version = 0;
    if (!read_raw(f, version) || version != FORMAT_VERSION) {
        err = "Unsupported MiniDB file version in: " + file_path;
        return std::unique_ptr<TableStorage>();
    }

    TableSchema schema;
    if (!read_string(f, schema.name)) {
        err = "Corrupt table name in: " + file_path;
        return std::unique_ptr<TableStorage>();
    }

    uint32_t col_count = 0;
    if (!read_raw(f, col_count) || col_count > 1024) {
        err = "Corrupt column count in: " + file_path;
        return std::unique_ptr<TableStorage>();
    }

    for (uint32_t i = 0; i < col_count; ++i) {
        ColumnDef col;
        if (!read_string(f, col.name)) {
            err = "Corrupt column definition in: " + file_path;
            return std::unique_ptr<TableStorage>();
        }
        uint8_t t = 0, pk = 0, idx = 0;
        if (!read_raw(f, t) || !read_raw(f, pk) || !read_raw(f, idx)) {
            err = "Corrupt column metadata in: " + file_path;
            return std::unique_ptr<TableStorage>();
        }
        col.type = static_cast<ColumnType>(t);
        col.is_primary_key = (pk != 0);
        col.is_indexed = (idx != 0) || col.is_primary_key;
        if (col.is_primary_key) schema.primary_key_index = static_cast<int>(i);
        schema.columns.push_back(col);
    }

    uint64_t next_id_pos = static_cast<uint64_t>(f.tellg());
    uint64_t next_id = 1;
    if (!read_raw(f, next_id)) {
        err = "Corrupt next_row_id in: " + file_path;
        return std::unique_ptr<TableStorage>();
    }
    uint64_t data_start = static_cast<uint64_t>(f.tellg());

    f.close();
    std::unique_ptr<TableStorage> ts(new TableStorage(schema, file_path, btree_order));
    ts->file_.open(file_path.c_str(), std::ios::in | std::ios::out | std::ios::binary);
    if (!ts->file_.is_open()) {
        err = "Failed to reopen storage file: " + file_path;
        return std::unique_ptr<TableStorage>();
    }
    ts->file_.seekg(static_cast<std::streamoff>(data_start), std::ios::beg);
    ts->next_row_id_ = next_id;
    ts->next_row_id_pos_ = next_id_pos;
    ts->data_start_pos_ = data_start;
    ts->init_default_indexes(btree_order);

    // Determine end of file
    ts->file_.seekg(0, std::ios::end);
    uint64_t file_end = static_cast<uint64_t>(ts->file_.tellg());
    ts->file_.seekg(static_cast<std::streamoff>(data_start), std::ios::beg);

    // Scan slots to populate live_offsets and rebuild B+ Tree indexes
    while (static_cast<uint64_t>(ts->file_.tellg()) < file_end) {
        uint64_t slot_offset = static_cast<uint64_t>(ts->file_.tellg());
        uint8_t alive = 0;
        uint32_t slot_cap = 0;
        uint32_t payload_len = 0;
        uint64_t row_id = 0;
        if (!read_raw(ts->file_, alive) ||
            !read_raw(ts->file_, slot_cap) ||
            !read_raw(ts->file_, payload_len) ||
            !read_raw(ts->file_, row_id)) {
            break;
        }
        if (payload_len > slot_cap || slot_offset + 17 + slot_cap > file_end) {
            break;
        }
        if (alive == 1) {
            std::vector<uint8_t> buf(payload_len);
            if (payload_len > 0) {
                ts->file_.read(reinterpret_cast<char*>(&buf[0]), payload_len);
            }
            if (slot_cap > payload_len) {
                ts->file_.seekg(static_cast<std::streamoff>(slot_cap - payload_len), std::ios::cur);
            }
            std::vector<Value> vals;
            if (deserialize_values(buf, ts->schema_, vals)) {
                ts->register_offset(slot_offset);
                if (row_id >= ts->next_row_id_) ts->next_row_id_ = row_id + 1;
                for (std::map<int, IndexEntry>::iterator it = ts->indexes_.begin();
                     it != ts->indexes_.end(); ++it) {
                    const Value& v = vals[it->first];
                    if (!v.is_null && v.type == ColumnType::INT) {
                        it->second.tree->insert(v.int_val, slot_offset);
                    }
                }
            }
        } else {
            ts->file_.seekg(static_cast<std::streamoff>(slot_cap), std::ios::cur);
        }
    }

    ts->file_.clear();
    return ts;
}

std::vector<uint8_t> TableStorage::serialize_values(const std::vector<Value>& values) {
    std::vector<uint8_t> buf;
    buf.reserve(values.size() * 12);
    for (size_t i = 0; i < values.size(); ++i) {
        const Value& v = values[i];
        uint8_t null_flag = v.is_null ? 1 : 0;
        buf.push_back(null_flag);
        if (v.is_null) continue;
        switch (v.type) {
            case ColumnType::INT:
                append_bytes(buf, v.int_val);
                break;
            case ColumnType::DOUBLE:
                append_bytes(buf, v.double_val);
                break;
            case ColumnType::TEXT: {
                uint32_t len = static_cast<uint32_t>(v.text_val.size());
                append_bytes(buf, len);
                buf.insert(buf.end(), v.text_val.begin(), v.text_val.end());
                break;
            }
        }
    }
    return buf;
}

bool TableStorage::deserialize_values(const std::vector<uint8_t>& buf, const TableSchema& schema, std::vector<Value>& out_values) {
    out_values.clear();
    out_values.reserve(schema.columns.size());
    size_t pos = 0;
    for (size_t i = 0; i < schema.columns.size(); ++i) {
        if (pos >= buf.size()) return false;
        uint8_t null_flag = buf[pos++];
        ColumnType t = schema.columns[i].type;
        if (null_flag) {
            out_values.push_back(Value::make_null(t));
            continue;
        }
        switch (t) {
            case ColumnType::INT: {
                int64_t x = 0;
                if (!consume_bytes(buf, pos, x)) return false;
                out_values.push_back(Value::make_int(x));
                break;
            }
            case ColumnType::DOUBLE: {
                double d = 0.0;
                if (!consume_bytes(buf, pos, d)) return false;
                out_values.push_back(Value::make_double(d));
                break;
            }
            case ColumnType::TEXT: {
                uint32_t len = 0;
                if (!consume_bytes(buf, pos, len)) return false;
                if (pos + len > buf.size()) return false;
                std::string s(reinterpret_cast<const char*>(&buf[pos]), len);
                pos += len;
                out_values.push_back(Value::make_text(s));
                break;
            }
        }
    }
    return true;
}

void TableStorage::persist_header_next_id() {
    file_.clear();
    file_.seekp(static_cast<std::streamoff>(next_row_id_pos_), std::ios::beg);
    write_raw(file_, next_row_id_);
}

void TableStorage::persist_schema_flags() {
    // Re-walk header to update is_indexed bytes in place
    file_.clear();
    file_.seekp(0, std::ios::beg);
    file_.seekg(4 + sizeof(uint32_t), std::ios::beg);
    std::string dummy;
    if (!read_string(file_, dummy)) return;
    uint32_t col_count = 0;
    if (!read_raw(file_, col_count)) return;
    for (uint32_t i = 0; i < col_count && i < schema_.columns.size(); ++i) {
        std::string cname;
        if (!read_string(file_, cname)) return;
        // Skip type (1) and pk (1), update indexed (1)
        file_.seekg(2, std::ios::cur);
        std::streamoff flag_pos = file_.tellg();
        uint8_t idx = schema_.columns[i].is_indexed ? 1 : 0;
        file_.seekp(flag_pos, std::ios::beg);
        write_raw(file_, idx);
        file_.seekg(flag_pos + 1, std::ios::beg);
    }
    file_.flush();
}

void TableStorage::register_offset(uint64_t offset) {
    offset_to_pos_[offset] = live_offsets_.size();
    live_offsets_.push_back(offset);
}

void TableStorage::unregister_offset(uint64_t offset) {
    std::unordered_map<uint64_t, size_t>::iterator it = offset_to_pos_.find(offset);
    if (it == offset_to_pos_.end()) return;
    size_t pos = it->second;
    size_t last = live_offsets_.size() - 1;
    if (pos != last) {
        uint64_t moved = live_offsets_[last];
        live_offsets_[pos] = moved;
        offset_to_pos_[moved] = pos;
    }
    live_offsets_.pop_back();
    offset_to_pos_.erase(it);
}

bool TableStorage::insert_row(const std::vector<Value>& values, uint64_t& out_row_id, std::string& err) {
    if (values.size() != schema_.columns.size()) {
        err = "Column count mismatch during insert.";
        return false;
    }

    // Check unique constraints before modifying disk or indexes
    for (std::map<int, IndexEntry>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        if (it->second.tree->is_unique()) {
            const Value& v = values[it->first];
            if (v.is_null) {
                err = "PRIMARY KEY column '" + schema_.columns[it->first].name + "' cannot be NULL.";
                return false;
            }
            if (v.type == ColumnType::INT && it->second.tree->contains(v.int_val)) {
                std::ostringstream oss;
                oss << "Duplicate PRIMARY KEY value " << v.int_val
                    << " in table '" << schema_.name << "'.";
                err = oss.str();
                return false;
            }
        }
    }

    std::vector<uint8_t> payload = serialize_values(values);
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    uint32_t slot_cap = payload_len;

    file_.clear();
    file_.seekp(0, std::ios::end);
    uint64_t offset = static_cast<uint64_t>(file_.tellp());

    uint64_t row_id = next_row_id_++;
    uint8_t alive = 1;
    write_raw(file_, alive);
    write_raw(file_, slot_cap);
    write_raw(file_, payload_len);
    write_raw(file_, row_id);
    if (payload_len > 0) {
        file_.write(reinterpret_cast<const char*>(&payload[0]), payload_len);
    }

    persist_header_next_id();

    register_offset(offset);
    for (std::map<int, IndexEntry>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        const Value& v = values[it->first];
        if (!v.is_null && v.type == ColumnType::INT) {
            it->second.tree->insert(v.int_val, offset);
        }
    }

    out_row_id = row_id;
    return true;
}

bool TableStorage::read_row_at(uint64_t offset, Row& out_row) const {
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    uint8_t alive = 0;
    uint32_t slot_cap = 0;
    uint32_t payload_len = 0;
    uint64_t row_id = 0;
    if (!read_raw(file_, alive) ||
        !read_raw(file_, slot_cap) ||
        !read_raw(file_, payload_len) ||
        !read_raw(file_, row_id)) {
        return false;
    }
    if (alive != 1 || payload_len > slot_cap) return false;

    std::vector<uint8_t> buf(payload_len);
    if (payload_len > 0) {
        file_.read(reinterpret_cast<char*>(&buf[0]), payload_len);
        if (!file_) return false;
    }
    out_row.row_id = row_id;
    return deserialize_values(buf, schema_, out_row.values);
}

bool TableStorage::update_row_at(uint64_t offset, const std::vector<Value>& new_values, uint64_t& out_new_offset, std::string& err) {
    Row old_row;
    if (!read_row_at(offset, old_row)) {
        err = "Failed to read existing row for update.";
        return false;
    }

    // Check unique constraints if PK changed
    for (std::map<int, IndexEntry>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        if (it->second.tree->is_unique()) {
            const Value& old_v = old_row.values[it->first];
            const Value& new_v = new_values[it->first];
            if (new_v.is_null) {
                err = "PRIMARY KEY column cannot be NULL.";
                return false;
            }
            if (old_v.compare(new_v) != 0 && new_v.type == ColumnType::INT &&
                it->second.tree->contains(new_v.int_val)) {
                std::ostringstream oss;
                oss << "Duplicate PRIMARY KEY value " << new_v.int_val << ".";
                err = oss.str();
                return false;
            }
        }
    }

    // Read old slot capacity
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset + 1), std::ios::beg);
    uint32_t slot_cap = 0;
    if (!read_raw(file_, slot_cap)) {
        err = "Corrupt slot header during update.";
        return false;
    }

    std::vector<uint8_t> payload = serialize_values(new_values);
    uint32_t payload_len = static_cast<uint32_t>(payload.size());
    uint64_t target_offset = offset;

    if (payload_len <= slot_cap) {
        // In-place update inside existing slot
        file_.clear();
        file_.seekp(static_cast<std::streamoff>(offset + 5), std::ios::beg);
        write_raw(file_, payload_len);
        write_raw(file_, old_row.row_id);
        if (payload_len > 0) {
            file_.write(reinterpret_cast<const char*>(&payload[0]), payload_len);
        }
        file_.flush();
    } else {
        // Tombstone old slot and append new slot
        file_.clear();
        file_.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
        uint8_t dead = 0;
        write_raw(file_, dead);

        file_.seekp(0, std::ios::end);
        target_offset = static_cast<uint64_t>(file_.tellp());
        uint8_t alive = 1;
        uint32_t new_cap = payload_len;
        write_raw(file_, alive);
        write_raw(file_, new_cap);
        write_raw(file_, payload_len);
        write_raw(file_, old_row.row_id);
        if (payload_len > 0) {
            file_.write(reinterpret_cast<const char*>(&payload[0]), payload_len);
        }
        file_.flush();

        unregister_offset(offset);
        register_offset(target_offset);
    }

    // Update all indexes
    for (std::map<int, IndexEntry>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        const Value& old_v = old_row.values[it->first];
        const Value& new_v = new_values[it->first];
        bool same_key = (!old_v.is_null && !new_v.is_null && old_v.int_val == new_v.int_val);
        if (same_key) {
            if (target_offset != offset) {
                it->second.tree->update_offset(old_v.int_val, offset, target_offset);
            }
        } else {
            if (!old_v.is_null && old_v.type == ColumnType::INT) {
                it->second.tree->remove(old_v.int_val, offset);
            }
            if (!new_v.is_null && new_v.type == ColumnType::INT) {
                it->second.tree->insert(new_v.int_val, target_offset);
            }
        }
    }

    out_new_offset = target_offset;
    return true;
}

bool TableStorage::delete_row_at(uint64_t offset, std::string& err) {
    Row old_row;
    if (!read_row_at(offset, old_row)) {
        err = "Failed to read row for deletion.";
        return false;
    }

    // Mark tombstone on disk
    file_.clear();
    file_.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
    uint8_t dead = 0;
    write_raw(file_, dead);
    file_.flush();

    unregister_offset(offset);

    for (std::map<int, IndexEntry>::iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        const Value& v = old_row.values[it->first];
        if (!v.is_null && v.type == ColumnType::INT) {
            it->second.tree->remove(v.int_val, offset);
        }
    }
    return true;
}

bool TableStorage::create_index(const std::string& index_name, const std::string& col_name, std::string& err, int custom_order) {
    int col_idx = schema_.find_column(col_name);
    if (col_idx < 0) {
        err = "Column '" + col_name + "' does not exist in table '" + schema_.name + "'.";
        return false;
    }
    if (schema_.columns[col_idx].type != ColumnType::INT) {
        err = "B+ Tree index currently supports INT columns ('" + col_name + "' is " +
              column_type_to_string(schema_.columns[col_idx].type) + ").";
        return false;
    }
    if (indexes_.find(col_idx) != indexes_.end()) {
        err = "Index already exists on column '" + col_name + "'.";
        return false;
    }

    int order = (custom_order >= 4) ? custom_order : btree_order_;
    IndexEntry entry;
    entry.name = index_name;
    entry.col_idx = col_idx;
    entry.tree.reset(new BPlusTree(order, false));

    for (size_t i = 0; i < live_offsets_.size(); ++i) {
        Row r;
        if (read_row_at(live_offsets_[i], r)) {
            const Value& v = r.values[col_idx];
            if (!v.is_null && v.type == ColumnType::INT) {
                entry.tree->insert(v.int_val, live_offsets_[i]);
            }
        }
    }

    schema_.columns[col_idx].is_indexed = true;
    indexes_[col_idx] = std::move(entry);
    persist_schema_flags();
    return true;
}

bool TableStorage::has_index_on(int col_idx) const {
    return indexes_.find(col_idx) != indexes_.end();
}

BPlusTree* TableStorage::get_index(int col_idx) {
    std::map<int, IndexEntry>::iterator it = indexes_.find(col_idx);
    return (it == indexes_.end()) ? nullptr : it->second.tree.get();
}

const BPlusTree* TableStorage::get_index(int col_idx) const {
    std::map<int, IndexEntry>::const_iterator it = indexes_.find(col_idx);
    return (it == indexes_.end()) ? nullptr : it->second.tree.get();
}

std::string TableStorage::get_index_name(int col_idx) const {
    std::map<int, IndexEntry>::const_iterator it = indexes_.find(col_idx);
    return (it == indexes_.end()) ? "" : it->second.name;
}

std::vector<IndexInfo> TableStorage::list_indexes() const {
    std::vector<IndexInfo> list;
    for (std::map<int, IndexEntry>::const_iterator it = indexes_.begin(); it != indexes_.end(); ++it) {
        IndexInfo info;
        info.name = it->second.name;
        info.table_name = schema_.name;
        info.column_name = schema_.columns[it->first].name;
        info.is_unique = it->second.tree->is_unique();
        info.key_count = it->second.tree->key_count();
        info.height = it->second.tree->height();
        info.node_count = it->second.tree->node_count();
        info.order = it->second.tree->order();
        list.push_back(info);
    }
    return list;
}

uint64_t TableStorage::file_size_bytes() const {
    file_.clear();
    file_.seekg(0, std::ios::end);
    std::streamoff pos = file_.tellg();
    return pos > 0 ? static_cast<uint64_t>(pos) : 0;
}

std::vector<DiskSlotInfo> TableStorage::inspect_disk_slots(size_t max_slots) const {
    std::vector<DiskSlotInfo> out;
    if (!file_.is_open()) return out;

    file_.clear();
    file_.seekg(0, std::ios::end);
    uint64_t file_end = static_cast<uint64_t>(file_.tellg());
    file_.seekg(static_cast<std::streamoff>(data_start_pos_), std::ios::beg);

    while (static_cast<uint64_t>(file_.tellg()) < file_end && out.size() < max_slots) {
        uint64_t slot_offset = static_cast<uint64_t>(file_.tellg());
        uint8_t alive = 0;
        uint32_t slot_cap = 0;
        uint32_t payload_len = 0;
        uint64_t row_id = 0;
        if (!read_raw(file_, alive) ||
            !read_raw(file_, slot_cap) ||
            !read_raw(file_, payload_len) ||
            !read_raw(file_, row_id)) {
            break;
        }
        if (payload_len > slot_cap || slot_offset + 17 + slot_cap > file_end) {
            break;
        }

        DiskSlotInfo info;
        info.offset = slot_offset;
        info.alive = (alive == 1);
        info.slot_capacity = slot_cap;
        info.payload_len = payload_len;
        info.row_id = row_id;

        if (alive == 1) {
            std::vector<uint8_t> buf(payload_len);
            if (payload_len > 0) {
                file_.read(reinterpret_cast<char*>(&buf[0]), payload_len);
            }
            if (slot_cap > payload_len) {
                file_.seekg(static_cast<std::streamoff>(slot_cap - payload_len), std::ios::cur);
            }
            std::vector<Value> vals;
            if (deserialize_values(buf, schema_, vals)) {
                std::ostringstream oss;
                size_t shown = vals.size() > 4 ? 4 : vals.size();
                for (size_t i = 0; i < shown; ++i) {
                    if (i > 0) oss << " | ";
                    oss << schema_.columns[i].name << "=" << vals[i].to_string();
                }
                if (vals.size() > shown) oss << " ...";
                info.preview = oss.str();
            }
        } else {
            info.preview = "(tombstone — awaiting VACUUM compaction)";
            file_.seekg(static_cast<std::streamoff>(slot_cap), std::ios::cur);
        }
        out.push_back(info);
    }
    file_.clear();
    return out;
}

void TableStorage::flush() {
    if (file_.is_open()) file_.flush();
}

} // namespace minidb
