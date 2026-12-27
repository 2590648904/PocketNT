#include "glsl_es.hpp"

#include <cctype>
#include <cstring>
#include <sstream>

namespace pntgl {

namespace {

bool starts_with_word(const std::string& line, size_t pos, const char* word) {
    const size_t len = std::strlen(word);
    if (pos + len > line.size()) return false;
    if (line.compare(pos, len, word) != 0) return false;
    if (pos + len < line.size() && (std::isalnum(static_cast<unsigned char>(line[pos + len])) || line[pos + len] == '_')) {
        return false;
    }
    return true;
}

std::string replace_token(const std::string& text, const char* from, const char* to) {
    const size_t flen = std::strlen(from);
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        const bool at_boundary = (i == 0) || !(std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_');
        if (at_boundary && starts_with_word(text, i, from)) {
            out.append(to);
            i += flen;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

bool is_ident_boundary(const std::string& s, size_t pos, size_t len) {
    if (pos > 0 && (std::isalnum(static_cast<unsigned char>(s[pos - 1])) || s[pos - 1] == '_')) return false;
    if (pos + len < s.size() && (std::isalnum(static_cast<unsigned char>(s[pos + len])) || s[pos + len] == '_')) return false;
    return true;
}

bool contains_word(const std::string& s, const char* word) {
    const size_t len = std::strlen(word);
    size_t pos = 0;
    while ((pos = s.find(word, pos)) != std::string::npos) {
        if (is_ident_boundary(s, pos, len)) return true;
        pos += len;
    }
    return false;
}

}  // namespace

std::string translate_glsl_to_es3(const std::string& src, bool is_fragment) {
    if (src.empty()) return src;

    std::istringstream in(src);
    std::string line;
    int version = 0;
    bool is_es = false;
    bool has_version = false;
    bool has_precision = false;
    bool uses_frag_color = false;
    std::string header_prefix;
    std::string body;

    bool seen_non_empty = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = 0;
        while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) ++first;

        if (!has_version && !seen_non_empty && first < line.size() && line[first] == '#') {
            if (starts_with_word(line, first, "#version")) {
                has_version = true;
                size_t p = first + 8;
                while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
                while (p < line.size() && std::isdigit(static_cast<unsigned char>(line[p]))) {
                    version = version * 10 + (line[p] - '0');
                    ++p;
                }
                while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
                if (starts_with_word(line, p, "es")) is_es = true;
                // Already ES 3.x: keep source untouched.
                if (is_es && version >= 300) return src;
                seen_non_empty = true;
                continue;
            }
        }
        if (first < line.size() && !(line.compare(first, 2, "//") == 0)) {
            seen_non_empty = true;
        }
        if (starts_with_word(line, first, "precision")) has_precision = true;
        if (is_fragment && contains_word(line, "gl_FragColor")) uses_frag_color = true;

        if (!has_version && !seen_non_empty) {
            header_prefix += line;
            header_prefix.push_back('\n');
        } else {
            body += line;
            body.push_back('\n');
        }
    }

    // Legacy GLSL 1.10 / 1.20 qualifiers.
    if (version == 0 || version < 130) {
        if (!is_fragment) {
            body = replace_token(body, "attribute", "in");
            body = replace_token(body, "varying", "out");
        } else {
            body = replace_token(body, "varying", "in");
            if (uses_frag_color) {
                body = replace_token(body, "gl_FragColor", "pnt_FragColor");
            }
        }
    }

    std::string out = header_prefix;
    out += "#version 300 es\n";
    if (is_fragment && !has_precision) {
        out += "precision highp float;\n";
        out += "precision highp int;\n";
    }
    if (is_fragment && uses_frag_color) {
        out += "out vec4 pnt_FragColor;\n";
    }
    out += body;
    return out;
}

}  // namespace pntgl
