// The Kokoro engine: Kokoro-82M v1.0 as ONNX, run by ONNX Runtime.
//
// What the Python `kokoro` package does around the model is ported here: one inference per chunk
// of at most 510 phonemes, the voice's style row chosen by the chunk's length, voice files blended by
// weight, and word times read from the model's own token durations (no alignment model).
#include "kokoro_model.h"

// The ONNX Runtime API is taken from the shared library by name at run time, not through the
// linker: a program that also holds another ONNX Runtime (a static one inside some other library)
// would otherwise hand this code that one's API, of another version.
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#undef ORT_API_MANUAL_INIT

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace tts::internal {
namespace {

constexpr int kStyle = 256;        // floats in one style row

struct VocabEntry {
    char32_t code;
    int id;
};
constexpr VocabEntry kVocab[] = {
#include "kokoro_vocab.inc"

};

// The shared library's own API, found in the library itself (see ORT_API_MANUAL_INIT above).
const OrtApiBase* OrtBase() {
    static const OrtApiBase* const base = [] {
        void* library = nullptr;
#if defined(__APPLE__)
        constexpr const char* kOrtNames[] = {"@rpath/libonnxruntime.1.dylib", "libonnxruntime.1.dylib"};
        constexpr const char* kOrtMissing = "ONNX Runtime library not found: libonnxruntime.1.dylib";
#else
        constexpr const char* kOrtNames[] = {"libonnxruntime.so.1", "libonnxruntime.so"};
        constexpr const char* kOrtMissing = "ONNX Runtime library not found: libonnxruntime.so.1";
#endif
        for (const char* name : kOrtNames) {
            library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (library != nullptr) {
                break;
            }
        }
        if (library == nullptr) {
            throw std::runtime_error(kOrtMissing);
        }
        using GetBase = const OrtApiBase* (*)();
        const auto get = reinterpret_cast<GetBase>(dlsym(library, "OrtGetApiBase"));
        if (get == nullptr) {
            throw std::runtime_error("ONNX Runtime library has no OrtGetApiBase");
        }
        const OrtApiBase* found = get();
        const OrtApi* api = found->GetApi(ORT_API_VERSION);
        if (api == nullptr) {
            throw std::runtime_error(std::string("ONNX Runtime is too old: ") + found->GetVersionString());
        }
        Ort::InitApi(api);
        return found;
    }();
    return base;
}

}  // namespace

struct KokoroModel::Impl {
    explicit Impl(const SynthesizerOptions& options)
        : options_(options) {
        if (options_.model_path.empty() || !std::filesystem::is_regular_file(options_.model_path)) {
            throw std::runtime_error("Kokoro model file not found: " + options_.model_path);
        }
        for (const VocabEntry& entry : kVocab) {
            vocab_[entry.code] = entry.id;
        }
        threads_ = options_.threads > 0
                       ? options_.threads
                       : std::max(1, std::min(4, static_cast<int>(std::thread::hardware_concurrency())));
        identity_.engine = "kokoro";
        const OrtApiBase* base = OrtBase();
        identity_.engine_version = std::string("onnxruntime ") + base->GetVersionString();
        env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_ERROR, "tts");
        identity_.model = std::filesystem::path(options_.model_path).filename().string();
        if (options_.verify_model) {
            identity_.model_sha256 = Sha256File(options_.model_path);
        }
        identity_.settings = "backend=cpu threads=" + std::to_string(threads_);

        Ort::SessionOptions session_options;
        session_options.SetIntraOpNumThreads(threads_);
        session_options.SetInterOpNumThreads(1);
        // The arena keeps every buffer it ever took, and grows with each longer sentence: 1 GB held
        // after a few lines, against 0.4 GB without it. The samples are the same either way.
        session_options.DisableCpuMemArena();
        session_options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        session_ = std::make_unique<Ort::Session>(*env_, options_.model_path.c_str(), session_options);
    }

    // A voice file is rows of 256 floats: row n is the style for a chunk of n + 1 phonemes.
    const std::vector<float>& Pack(const std::string& name) {
        auto it = packs_.find(name);
        if (it != packs_.end()) {
            return it->second;
        }
        const std::string path = (std::filesystem::path(options_.voices_dir) / (name + ".bin")).string();
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            throw std::runtime_error("voice file not found: " + path);
        }
        const std::streamsize bytes = in.tellg();
        if (bytes <= 0 || bytes % (kStyle * sizeof(float)) != 0) {
            throw std::runtime_error("voice file has an unexpected size: " + path);
        }
        std::vector<float> pack(static_cast<std::size_t>(bytes) / sizeof(float));
        in.seekg(0);
        in.read(reinterpret_cast<char*>(pack.data()), bytes);
        return packs_.emplace(name, std::move(pack)).first->second;
    }

    std::vector<float> Blend(const std::vector<VoiceFile>& files) {
        std::lock_guard<std::mutex> lock(mutex_);
        double total = 0.0;
        for (const VoiceFile& file : files) {
            total += file.weight;
        }
        std::vector<float> out;
        for (const VoiceFile& file : files) {
            const std::vector<float>& pack = Pack(file.name);
            if (out.empty()) {
                out.assign(pack.size(), 0.0f);
            } else if (out.size() != pack.size()) {
                throw std::runtime_error("voice files of different sizes cannot be blended");
            }
            // The same arithmetic as the Python code: pack * (weight / total), summed in order.
            const float scale = static_cast<float>(file.weight / total);
            for (std::size_t i = 0; i < pack.size(); ++i) {
                out[i] += pack[i] * scale;
            }
        }
        return out;
    }

    void Infer(const std::u32string& phonemes, const std::vector<float>& pack, double speed,
               std::vector<float>* samples, std::vector<long>* durations) {
        std::vector<std::int64_t> ids;
        ids.push_back(0);
        for (char32_t c : phonemes) {
            const auto it = vocab_.find(c);
            if (it != vocab_.end()) {
                ids.push_back(it->second);  // a character the model does not know is skipped
            }
        }
        ids.push_back(0);
        const std::size_t rows = pack.size() / kStyle;
        const std::size_t row = std::min(rows - 1, phonemes.size() - 1);
        std::array<float, kStyle> style{};
        std::copy_n(pack.begin() + static_cast<std::ptrdiff_t>(row * kStyle), kStyle, style.begin());
        std::array<float, 1> speed_value{static_cast<float>(speed)};

        const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const std::array<std::int64_t, 2> ids_shape{1, static_cast<std::int64_t>(ids.size())};
        const std::array<std::int64_t, 2> style_shape{1, kStyle};
        const std::array<std::int64_t, 1> speed_shape{1};
        std::array<Ort::Value, 3> inputs{
            Ort::Value::CreateTensor<std::int64_t>(memory, ids.data(), ids.size(), ids_shape.data(), 2),
            Ort::Value::CreateTensor<float>(memory, style.data(), style.size(), style_shape.data(), 2),
            Ort::Value::CreateTensor<float>(memory, speed_value.data(), 1, speed_shape.data(), 1)};
        const char* const input_names[] = {"input_ids", "style", "speed"};
        const char* const output_names[] = {"waveform", "durations"};
        std::lock_guard<std::mutex> lock(run_mutex_);
        std::vector<Ort::Value> outputs =
            session_->Run(Ort::RunOptions{nullptr}, input_names, inputs.data(), inputs.size(), output_names, 2);
        {
            const auto info = outputs[0].GetTensorTypeAndShapeInfo();
            const float* data = outputs[0].GetTensorData<float>();
            samples->insert(samples->end(), data, data + info.GetElementCount());
        }
        if (durations != nullptr) {
            const auto info = outputs[1].GetTensorTypeAndShapeInfo();
            const std::size_t count = info.GetElementCount();
            durations->clear();
            if (info.GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
                const std::int64_t* data = outputs[1].GetTensorData<std::int64_t>();
                durations->assign(data, data + count);
            } else {
                const float* data = outputs[1].GetTensorData<float>();
                for (std::size_t i = 0; i < count; ++i) {
                    durations->push_back(std::lround(data[i]));
                }
            }
        }
    }

    SynthesizerOptions options_;
    Identity identity_;
    int threads_ = 1;
    std::unique_ptr<Ort::Env> env_;
    std::unique_ptr<Ort::Session> session_;
    std::unordered_map<char32_t, int> vocab_;
    std::mutex mutex_;      // voices
    std::mutex run_mutex_;  // one inference at a time
    std::map<std::string, std::vector<float>> packs_;
};

KokoroModel::KokoroModel(const SynthesizerOptions& options) : impl_(std::make_unique<Impl>(options)) {}
KokoroModel::~KokoroModel() = default;
const Identity& KokoroModel::GetIdentity() const { return impl_->identity_; }
std::vector<float> KokoroModel::Blend(const std::vector<VoiceFile>& files) { return impl_->Blend(files); }
void KokoroModel::Infer(const std::u32string& phonemes, const std::vector<float>& pack, double speed,
                        std::vector<float>* samples, std::vector<long>* durations) {
    impl_->Infer(phonemes, pack, speed, samples, durations);
}

}  // namespace tts::internal
