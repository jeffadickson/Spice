// Raw transient extension to WaveformIO. Its v1 analog comparison schema
// requires a known length and a real reference. Neither exists at solve time.
#include "waveform_api.hpp"
#include "arrow_wave.hpp"
#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/ipc/api.h>
#include <filesystem>
#include <random>
#include <set>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
namespace fs = std::filesystem;
namespace wf = waveio::columnar;
void check(const arrow::Status& status) {
    if (!status.ok()) throw std::runtime_error(status.ToString());
}
template<class T> T take(arrow::Result<T> value) {
    check(value.status());
    return std::move(value).ValueOrDie();
}

// The private staging directory is adjacent to the destination so publication
// stays on one volume. Never delete a destination owned by another producer.
struct Recording {
    fs::path destination, staging;
    std::shared_ptr<arrow::io::FileOutputStream> file;
    std::shared_ptr<arrow::Schema> schema;
    std::shared_ptr<arrow::ipc::RecordBatchWriter> writer;
    ~Recording() {
        writer.reset();
        file.reset();
        if (!staging.empty()) {
            std::error_code ignored;
            fs::remove(staging / "data", ignored);
            fs::remove(staging, ignored);
        }
    }
    void open(const char* path, size_t width, const char* const* names, const char* const* units) {
        destination = fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(path)));
        if (fs::exists(destination)) throw std::runtime_error("destination already exists");
        arrow::FieldVector fields;
        std::set<std::string> seen;
        for (size_t i = 0; i < width; ++i) {
            if (!seen.emplace(names[i]).second || !*names[i] || !*units[i])
                throw std::runtime_error("invalid transient descriptor");
            fields.push_back(arrow::field(names[i], arrow::float64(), false,
                arrow::key_value_metadata({"unit"}, {units[i]})));
        }
        schema = arrow::schema(fields, arrow::key_value_metadata({"spice.transient"}, {"1"}));
        fs::path temp = destination;
        temp += "." + std::to_string(std::random_device{}()) + ".partial";
        if (!fs::create_directory(temp)) throw std::runtime_error("staging collision");
        staging = temp;
        const auto utf = (temp / "data").u8string();
        file = take(arrow::io::FileOutputStream::Open(std::string(utf.begin(),utf.end())));
        writer = take(arrow::ipc::MakeFileWriter(file, schema));
    }
    void append(size_t rows, const double* const* lanes) {
        arrow::ArrayVector arrays;
        for (int i = 0; i < schema->num_fields(); ++i) {
            // Borrowed memory remains valid through the synchronous IPC call.
            auto bytes = arrow::Buffer::Wrap(lanes[i], rows);
            arrays.push_back(std::make_shared<arrow::DoubleArray>(rows, bytes));
        }
        wf::Batch batch = arrow::RecordBatch::Make(schema, rows, std::move(arrays));
        check(writer->WriteRecordBatch(*batch));
    }
    void finish() {
        check(writer->Close());
        writer.reset();
        check(file->Close());
        file.reset();
#ifdef _WIN32
        // Windows rename with no replacement, including on exFAT.
        if (!MoveFileW((staging / "data").c_str(), destination.c_str()))
            throw std::runtime_error("cannot publish Arrow file");
#else
        fs::create_hard_link(staging / "data", destination);
#endif
    }
};
template<class F> int boundary(char* error, size_t length, F fn) noexcept {
    try { fn(); return 1; }
    catch (const std::exception& e) { std::snprintf(error, length, "%s", e.what()); }
    catch (...) { std::snprintf(error, length, "WaveformIO failure"); }
    return 0;
}
const SpiceArrowV1 api{
    [](const char* path, size_t width, const char* const* names, const char* const* units,
       char* error, size_t length) -> void* {
        std::unique_ptr<Recording> state;
        if (!boundary(error, length, [&]{
            state = std::make_unique<Recording>();
            state->open(path, width, names, units);
        })) return nullptr;
        return state.release();
    },
    [](void* handle, size_t rows, const double* const* lanes, char* error, size_t length) {
        return boundary(error, length, [&]{ static_cast<Recording*>(handle)->append(rows, lanes); });
    },
    [](void* handle, char* error, size_t length) {
        return boundary(error, length, [&]{ static_cast<Recording*>(handle)->finish(); });
    },
    [](void* handle) { delete static_cast<Recording*>(handle); }
};
}
#ifdef _WIN32
extern "C" __declspec(dllexport)
#else
extern "C"
#endif
const SpiceArrowV1* spice_arrow_v1() { return &api; }
