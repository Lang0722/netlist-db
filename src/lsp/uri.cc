// The paths of `file:` URIs, and the forms of a path.
#include "lsp/uri.h"

#include <filesystem>
#include <system_error>

namespace spice::lsp {

namespace {

namespace fs = std::filesystem;

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percent_decode(std::string_view text) {
    std::string out;
    for (std::size_t k = 0; k < text.size(); ++k) {
        if (text[k] == '%' && k + 2 < text.size() && hex_digit(text[k + 1]) >= 0 &&
            hex_digit(text[k + 2]) >= 0) {
            out += static_cast<char>(hex_digit(text[k + 1]) * 16 + hex_digit(text[k + 2]));
            k += 2;
        } else {
            out += text[k];
        }
    }
    return out;
}

bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool is_alnum(char c) { return is_alpha(c) || (c >= '0' && c <= '9'); }

} // namespace

bool path_of_uri(std::string_view uri, std::string& path) {
    constexpr std::string_view kScheme = "file://";
    if (uri.substr(0, kScheme.size()) != kScheme) return false;
    std::string_view rest = uri.substr(kScheme.size());
    // (the authority, usually empty, ends at the first `/`)
    std::size_t slash = rest.find('/');
    if (slash == std::string_view::npos) return false;
    path = percent_decode(rest.substr(slash));
    // `/c:/dir` is `c:/dir` on Windows
    if (path.size() > 2 && path[0] == '/' && is_alpha(path[1]) && path[2] == ':') path.erase(0, 1);
    return true;
}

std::string uri_of(const std::string& path) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string uri = "file://";
    if (path.empty() || (path[0] != '/' && path[0] != '\\')) uri += '/';
    for (char c : path) {
        unsigned char b = static_cast<unsigned char>(c);
        if (c == '\\') {
            uri += '/';
        } else if (is_alnum(c) || std::string_view("/-._~").find(c) != std::string_view::npos) {
            uri += c;
        } else {
            uri += '%';
            uri += kHex[b >> 4];
            uri += kHex[b & 0xF];
        }
    }
    return uri;
}

std::string canonical(const std::string& path) {
    std::error_code error;
    fs::path found = fs::canonical(path, error);
    return error ? path : found.string();
}

std::string normal(const std::string& path) {
    fs::path found = fs::path(path).lexically_normal();
    // (`a/.` is `a`, not `a/`)
    if (found.has_relative_path() && !found.has_filename()) found = found.parent_path();
    return found.string();
}

bool path_before(const std::string& a, const std::string& b) {
    return fs::path(a).compare(fs::path(b)) < 0;
}

} // namespace spice::lsp
