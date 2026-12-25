#include "tts/filter_pipeline.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>

namespace tts {

std::vector<TextSpan> CompactDiffToSpans(const std::string& in, const std::string& out) {
    std::vector<TextSpan> spans;
    if (in == out) {
        return spans;
    }
    const std::size_t n = in.size();
    const std::size_t m = out.size();
    std::size_t pi = 0;
    std::size_t pj = 0;
    while (pi < n && pj < m && in[pi] == out[pj]) {
        ++pi;
        ++pj;
    }
    if (pi == n && pj == m) {
        return spans;
    }
    if (pi == n) {
        spans.push_back(TextSpan{n, n, pj, m});
        return spans;
    }
    if (pj == m) {
        spans.push_back(TextSpan{pi, n, m, m});
        return spans;
    }
    std::size_t si = n - 1;
    std::size_t sj = m - 1;
    while (si >= pi && sj >= pj && in[si] == out[sj]) {
        --si;
        --sj;
    }
    spans.push_back(TextSpan{pi, si + 1, pj, sj + 1});
    return spans;
}

void ExtendLeadingDollarSign(const std::string& input, const std::string& output, std::vector<TextSpan>* spans) {
    if (spans == nullptr) {
        return;
    }
    for (TextSpan& r : *spans) {
        if (r.in_begin == 0 || r.out_begin == 0) {
            continue;
        }
        if (static_cast<unsigned char>(input[r.in_begin - 1]) != '$' ||
            static_cast<unsigned char>(output[r.out_begin - 1]) != '$') {
            continue;
        }
        --r.in_begin;
        --r.out_begin;
    }
}

TextFilterApplyResult InvertFilterStep(const TextFilterApplyResult& step) {
    TextFilterApplyResult inv;
    inv.input = step.output;
    inv.output = step.input;
    inv.replacements.reserve(step.replacements.size());
    for (const TextSpan& s : step.replacements) {
        inv.replacements.push_back(TextSpan{s.out_begin, s.out_end, s.in_begin, s.in_end});
    }
    return inv;
}

FixedPointRunResult RunFixedPoint(const std::vector<TextFilterPtr>& filters, std::string_view pipeline_input) {
    if (filters.empty()) {
        return {std::string(pipeline_input), {}};
    }
    std::string current(pipeline_input);
    std::vector<TextStep> all_steps;
    for (int round = 0;; ++round) {
        if (round >= kMaxTextFilterRounds) {
            throw std::runtime_error("tts: the text did not settle in " + std::to_string(kMaxTextFilterRounds) +
                                     " rounds of filters: " + current.substr(0, 80));
        }
        bool round_changed = false;
        for (const TextFilterPtr& filter : filters) {
            if (!filter) {
                throw std::runtime_error("tts: null TextFilter in list");
            }
            std::optional<TextFilterApplyResult> applied = filter->Apply(current);
            if (!applied) {
                continue;
            }
            if (applied->input != current) {
                throw std::runtime_error("tts: TextFilter returned input snapshot != current");
            }
            if (applied->output != current) {
                round_changed = true;
            }
            all_steps.push_back(TextStep{filter->Name(), applied->input, applied->output, applied->replacements});
            current = std::move(applied->output);
        }
        if (!round_changed) {
            break;
        }
    }
    return {std::move(current), std::move(all_steps)};
}

std::string HistoryToJson(std::string_view original_input, const std::vector<TextStep>& steps) {
    nlohmann::json j;
    j["original_input"] = std::string(original_input);
    j["version"] = 2;
    j["steps"] = nlohmann::json::array();
    for (const TextStep& st : steps) {
        nlohmann::json rep = nlohmann::json::array();
        for (const TextSpan& s : st.spans) {
            rep.push_back({{"in_begin", s.in_begin},
                           {"in_end", s.in_end},
                           {"out_begin", s.out_begin},
                           {"out_end", s.out_end}});
        }
        j["steps"].push_back(
            {{"name", st.name}, {"input", st.input}, {"output", st.output}, {"replacements", std::move(rep)}});
    }
    return j.dump();
}

std::vector<TextStep> HistoryFromJson(std::string_view json) {
    const nlohmann::json j = nlohmann::json::parse(json);
    if (!j.contains("steps") || !j["steps"].is_array()) {
        throw std::runtime_error("tts filter map: missing steps array");
    }
    std::vector<TextStep> out;
    for (const auto& item : j["steps"]) {
        TextStep st;
        st.name = item.value("name", "");
        st.input = item.at("input").get<std::string>();
        st.output = item.at("output").get<std::string>();
        const nlohmann::json& rep = item.contains("replacements") ? item.at("replacements") : item.at("spans");
        if (!rep.is_array()) {
            throw std::runtime_error("tts filter map: replacements must be a JSON array");
        }
        for (const auto& rep_item : rep) {
            TextSpan s;
            if (rep_item.is_array()) {
                s.in_begin = rep_item.at(0).get<std::size_t>();
                s.in_end = rep_item.at(1).get<std::size_t>();
                s.out_begin = rep_item.at(2).get<std::size_t>();
                s.out_end = rep_item.at(3).get<std::size_t>();
            } else {
                s.in_begin = rep_item.at("in_begin").get<std::size_t>();
                s.in_end = rep_item.at("in_end").get<std::size_t>();
                s.out_begin = rep_item.at("out_begin").get<std::size_t>();
                s.out_end = rep_item.at("out_end").get<std::size_t>();
            }
            st.spans.push_back(s);
        }
        out.push_back(std::move(st));
    }
    return out;
}

}  // namespace tts
