#pragma once
// Repair unbalanced ')' at line ends from indentation (`tersel fix`).
//
// The parentheses are kept as written; only line ends that contradict the indentation change:
//   missing: a list opened on a line with indent I is closed before a line with indent <= I
//   extra:   lines at the same indent (with no shallower line between) share a parent, and a deeper
//            line belongs to the list that starts the previous line; if the previous line's trailing
//            ')' closed that parent, those ')' are extra
// Text other than line-end ')' is preserved byte for byte.

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace ailang {

struct IndentFix {
    struct Edit {
        size_t line;
        int delta;  // > 0: ')' added, < 0: ')' removed
    };
    std::string text;
    std::vector<Edit> edits;  // empty: nothing to repair from indentation
};

inline IndentFix fix_line_end_parens(const std::string& src) {
    struct Open { size_t id; size_t indent; };
    struct Line {
        size_t begin, end;      // [begin, end) without the newline
        size_t tail;            // the trailing run of ')' starts here (== end of the last other token)
        size_t tail_end;        // one past the last trailing ')'
        size_t indent = 0;
        size_t first_list = 0;  // id of the list that starts the line (0: none)
        int written = 0;        // ')' in the trailing run as written
        int wanted = 0;         // ')' it should have
    };
    IndentFix out;
    out.text = src;
    std::vector<Line> lines;               // every physical line
    std::vector<Open> stack, closed;       // closed: popped by the previous code line's trailing run, in order
    std::map<size_t, size_t> parent_at;    // indent -> parent list id (0: top level)
    size_t next_id = 0;
    size_t prev = std::string::npos;       // previous line that holds code

    for (size_t begin = 0; begin < src.size();) {
        size_t end = src.find('\n', begin);
        if (end == std::string::npos) end = src.size();
        Line ln{begin, end, begin, begin};
        const size_t next_begin = end + 1;

        // Tokens: positions of '(' and ')' outside strings and comments, and the end of the last token.
        struct Tok { char c; size_t pos; };
        std::vector<Tok> parens;
        size_t first = std::string::npos;
        size_t p = begin, last_other_end = begin;
        while (p < end) {
            const char c = src[p];
            if (c == ' ' || c == '\t' || c == '\r') { ++p; continue; }
            if (c == ';') break;
            if (first == std::string::npos) first = p;
            if (c == '"') {
                ++p;
                while (p < end && src[p] != '"') p += (src[p] == '\\') ? 2 : 1;
                if (p >= end) return out;  // a string runs over the line end: leave the file alone
                ++p;
                last_other_end = p;
            } else if (c == '(' || c == ')') {
                parens.push_back({c, p});
                ++p;
                if (c == '(') last_other_end = p;
            } else {
                ++p;
                last_other_end = p;
            }
        }
        if (first == std::string::npos) {
            lines.push_back(ln);
            begin = next_begin;
            continue;
        }
        for (size_t i = begin; i < first; ++i) ln.indent = src[i] == '\t' ? (ln.indent / 4 + 1) * 4 : ln.indent + 1;
        const size_t x = ln.indent;
        size_t body = parens.size();
        while (body > 0 && parens[body - 1].c == ')' && parens[body - 1].pos >= last_other_end) --body;
        ln.written = static_cast<int>(parens.size() - body);
        ln.tail = std::max(first, last_other_end);
        ln.tail_end = ln.written ? parens.back().pos + 1 : ln.tail;

        if (src[first] != ')') {
            parent_at.erase(parent_at.upper_bound(x), parent_at.end());
            size_t want = 0;
            auto known = parent_at.find(x);
            if (known != parent_at.end()) want = known->second;
            else if (prev != std::string::npos && x > lines[prev].indent) want = lines[prev].first_list;
            if (want != 0) {
                size_t k = 0;
                while (k < closed.size() && closed[k].id != want) ++k;
                if (k < closed.size()) {
                    for (size_t i = closed.size(); i-- > k;) {
                        stack.push_back(closed[i]);
                        --lines[prev].wanted;
                    }
                }
            }
            while (!stack.empty() && stack.back().indent >= x) {
                stack.pop_back();
                ++lines[prev].wanted;
            }
            parent_at[x] = stack.empty() ? 0 : stack.back().id;
        }
        for (size_t i = 0; i < body; ++i) {
            if (parens[i].c == '(') {
                stack.push_back({++next_id, x});
                if (parens[i].pos == first) ln.first_list = next_id;
            } else if (!stack.empty()) {
                stack.pop_back();
            }
        }
        closed.clear();
        for (int i = 0; i < ln.written && !stack.empty(); ++i) {
            closed.push_back(stack.back());
            stack.pop_back();
            ++ln.wanted;
        }
        prev = lines.size();
        lines.push_back(ln);
        begin = next_begin;
    }
    if (prev == std::string::npos) return out;
    lines[prev].wanted += static_cast<int>(stack.size());

    std::string text;
    size_t copied = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line& ln = lines[i];
        if (ln.wanted == ln.written) continue;
        text.append(src, copied, ln.tail - copied);
        text.append(static_cast<size_t>(std::max(0, ln.wanted)), ')');
        copied = ln.tail_end;
        out.edits.push_back({i + 1, ln.wanted - ln.written});
    }
    text.append(src, copied, std::string::npos);
    if (!out.edits.empty()) out.text = std::move(text);
    return out;
}

} // namespace ailang
