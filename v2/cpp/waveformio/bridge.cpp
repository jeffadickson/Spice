// Read the actual IPC file back before calling WaveDiff. The comparison
// viewer consumes WaveformIO v1, not the solver's unpaired multichannel data.
#include "arrow_wave.hpp"
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>

namespace {
namespace wf = waveio::columnar;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class T> T take(arrow::Result<T> value) {
    if (!value.ok()) throw std::runtime_error(value.status().ToString());
    return std::move(value).ValueOrDie();
}

// Emit shortest round-trip decimal values. Do not go via Spice's 15-digit
// formatter, which would hide low-order changes in the stored doubles.
void readback(const char* input, const char* output) {
    auto file = take(arrow::io::ReadableFile::Open(input));
    auto reader = take(arrow::ipc::RecordBatchFileReader::Open(file));
    auto schema = reader->schema();
    require(schema->metadata() && take(schema->metadata()->Get("spice.transient")) == "1" &&
            schema->num_fields() > 1, "not a Spice transient");
    std::set<std::string> names;
    std::string text;
    for (int i = 0; i < schema->num_fields(); ++i) {
        auto field = schema->field(i);
        const auto& name = field->name();
        require(field->metadata() && field->type()->id() == arrow::Type::DOUBLE && !field->nullable() &&
                names.insert(name).second && name.find_first_of(",\r\n\"") == std::string::npos,
                "invalid column");
        auto unit = take(field->metadata()->Get("unit"));
        require(i ? (unit == "V" || unit == "A") : (name == "time_s" && unit == "s"), "invalid unit");
        if (i) text += ',';
        text += name;
    }
    text += '\n';
    std::ofstream out(output, std::ios::binary | std::ios::noreplace);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    std::int64_t rows = 0;
    double prior = -1;
    for (int b = 0; b < reader->num_record_batches(); ++b) {
        wf::Batch batch = take(reader->ReadRecordBatch(b));
        require(batch->ValidateFull().ok(), "invalid Arrow batch");
        std::vector<const double*> lanes;
        for (const auto& array : batch->columns()) {
            require(!array->null_count(), "missing sample");
            lanes.push_back(static_cast<const arrow::DoubleArray&>(*array).raw_values());
        }
        for (std::int64_t i = 0; i < batch->num_rows(); ++i) {
            require(rows ? lanes[0][i] > prior : lanes[0][i] == 0, "invalid time");
            prior = lanes[0][i];
            for (size_t j = 0; j < lanes.size(); ++j) {
                if (j) text += ',';
                char buf[64];
                require(std::isfinite(lanes[j][i]), "nonfinite sample");
                auto result = std::to_chars(buf, buf + sizeof buf, lanes[j][i], std::chars_format::general);
                require(result.ec == std::errc{}, "number formatting");
                text.append(buf, result.ptr);
            }
            text += '\n';
            ++rows;
        }
        out.write(text.data(), text.size());
        text.clear();
    }
    require(rows >= 2, "incomplete recording");
    out.close();
    std::cout << rows << " samples, " << reader->num_record_batches() << " batches\n";
}

// WaveDiff --plot-binary carries actual reference values and mismatch bits.
// Never synthesize a second trace when only a solver recording is available.
void comparison(const char* input, const char* output) {
    std::ifstream in(input, std::ios::binary);
    wf::Schema h;
    std::string magic;
    std::uint64_t misses{};
    in >> magic >> h.axis >> h.unit >> h.signal >> misses >> h.delay >> h.samples;
    require(in && magic == "WFAP1" && in.get() == '\n' &&
            std::endian::native == std::endian::little, "expected little-endian WaveDiff WFAP1");
    wf::Writer writer(output, h);
    struct Point { double time, candidate, reference; std::uint64_t mismatch; };
    static_assert(sizeof(Point) == 32);
    std::vector<Point> points(32768);
    std::vector<wf::Knot> knots;
    std::uint64_t seen = 0;
    for (auto left = h.samples; left;) {
        const auto n = std::min<std::uint64_t>(left, points.size());
        require(bool(in.read(reinterpret_cast<char*>(points.data()), n * sizeof(Point))), "truncated plot");
        knots.clear();
        for (size_t i = 0; i < n; ++i) {
            const auto& p = points[i];
            require(p.mismatch <= 1, "invalid comparison flag");
            seen += p.mismatch;
            knots.push_back({p.time, p.candidate, p.reference, p.mismatch != 0});
        }
        writer.append(knots);
        left -= n;
    }
    require(seen == misses && in.peek() == EOF, "inconsistent plot");
    writer.finish();
    wf::Reader check(output);
    std::uint64_t count = 0;
    while (auto batch = check.next()) count += batch->num_rows();
    require(count == h.samples, "WaveformIO readback count");
    std::cout << count << " comparison samples, " << seen << " misses\n";
}
}
int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "csv") readback(argv[2], argv[3]);
    else if (argc == 4 && std::string_view(argv[1]) == "comparison") comparison(argv[2], argv[3]);
    else throw std::runtime_error("spice-wave csv INPUT.arrow NEW.csv | comparison INPUT.wfap NEW.arrow");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
