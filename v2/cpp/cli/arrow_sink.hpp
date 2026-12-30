#pragma once
#include "analysis/analyses.hpp"
#include "waveform_api.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace spice::cli {
// Keep the GCC WaveformIO library isolated from the MSVC solver. Only
// an explicitly configured, trusted absolute path can load executable code.
class ArrowSink final : public analysis::TransientSink {
    struct Module {
#ifdef _WIN32
        HMODULE handle{};
        ~Module() { if (handle) FreeLibrary(handle); }
#else
        void* handle{};
        ~Module() { if (handle) dlclose(handle); }
#endif
    } module_;
    const SpiceArrowV1* api_{};
    void* stream_{};
    const WfTransientBuffersV1* buffers_{};
    std::vector<double> fallback_;
    double* data_{};
    std::size_t width_{};
    std::vector<const double*> columns_;
    std::size_t capacity_{}, rows_{};
    double prior_{-1.0};
    char error_[512]{};

    core::Diagnostic flush() {
        if (!rows_) return core::Diagnostic::success();
        const bool ok = buffers_ ? buffers_->submit(stream_, rows_, error_, sizeof error_)
                                 : api_->append(stream_, rows_, columns_.data(), error_, sizeof error_);
        if (buffers_) data_ = nullptr;
        if (!ok)
            return core::Diagnostic::error(core::StatusCode::ResourceExhausted, error_);
        rows_ = 0;
        return core::Diagnostic::success();
    }
public:
    ArrowSink(const ArrowSink&) = delete;
    ArrowSink& operator=(const ArrowSink&) = delete;
    ArrowSink(const std::string& path, std::span<const core::SignalDescriptor> signals) {
        // Both versioned tables share the same C layout. Never silently
        // substitute a plain writer when compression was requested.
        const char* codec = std::getenv("SPICE_WAVEFORMIO_CODEC");
        const bool compressed = codec && std::strcmp(codec, "zstd") == 0;
        if (codec && *codec && !compressed && std::strcmp(codec, "plain") != 0)
            throw std::runtime_error("SPICE_WAVEFORMIO_CODEC must be plain or zstd");
        const char* writer = compressed ? "wf_transient_zstd_v1" : "wf_transient_v1";
#ifdef _WIN32
        wchar_t location[32768];
        const auto size = GetEnvironmentVariableW(L"SPICE_WAVEFORMIO", location, 32768);
        if (!size || size >= 32768 || !std::filesystem::path(location).is_absolute())
            throw std::runtime_error("set SPICE_WAVEFORMIO to the absolute provider path");
        module_.handle = LoadLibraryExW(location, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        auto symbol = module_.handle ? GetProcAddress(module_.handle, writer) : nullptr;
        auto extension = symbol ? GetProcAddress(module_.handle, "wf_transient_buffers_v1") : nullptr;
        if (!symbol && module_.handle && !compressed)
            symbol = GetProcAddress(module_.handle, "spice_arrow_v1");
#else
        const auto* location = std::getenv("SPICE_WAVEFORMIO");
        if (!location || !std::filesystem::path(location).is_absolute())
            throw std::runtime_error("set SPICE_WAVEFORMIO to the absolute provider path");
        module_.handle = dlopen(location, RTLD_LOCAL | RTLD_NOW);
        auto symbol = module_.handle ? dlsym(module_.handle, writer) : nullptr;
        auto extension = symbol ? dlsym(module_.handle, "wf_transient_buffers_v1") : nullptr;
        if (!symbol && module_.handle && !compressed)
            symbol = dlsym(module_.handle, "spice_arrow_v1");
#endif
        if (!symbol) throw std::runtime_error("cannot load requested WaveformIO codec, provider or Arrow dependencies");
        decltype(&spice_arrow_v1) entry{};
        static_assert(sizeof entry == sizeof symbol);
        std::memcpy(&entry, &symbol, sizeof entry);
        api_ = entry();
        if (!api_ || !api_->open || !api_->append || !api_->finish || !api_->release)
            throw std::runtime_error("incomplete WaveformIO provider");
        std::vector<const char*> names{"time_s"}, units{"s"};
        for (const auto& signal : signals) {
            names.push_back(signal.id.c_str());
            units.push_back(signal.si_unit.c_str());
        }
        // At most 32K rows or roughly 8 MiB, whichever comes first.
        capacity_ = std::clamp<std::size_t>(1048576 / names.size(), 1, 32768);
        width_ = names.size();
        if (extension) {
            decltype(&wf_transient_buffers_v1) get_buffers{};
            static_assert(sizeof get_buffers == sizeof extension);
            std::memcpy(&get_buffers, &extension, sizeof extension);
            buffers_ = get_buffers();
            if (!buffers_ || !buffers_->acquire || !buffers_->submit)
                throw std::runtime_error("incomplete WaveformIO buffer interface");
        } else {
            fallback_.resize(capacity_ * width_);
            data_ = fallback_.data();
            for (std::size_t i = 0; i < width_; ++i) columns_.push_back(data_ + i * capacity_);
        }
        stream_ = api_->open(path.c_str(), names.size(), names.data(), units.data(), error_, sizeof error_);
        if (!stream_) throw std::runtime_error(error_);
    }
    bool uses_buffers() const noexcept { return buffers_ != nullptr; }
    ~ArrowSink() override { if (stream_) api_->release(stream_); }
    core::Diagnostic accept(double t, std::span<const double> values) override {
        if (values.size() + 1 != width_ || !std::isfinite(t) || t <= prior_ || t < 0.0)
            return core::Diagnostic::error(core::StatusCode::InvalidArgument, "invalid Arrow sample");
        // Acquire lazily so an exact multiple never leaves an empty lease.
        if (!data_) {
            data_ = buffers_->acquire(stream_, width_, capacity_, error_, sizeof error_);
            if (!data_) return core::Diagnostic::error(core::StatusCode::ResourceExhausted, error_);
        }
        prior_ = t;
        data_[rows_] = t;
        for (std::size_t j = 0; j < values.size(); ++j) {
            if (!std::isfinite(values[j]))
                return core::Diagnostic::error(core::StatusCode::NumericalFailure, "nonfinite Arrow signal");
            data_[(j + 1) * capacity_ + rows_] = values[j];
        }
        return ++rows_ == capacity_ ? flush() : core::Diagnostic::success();
    }
    void finish() {
        if (auto d = flush(); !d.ok()) throw std::runtime_error(d.message);
        if (!api_->finish(stream_, error_, sizeof error_)) throw std::runtime_error(error_);
    }
};
} // namespace spice::cli
