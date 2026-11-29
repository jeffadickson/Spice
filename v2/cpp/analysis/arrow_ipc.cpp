#include "analysis/arrow_ipc.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <utility>

namespace spice::analysis {

namespace {

using core::Diagnostic;
using core::StatusCode;

constexpr std::uint8_t kArrowMagic[6] = {'A', 'R', 'R', 'O', 'W', '1'};
constexpr std::uint32_t kIpcContinuation = 0xFFFFFFFFu;
constexpr std::int16_t kMetadataVersionV5 = 4;
constexpr std::uint8_t kMessageHeaderSchema = 1;
constexpr std::uint8_t kMessageHeaderRecordBatch = 3;
constexpr std::uint8_t kArrowTypeFloatingPoint = 3;
constexpr std::int16_t kPrecisionDouble = 2;

void append_u32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}

void append_i32(std::vector<std::uint8_t>& buf, std::int32_t v) {
    append_u32(buf, static_cast<std::uint32_t>(v));
}

void pad_to(std::vector<std::uint8_t>& buf, std::size_t align) {
    const std::size_t rem = buf.size() % align;
    if (rem != 0u) {
        buf.insert(buf.end(), align - rem, 0u);
    }
}

/*
 * Standard bottom-up (back-to-front) FlatBuffer builder matching Google FlatBuffers wire layout:
 * Every uoffset is strictly positive (target_pos > slot_pos), and vtables are emitted cleanly.
 */
class FbBuilder {
public:
    FbBuilder() { data_.reserve(1024); }

    [[nodiscard]] std::uint32_t size() const noexcept {
        return static_cast<std::uint32_t>(data_.size());
    }

    void prep(std::size_t align, std::size_t additional_bytes = 0u) {
        const std::size_t total = data_.size() + additional_bytes;
        const std::size_t pad = (align - (total % align)) % align;
        for (std::size_t i = 0; i < pad; ++i) data_.push_back(0u);
    }

    void push_u8(std::uint8_t v) { data_.push_back(v); }

    void push_u16(std::uint16_t v) {
        prep(2u);
        /* Buffer is built in reverse; final output reverses bytes or writes little-endian in reverse. */
        data_.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    }

    void push_i16(std::int16_t v) { push_u16(static_cast<std::uint16_t>(v)); }

    void push_u32(std::uint32_t v) {
        prep(4u);
        data_.push_back(static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
        data_.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    }

    void push_i32(std::int32_t v) { push_u32(static_cast<std::uint32_t>(v)); }

    void push_i64(std::int64_t v) {
        prep(8u);
        const auto u = static_cast<std::uint64_t>(v);
        for (int i = 7; i >= 0; --i) {
            data_.push_back(static_cast<std::uint8_t>((u >> (8u * static_cast<unsigned>(i))) & 0xFFu));
        }
    }

    void push_uoffset(std::uint32_t target_end_off) {
        prep(4u);
        const std::uint32_t current = size() + 4u;
        const std::uint32_t rel = current - target_end_off;
        push_u32(rel);
    }

    std::uint32_t create_string(const std::string& s) {
        prep(4u, s.size() + 1u);
        data_.push_back(0u);
        for (std::size_t i = s.size(); i-- > 0;) {
            data_.push_back(static_cast<std::uint8_t>(s[i]));
        }
        push_u32(static_cast<std::uint32_t>(s.size()));
        return size();
    }

    std::uint32_t create_offset_vector(const std::vector<std::uint32_t>& offs) {
        prep(4u, offs.size() * 4u);
        for (std::size_t i = offs.size(); i-- > 0;) {
            push_uoffset(offs[i]);
        }
        push_u32(static_cast<std::uint32_t>(offs.size()));
        return size();
    }

    struct FieldSlot {
        std::uint16_t id{0};
        std::uint32_t end_off{0};
    };

    void start_table() {
        slots_.clear();
        table_start_ = size();
    }

    void add_field_u8(std::uint16_t id, std::uint8_t v) {
        push_u8(v);
        slots_.push_back(FieldSlot{id, size()});
    }

    void add_field_i16(std::uint16_t id, std::int16_t v) {
        push_i16(v);
        slots_.push_back(FieldSlot{id, size()});
    }

    void add_field_i64(std::uint16_t id, std::int64_t v) {
        push_i64(v);
        slots_.push_back(FieldSlot{id, size()});
    }

    void add_field_offset(std::uint16_t id, std::uint32_t target_end_off) {
        push_uoffset(target_end_off);
        slots_.push_back(FieldSlot{id, size()});
    }

    std::uint32_t end_table() {
        prep(4u);
        /* Placeholder for soffset to vtable; table_end is right after soffset. */
        const std::uint32_t table_end_off = size() + 4u;
        const std::uint16_t table_size = static_cast<std::uint16_t>(table_end_off - table_start_);

        std::uint16_t max_id = 0u;
        for (const auto& s : slots_) {
            if (s.id + 1u > max_id) max_id = static_cast<std::uint16_t>(s.id + 1u);
        }
        std::vector<std::uint16_t> vtable_entries(max_id, 0u);
        for (const auto& s : slots_) {
            vtable_entries[s.id] = static_cast<std::uint16_t>(table_end_off - s.end_off);
        }

        const std::uint16_t vtable_size = static_cast<std::uint16_t>(4u + 2u * max_id);
        /* Reserve 4 bytes for soffset, then emit vtable right before table in forward order (after in reversed vec). */
        const std::size_t soff_idx = data_.size();
        for (int i = 0; i < 4; ++i) data_.push_back(0u);
        prep(2u);
        for (std::size_t i = max_id; i-- > 0;) {
            push_u16(vtable_entries[i]);
        }
        push_u16(table_size);
        push_u16(vtable_size);
        const std::uint32_t vtable_end_off = size();

        /* Forward layout: vtable is at (final_size - vtable_end_off), table is at (final_size - table_end_off).
           soffset = table_pos - vtable_pos = vtable_end_off - table_end_off > 0. */
        const auto soff = static_cast<std::int32_t>(vtable_end_off - table_end_off);
        const auto u = static_cast<std::uint32_t>(soff);
        data_[soff_idx + 0u] = static_cast<std::uint8_t>((u >> 24u) & 0xFFu);
        data_[soff_idx + 1u] = static_cast<std::uint8_t>((u >> 16u) & 0xFFu);
        data_[soff_idx + 2u] = static_cast<std::uint8_t>((u >> 8u) & 0xFFu);
        data_[soff_idx + 3u] = static_cast<std::uint8_t>(u & 0xFFu);

        return table_end_off;
    }

    std::vector<std::uint8_t> finish(std::uint32_t root_end_off) {
        prep(8u, 4u);
        push_uoffset(root_end_off);
        std::vector<std::uint8_t> out(data_.rbegin(), data_.rend());
        pad_to(out, 8u);
        return out;
    }

    /* Emit a vector of fixed-size structs whose bytes are pushed from last element to first. */
    std::uint32_t start_struct_vector(std::size_t elem_align, std::size_t elem_size, std::size_t count) {
        prep(4u, count * elem_size);
        if (elem_align > 4u) prep(elem_align, count * elem_size);
        return static_cast<std::uint32_t>(count);
    }

    std::uint32_t end_struct_vector(std::uint32_t count) {
        push_u32(count);
        return size();
    }

private:
    std::vector<std::uint8_t> data_;
    std::vector<FieldSlot> slots_;
    std::uint32_t table_start_{0};
};

std::uint32_t build_schema_table(FbBuilder& fb, const ArrowTable& table) {
    std::vector<std::uint32_t> field_offs;
    field_offs.reserve(table.columns.size());
    for (const auto& col : table.columns) {
        const std::uint32_t name_off = fb.create_string(col.name);
        /* FloatingPoint table: field 0 = precision (DOUBLE = 2). */
        fb.start_table();
        fb.add_field_i16(0u, kPrecisionDouble);
        const std::uint32_t fp_off = fb.end_table();

        const std::uint32_t empty_children = fb.create_offset_vector({});

        /* Field table: 0=name, 1=nullable(false), 2=type_type(3), 3=type, 5=children. */
        fb.start_table();
        fb.add_field_offset(0u, name_off);
        fb.add_field_u8(1u, 0u);
        fb.add_field_u8(2u, kArrowTypeFloatingPoint);
        fb.add_field_offset(3u, fp_off);
        fb.add_field_offset(5u, empty_children);
        field_offs.push_back(fb.end_table());
    }

    const std::uint32_t fields_vec = fb.create_offset_vector(field_offs);
    /* Schema table: 0=endianness(Little=0), 1=fields. */
    fb.start_table();
    fb.add_field_i16(0u, 0);
    fb.add_field_offset(1u, fields_vec);
    return fb.end_table();
}

/* Safe bounds-checked FlatBuffer reader helpers. */
bool read_u16_le(const std::vector<std::uint8_t>& b, std::size_t pos, std::uint16_t& out) noexcept {
    if (pos + 2u > b.size()) return false;
    out = static_cast<std::uint16_t>(b[pos]) | static_cast<std::uint16_t>(static_cast<std::uint16_t>(b[pos + 1u]) << 8u);
    return true;
}

bool read_u32_le(const std::vector<std::uint8_t>& b, std::size_t pos, std::uint32_t& out) noexcept {
    if (pos + 4u > b.size()) return false;
    out = static_cast<std::uint32_t>(b[pos]) |
          (static_cast<std::uint32_t>(b[pos + 1u]) << 8u) |
          (static_cast<std::uint32_t>(b[pos + 2u]) << 16u) |
          (static_cast<std::uint32_t>(b[pos + 3u]) << 24u);
    return true;
}

bool read_i32_le(const std::vector<std::uint8_t>& b, std::size_t pos, std::int32_t& out) noexcept {
    std::uint32_t u = 0;
    if (!read_u32_le(b, pos, u)) return false;
    out = static_cast<std::int32_t>(u);
    return true;
}

bool read_i64_le(const std::vector<std::uint8_t>& b, std::size_t pos, std::int64_t& out) noexcept {
    if (pos + 8u > b.size()) return false;
    std::uint64_t u = 0;
    for (int i = 0; i < 8; ++i) {
        u |= static_cast<std::uint64_t>(b[pos + static_cast<std::size_t>(i)]) << (8u * static_cast<unsigned>(i));
    }
    out = static_cast<std::int64_t>(u);
    return true;
}

/* Locate field `field_id` inside a FlatBuffer table at `table_pos` within slice [base, base+len). */
bool fb_field_pos(
    const std::vector<std::uint8_t>& b,
    std::size_t base,
    std::size_t end,
    std::size_t table_pos,
    std::uint16_t field_id,
    std::size_t& out_field_pos) noexcept {
    if (table_pos < base || table_pos + 4u > end) return false;
    std::int32_t soff = 0;
    if (!read_i32_le(b, table_pos, soff)) return false;
    const std::int64_t vt_signed = static_cast<std::int64_t>(table_pos) - static_cast<std::int64_t>(soff);
    if (vt_signed < static_cast<std::int64_t>(base) || static_cast<std::size_t>(vt_signed) + 4u > end) return false;
    const auto vt_pos = static_cast<std::size_t>(vt_signed);
    std::uint16_t vt_size = 0;
    if (!read_u16_le(b, vt_pos, vt_size)) return false;
    const std::size_t slot_off = 4u + 2u * static_cast<std::size_t>(field_id);
    if (slot_off + 2u > vt_size || vt_pos + slot_off + 2u > end) return false;
    std::uint16_t f_off = 0;
    if (!read_u16_le(b, vt_pos + slot_off, f_off) || f_off == 0u) return false;
    if (table_pos + f_off >= end) return false;
    out_field_pos = table_pos + f_off;
    return true;
}

bool fb_deref_uoffset(
    const std::vector<std::uint8_t>& b,
    std::size_t end,
    std::size_t slot_pos,
    std::size_t& out_target) noexcept {
    std::uint32_t rel = 0;
    if (!read_u32_le(b, slot_pos, rel)) return false;
    if (slot_pos + rel >= end) return false;
    out_target = slot_pos + rel;
    return true;
}

bool fb_read_string(
    const std::vector<std::uint8_t>& b,
    std::size_t end,
    std::size_t str_pos,
    std::string& out) {
    std::uint32_t len = 0;
    if (!read_u32_le(b, str_pos, len)) return false;
    if (str_pos + 4u + len > end) return false;
    out.assign(reinterpret_cast<const char*>(b.data() + str_pos + 4u), len);
    return true;
}

}  // namespace

Diagnostic encode_arrow_ipc_file(
    const ArrowTable& table,
    std::vector<std::uint8_t>& out_bytes) {
    if (table.columns.empty()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC export requires at least one column");
    }
    const std::size_t n_rows = table.columns.front().values.size();
    for (const auto& col : table.columns) {
        if (col.name.empty()) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC column name must be non-empty");
        }
        if (col.values.size() != n_rows) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC columns must have equal row counts");
        }
    }

    std::vector<std::uint8_t> out;
    out.reserve(1024u + table.columns.size() * n_rows * 8u);

    /* 1. File magic header (6 bytes "ARROW1" + 2 zero padding bytes). */
    out.insert(out.end(), std::begin(kArrowMagic), std::end(kArrowMagic));
    out.push_back(0u);
    out.push_back(0u);

    /* 2. Schema IPC Message. */
    {
        FbBuilder fb;
        const std::uint32_t schema_off = build_schema_table(fb, table);
        fb.start_table();
        fb.add_field_i16(0u, kMetadataVersionV5);
        fb.add_field_u8(1u, kMessageHeaderSchema);
        fb.add_field_offset(2u, schema_off);
        fb.add_field_i64(3u, 0);
        const std::uint32_t msg_off = fb.end_table();
        const auto msg_bytes = fb.finish(msg_off);

        append_u32(out, kIpcContinuation);
        append_i32(out, static_cast<std::int32_t>(msg_bytes.size()));
        out.insert(out.end(), msg_bytes.begin(), msg_bytes.end());
    }

    /* 3. RecordBatch IPC Message + 64-byte aligned Float64 body. */
    struct BufSpan {
        std::int64_t offset{0};
        std::int64_t length{0};
    };
    std::vector<BufSpan> buf_spans;
    buf_spans.reserve(table.columns.size() * 2u);
    std::vector<std::uint8_t> body;
    body.reserve(table.columns.size() * (n_rows * 8u + 64u));

    for (const auto& col : table.columns) {
        /* Validity bitmap buffer (length 0 => all non-null). */
        buf_spans.push_back(BufSpan{static_cast<std::int64_t>(body.size()), 0});
        pad_to(body, 64u);
        const auto val_off = static_cast<std::int64_t>(body.size());
        const auto val_len = static_cast<std::int64_t>(n_rows * sizeof(double));
        const std::size_t old_sz = body.size();
        body.resize(old_sz + static_cast<std::size_t>(val_len));
        if (val_len > 0) {
            std::memcpy(body.data() + old_sz, col.values.data(), static_cast<std::size_t>(val_len));
        }
        buf_spans.push_back(BufSpan{val_off, val_len});
        pad_to(body, 64u);
    }

    const auto rb_block_offset = static_cast<std::int64_t>(out.size());
    std::int32_t rb_meta_len = 0;
    const auto rb_body_len = static_cast<std::int64_t>(body.size());
    {
        FbBuilder fb;
        /* Buffers struct vector (pushed in reverse element order; each struct pushed in reverse field order). */
        const auto n_bufs = fb.start_struct_vector(8u, 16u, buf_spans.size());
        for (std::size_t i = buf_spans.size(); i-- > 0;) {
            fb.push_i64(buf_spans[i].length);
            fb.push_i64(buf_spans[i].offset);
        }
        const std::uint32_t bufs_vec = fb.end_struct_vector(n_bufs);

        /* FieldNode struct vector: { int64 length, int64 null_count }. */
        const auto n_nodes = fb.start_struct_vector(8u, 16u, table.columns.size());
        for (std::size_t i = table.columns.size(); i-- > 0;) {
            fb.push_i64(0);
            fb.push_i64(static_cast<std::int64_t>(n_rows));
        }
        const std::uint32_t nodes_vec = fb.end_struct_vector(n_nodes);

        /* RecordBatch table: 0=length, 1=nodes, 2=buffers. */
        fb.start_table();
        fb.add_field_i64(0u, static_cast<std::int64_t>(n_rows));
        fb.add_field_offset(1u, nodes_vec);
        fb.add_field_offset(2u, bufs_vec);
        const std::uint32_t rb_off = fb.end_table();

        fb.start_table();
        fb.add_field_i16(0u, kMetadataVersionV5);
        fb.add_field_u8(1u, kMessageHeaderRecordBatch);
        fb.add_field_offset(2u, rb_off);
        fb.add_field_i64(3u, rb_body_len);
        const std::uint32_t msg_off = fb.end_table();
        const auto msg_bytes = fb.finish(msg_off);

        append_u32(out, kIpcContinuation);
        append_i32(out, static_cast<std::int32_t>(msg_bytes.size()));
        out.insert(out.end(), msg_bytes.begin(), msg_bytes.end());
        rb_meta_len = static_cast<std::int32_t>(8u + msg_bytes.size());
        out.insert(out.end(), body.begin(), body.end());
    }

    /* 4. End-of-stream marker (continuation + 0 length). */
    append_u32(out, kIpcContinuation);
    append_i32(out, 0);

    /* 5. Arrow File Footer FlatBuffer. */
    {
        FbBuilder fb;
        const std::uint32_t schema_off = build_schema_table(fb, table);

        /* recordBatches: [Block] where Block = { int64 offset; int32 metaDataLength; int32 _pad; int64 bodyLength; } */
        const auto n_blocks = fb.start_struct_vector(8u, 24u, 1u);
        fb.push_i64(rb_body_len);
        fb.push_i32(0); /* struct padding */
        fb.push_i32(rb_meta_len);
        fb.push_i64(rb_block_offset);
        const std::uint32_t rb_blocks_vec = fb.end_struct_vector(n_blocks);

        /* Footer table: 0=version, 1=schema, 3=recordBatches. */
        fb.start_table();
        fb.add_field_i16(0u, kMetadataVersionV5);
        fb.add_field_offset(1u, schema_off);
        fb.add_field_offset(3u, rb_blocks_vec);
        const std::uint32_t footer_off = fb.end_table();
        const auto footer_bytes = fb.finish(footer_off);

        out.insert(out.end(), footer_bytes.begin(), footer_bytes.end());
        append_i32(out, static_cast<std::int32_t>(footer_bytes.size()));
        out.insert(out.end(), std::begin(kArrowMagic), std::end(kArrowMagic));
    }

    out_bytes = std::move(out);
    return Diagnostic::success();
}

Diagnostic decode_arrow_ipc_file(
    const std::vector<std::uint8_t>& bytes,
    ArrowTable& out_table) {
    if (bytes.size() < 18u ||
        std::memcmp(bytes.data(), kArrowMagic, 6u) != 0 ||
        std::memcmp(bytes.data() + bytes.size() - 6u, kArrowMagic, 6u) != 0) {
        return Diagnostic::error(StatusCode::InvalidArgument, "invalid Arrow IPC file magic header/trailer");
    }

    std::int32_t footer_len = 0;
    if (!read_i32_le(bytes, bytes.size() - 10u, footer_len) ||
        footer_len <= 0 ||
        static_cast<std::size_t>(footer_len) + 18u > bytes.size()) {
        return Diagnostic::error(StatusCode::InvalidArgument, "corrupt Arrow IPC footer length");
    }

    const std::size_t footer_base = bytes.size() - 10u - static_cast<std::size_t>(footer_len);
    const std::size_t footer_end = bytes.size() - 10u;

    std::size_t footer_root = 0;
    if (!fb_deref_uoffset(bytes, footer_end, footer_base, footer_root)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "corrupt Arrow IPC footer root offset");
    }

    /* Parse Schema from Footer field 1. */
    std::size_t schema_slot = 0, schema_pos = 0;
    if (!fb_field_pos(bytes, footer_base, footer_end, footer_root, 1u, schema_slot) ||
        !fb_deref_uoffset(bytes, footer_end, schema_slot, schema_pos)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC footer missing Schema");
    }

    std::size_t fields_slot = 0, fields_vec = 0;
    if (!fb_field_pos(bytes, footer_base, footer_end, schema_pos, 1u, fields_slot) ||
        !fb_deref_uoffset(bytes, footer_end, fields_slot, fields_vec)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC Schema missing fields vector");
    }

    std::uint32_t num_cols = 0;
    if (!read_u32_le(bytes, fields_vec, num_cols) || num_cols == 0u ||
        fields_vec + 4u + static_cast<std::size_t>(num_cols) * 4u > footer_end) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC invalid field count");
    }

    ArrowTable result{};
    result.columns.resize(num_cols);
    for (std::uint32_t c = 0; c < num_cols; ++c) {
        std::size_t f_pos = 0;
        if (!fb_deref_uoffset(bytes, footer_end, fields_vec + 4u + static_cast<std::size_t>(c) * 4u, f_pos)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt Field offset");
        }
        std::size_t name_slot = 0, name_pos = 0;
        if (!fb_field_pos(bytes, footer_base, footer_end, f_pos, 0u, name_slot) ||
            !fb_deref_uoffset(bytes, footer_end, name_slot, name_pos) ||
            !fb_read_string(bytes, footer_end, name_pos, result.columns[c].name)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt Field name");
        }
    }

    /* Parse recordBatches Block vector from Footer field 3. */
    std::size_t rbs_slot = 0, rbs_vec = 0;
    if (!fb_field_pos(bytes, footer_base, footer_end, footer_root, 3u, rbs_slot) ||
        !fb_deref_uoffset(bytes, footer_end, rbs_slot, rbs_vec)) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC footer missing recordBatches");
    }

    std::uint32_t num_batches = 0;
    if (!read_u32_le(bytes, rbs_vec, num_batches) ||
        rbs_vec + 4u + static_cast<std::size_t>(num_batches) * 24u > footer_end) {
        return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt recordBatches block vector");
    }

    for (std::uint32_t b_idx = 0; b_idx < num_batches; ++b_idx) {
        const std::size_t blk_pos = rbs_vec + 4u + static_cast<std::size_t>(b_idx) * 24u;
        std::int64_t blk_off = 0, blk_body_len = 0;
        std::int32_t blk_meta_len = 0;
        if (!read_i64_le(bytes, blk_pos, blk_off) ||
            !read_i32_le(bytes, blk_pos + 8u, blk_meta_len) ||
            !read_i64_le(bytes, blk_pos + 16u, blk_body_len) ||
            blk_off < 8 || blk_meta_len <= 8 || blk_body_len < 0) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt RecordBatch block");
        }
        const auto u_off = static_cast<std::size_t>(blk_off);
        const auto u_meta = static_cast<std::size_t>(blk_meta_len);
        const auto u_body = static_cast<std::size_t>(blk_body_len);
        if (u_off + u_meta + u_body > footer_base) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC RecordBatch exceeds file bounds");
        }

        std::uint32_t cont = 0;
        std::int32_t flat_len = 0;
        if (!read_u32_le(bytes, u_off, cont) || cont != kIpcContinuation ||
            !read_i32_le(bytes, u_off + 4u, flat_len) || flat_len <= 0 ||
            static_cast<std::size_t>(flat_len) + 8u > u_meta) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt RecordBatch message prefix");
        }

        const std::size_t msg_base = u_off + 8u;
        const std::size_t msg_end = msg_base + static_cast<std::size_t>(flat_len);
        std::size_t msg_root = 0;
        if (!fb_deref_uoffset(bytes, msg_end, msg_base, msg_root)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC corrupt Message root");
        }
        std::size_t hdr_slot = 0, rb_pos = 0;
        if (!fb_field_pos(bytes, msg_base, msg_end, msg_root, 2u, hdr_slot) ||
            !fb_deref_uoffset(bytes, msg_end, hdr_slot, rb_pos)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC Message missing RecordBatch header");
        }

        std::size_t len_slot = 0;
        std::int64_t batch_rows = 0;
        if (!fb_field_pos(bytes, msg_base, msg_end, rb_pos, 0u, len_slot) ||
            !read_i64_le(bytes, len_slot, batch_rows) || batch_rows < 0) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC RecordBatch missing row length");
        }

        std::size_t bufs_slot = 0, bufs_vec = 0;
        if (!fb_field_pos(bytes, msg_base, msg_end, rb_pos, 2u, bufs_slot) ||
            !fb_deref_uoffset(bytes, msg_end, bufs_slot, bufs_vec)) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC RecordBatch missing buffers");
        }
        std::uint32_t n_bufs = 0;
        if (!read_u32_le(bytes, bufs_vec, n_bufs) || n_bufs != num_cols * 2u ||
            bufs_vec + 4u + static_cast<std::size_t>(n_bufs) * 16u > msg_end) {
            return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC unexpected RecordBatch buffer count");
        }

        const std::size_t body_base = u_off + u_meta;
        for (std::uint32_t c = 0; c < num_cols; ++c) {
            const std::size_t val_buf_pos = bufs_vec + 4u + static_cast<std::size_t>(c * 2u + 1u) * 16u;
            std::int64_t v_off = 0, v_len = 0;
            if (!read_i64_le(bytes, val_buf_pos, v_off) ||
                !read_i64_le(bytes, val_buf_pos + 8u, v_len) ||
                v_off < 0 || v_len != batch_rows * static_cast<std::int64_t>(sizeof(double)) ||
                static_cast<std::size_t>(v_off) + static_cast<std::size_t>(v_len) > u_body) {
                return Diagnostic::error(StatusCode::InvalidArgument, "Arrow IPC buffer bounds mismatch");
            }
            const std::size_t prev_sz = result.columns[c].values.size();
            result.columns[c].values.resize(prev_sz + static_cast<std::size_t>(batch_rows));
            if (batch_rows > 0) {
                std::memcpy(
                    result.columns[c].values.data() + prev_sz,
                    bytes.data() + body_base + static_cast<std::size_t>(v_off),
                    static_cast<std::size_t>(v_len));
            }
        }
    }

    out_table = std::move(result);
    return Diagnostic::success();
}

ArrowTable transient_to_arrow_table(
    const devices::CompiledPlan& plan,
    const TransientResult& tran) {
    ArrowTable t{};
    const std::size_t n_sig = plan.signals.size();
    const std::size_t n_rows = tran.samples.size();
    t.columns.resize(1u + n_sig);
    t.columns[0].name = "time_s";
    t.columns[0].values.reserve(n_rows);
    for (std::size_t i = 0; i < n_sig; ++i) {
        t.columns[1u + i].name = plan.signals[i].id;
        t.columns[1u + i].values.reserve(n_rows);
    }
    for (const auto& s : tran.samples) {
        t.columns[0].values.push_back(s.time_s);
        for (std::size_t i = 0; i < n_sig; ++i) {
            t.columns[1u + i].values.push_back(i < s.values.size() ? s.values[i] : 0.0);
        }
    }
    return t;
}

ArrowTable ac_to_arrow_table(
    const devices::CompiledPlan& plan,
    const AcResult& ac) {
    ArrowTable t{};
    const std::size_t n_sig = plan.signals.size();
    const std::size_t n_rows = ac.points.size();
    t.columns.resize(1u + 2u * n_sig);
    t.columns[0].name = "freq_hz";
    t.columns[0].values.reserve(n_rows);
    for (std::size_t i = 0; i < n_sig; ++i) {
        t.columns[1u + 2u * i].name = plan.signals[i].id + "_re";
        t.columns[1u + 2u * i].values.reserve(n_rows);
        t.columns[2u + 2u * i].name = plan.signals[i].id + "_im";
        t.columns[2u + 2u * i].values.reserve(n_rows);
    }
    for (const auto& pt : ac.points) {
        t.columns[0].values.push_back(pt.frequency_hz);
        for (std::size_t i = 0; i < n_sig; ++i) {
            const auto z = i < pt.values.size() ? pt.values[i] : std::complex<double>{0.0, 0.0};
            t.columns[1u + 2u * i].values.push_back(z.real());
            t.columns[2u + 2u * i].values.push_back(z.imag());
        }
    }
    return t;
}

Diagnostic write_arrow_ipc_file(
    const std::string& path,
    const ArrowTable& table) {
    std::vector<std::uint8_t> bytes;
    if (auto d = encode_arrow_ipc_file(table, bytes); !d.ok()) return d;
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        return Diagnostic::error(StatusCode::InvalidArgument, "failed to open Arrow IPC output file", path);
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!ofs) {
        return Diagnostic::error(StatusCode::InvalidArgument, "failed writing Arrow IPC output file", path);
    }
    return Diagnostic::success();
}

Diagnostic read_arrow_ipc_file(
    const std::string& path,
    ArrowTable& out_table) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return Diagnostic::error(StatusCode::InvalidArgument, "failed to open Arrow IPC input file", path);
    }
    std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(ifs)),
        std::istreambuf_iterator<char>());
    return decode_arrow_ipc_file(bytes, out_table);
}

}  // namespace spice::analysis
