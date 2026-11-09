#pragma once
// Parsing of the statistics that `ltlsynt --csv=FILE` writes: one header
// line, then one data line per solved formula.  Columns are looked up by
// name, since the set of columns depends on ltlsynt's options.
//
// Timing columns (seconds, wall clock, measured by ltlsynt itself):
//   total_time      everything from the parsed formula to the verdict:
//                   simplification, decomposition, bypass, translation,
//                   splitting, paritizing, solving.  Process start-up,
//                   reading/parsing the formula are NOT included.
//   sum_trans_time  LTL -> deterministic automaton (summed over sub-specs)
//   sum_split_time  automaton -> game arena
//   sum_todpa_time  -> deterministic parity (paritize)
//   sum_solve_time  parity game solving
// The difference total - (trans + split + todpa + solve) is ltlsynt's own
// pre-processing (simplification, decomposition, bypass checks).

#include <map>
#include <string>
#include <vector>

struct LtlsyntCsv {
    bool ok = false;                          // header and data row found
    std::map<std::string, std::string> fields;

    bool has(const std::string& key) const { return fields.count(key) > 0; }

    std::string get(const std::string& key, const std::string& dflt = "") const {
        auto it = fields.find(key);
        return it == fields.end() ? dflt : it->second;
    }

    // A seconds column converted to milliseconds; -1 if absent or invalid.
    double ms(const std::string& key) const {
        auto it = fields.find(key);
        if (it == fields.end()) return -1;
        try { return std::stod(it->second) * 1000.0; } catch (...) { return -1; }
    }
};

// Split one CSV line, honouring double quotes ("" inside quotes is a quote).
inline std::vector<std::string> split_csv_line(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (quoted) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; ++i; }
            else if (c == '"') quoted = false;
            else cur += c;
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            out.push_back(cur); cur.clear();
        } else if (c != '\r' && c != '\n') {
            cur += c;
        }
    }
    out.push_back(cur);
    return out;
}

// Parse the first data row of ltlsynt's CSV output.
inline LtlsyntCsv parse_ltlsynt_csv(const std::string& text) {
    LtlsyntCsv res;
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(start, nl - start);
        if (!line.empty() && line != "\r") lines.push_back(line);
        start = nl + 1;
    }
    // The header is the line that starts with "source" (ltlsynt's first
    // column); anything before it (e.g. other stderr output) is skipped.
    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        if (lines[i].rfind("source", 0) != 0) continue;
        std::vector<std::string> head = split_csv_line(lines[i]);
        std::vector<std::string> data = split_csv_line(lines[i + 1]);
        if (data.size() != head.size()) return res;
        for (size_t k = 0; k < head.size(); ++k) res.fields[head[k]] = data[k];
        res.ok = true;
        return res;
    }
    return res;
}
