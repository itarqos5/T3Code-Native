#include "highlight.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>

namespace ui {
namespace {

enum class Family { C, Script, Python, Shell, Markup, Css, Sql, Lua, Data, Diff, Unknown };

Family familyOf(std::string name) {
    // "src/app.cpp", "cpp title" and "cpp" all mean the same.
    name = name.substr(0, name.find(' '));
    if (const size_t slash = name.find_last_of("\\/"); slash != std::string::npos)
        name.erase(0, slash + 1);
    if (const size_t dot = name.find_last_of('.'); dot != std::string::npos) name.erase(0, dot + 1);
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto in = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* n) { return name == n; });
    };
    if (in({"c", "h", "cc", "cpp", "hpp", "cxx", "c++", "cs", "csharp", "java", "kt", "kotlin",
            "go", "rs", "rust", "swift", "dart", "scala", "zig", "rc", "glsl", "hlsl", "proto",
            "gd", "gradle", "php"}))
        return Family::C;
    if (in({"js", "jsx", "ts", "tsx", "mjs", "cjs", "javascript", "typescript", "vue", "svelte"}))
        return Family::Script;
    if (in({"py", "python", "pyw", "rb", "ruby"})) return Family::Python;
    if (in({"sh", "bash", "zsh", "shell", "console", "ps1", "powershell", "pwsh", "bat", "cmd",
            "dockerfile", "makefile", "cmake", "cmakelists.txt", "toml", "yaml", "yml", "ini",
            "conf", "env", "gitignore", "r"}))
        return Family::Shell;
    if (in({"html", "htm", "xml", "svg", "xaml", "manifest", "md", "markdown"}))
        return Family::Markup;
    if (in({"css", "scss", "less", "sass"})) return Family::Css;
    if (in({"sql"})) return Family::Sql;
    if (in({"lua", "luau"})) return Family::Lua;
    if (in({"json", "jsonc", "json5"})) return Family::Data;
    if (in({"diff", "patch"})) return Family::Diff;
    return Family::Unknown;
}

const std::set<std::string_view>& keywords(Family family) {
    static const std::set<std::string_view> c = {
        "alignas", "auto", "bool", "break", "case", "catch", "char", "class", "const", "constexpr",
        "continue", "default", "defer", "delete", "do", "double", "else", "enum", "explicit",
        "extends", "extern", "false", "final", "float", "fn", "for", "foreach", "friend", "func",
        "go", "goto", "if", "impl", "implements", "import", "in", "inline", "int", "interface",
        "let", "long", "loop", "match", "mod", "move", "mut", "namespace", "new", "noexcept",
        "null", "nullptr", "operator", "override", "package", "private", "protected", "pub",
        "public", "range", "return", "self", "short", "signed", "sizeof", "static", "struct",
        "super", "switch", "template", "this", "throw", "trait", "true", "try", "type", "typedef",
        "typename", "union", "unsigned", "use", "using", "val", "var", "virtual", "void",
        "volatile", "where", "while", "yield", "chan", "map", "select", "async", "await", "echo",
        "function"};
    static const std::set<std::string_view> script = {
        "as", "async", "await", "break", "case", "catch", "class", "const", "continue", "debugger",
        "declare", "default", "delete", "do", "else", "enum", "export", "extends", "false",
        "finally", "for", "from", "function", "get", "if", "implements", "import", "in",
        "instanceof", "interface", "keyof", "let", "new", "null", "of", "private", "protected",
        "public", "readonly", "return", "satisfies", "set", "static", "super", "switch", "this",
        "throw", "true", "try", "type", "typeof", "undefined", "var", "void", "while", "with",
        "yield"};
    static const std::set<std::string_view> python = {
        "False", "None", "True", "and", "as", "assert", "async", "await", "begin", "break",
        "class", "continue", "def", "del", "do", "elif", "else", "elsif", "end", "except",
        "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "match",
        "module", "nil", "nonlocal", "not", "or", "pass", "raise", "require", "return", "self",
        "try", "unless", "while", "with", "yield"};
    static const std::set<std::string_view> shell = {
        "if", "then", "else", "elif", "fi", "for", "in", "do", "done", "while", "case", "esac",
        "function", "return", "local", "export", "set", "param", "foreach", "true", "false",
        "cd", "echo", "exit", "FROM", "RUN", "COPY", "WORKDIR", "CMD", "ENV", "add_executable",
        "add_library", "target_link_libraries", "project", "cmake_minimum_required", "endif",
        "endforeach", "switch", "try", "catch"};
    static const std::set<std::string_view> sql = {
        "select", "from", "where", "insert", "into", "values", "update", "delete", "create",
        "table", "index", "view", "drop", "alter", "add", "join", "left", "right", "inner",
        "outer", "on", "as", "and", "or", "not", "null", "is", "in", "like", "order", "by",
        "group", "having", "limit", "offset", "union", "all", "distinct", "primary", "key",
        "foreign", "references", "default", "with", "case", "when", "then", "else", "end"};
    static const std::set<std::string_view> lua = {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if",
        "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while",
        "continue", "type", "export"};
    static const std::set<std::string_view> data = {"true", "false", "null"};
    static const std::set<std::string_view> none;
    switch (family) {
        case Family::C: return c;
        case Family::Script: return script;
        case Family::Python: return python;
        case Family::Shell: return shell;
        case Family::Sql: return sql;
        case Family::Lua: return lua;
        case Family::Data: return data;
        default: return none;
    }
}

bool word(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

}  // namespace

std::vector<Piece> highlight(const std::string& s, const std::string& language, ScanState& state) {
    const Family family = familyOf(language);
    std::vector<Piece> out;
    const auto add = [&](size_t from, size_t to, Token token) {
        if (to <= from) return;
        if (!out.empty() && out.back().token == token) out.back().text.append(s, from, to - from);
        else out.push_back({s.substr(from, to - from), token});
    };
    if (family == Family::Diff) {
        add(0, s.size(), s.starts_with("+") ? Token::Added : s.starts_with("-") ? Token::Removed
                         : s.starts_with("@@") ? Token::Comment : Token::Plain);
        return out;
    }
    if (family == Family::Unknown) {
        add(0, s.size(), Token::Plain);
        return out;
    }

    const bool slashes = family == Family::C || family == Family::Script || family == Family::Css;
    const bool hashes = family == Family::Python || family == Family::Shell;
    const bool dashes = family == Family::Sql || family == Family::Lua;
    const bool markup = family == Family::Markup;
    const std::string close = markup ? "-->" : "*/";

    size_t i = 0;
    // The rest of a comment or string opened on an earlier line.
    if (state.comment) {
        const size_t end = s.find(close);
        i = end == std::string::npos ? s.size() : end + close.size();
        state.comment = end == std::string::npos;
        add(0, i, Token::Comment);
    } else if (state.quote) {
        const std::string until = state.quote == '`' ? "`" : std::string(3, state.quote);
        const size_t end = s.find(until);
        i = end == std::string::npos ? s.size() : end + until.size();
        if (end != std::string::npos) state.quote = 0;
        add(0, i, Token::String);
    }

    bool inTag = false;
    while (i < s.size()) {
        const char c = s[i];
        if ((slashes && s.compare(i, 2, "//") == 0 && family != Family::Css) ||
            (hashes && c == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) ||
            (dashes && s.compare(i, 2, "--") == 0) || (family == Family::Data && s.compare(i, 2, "//") == 0)) {
            add(i, s.size(), Token::Comment);
            break;
        }
        if ((slashes && s.compare(i, 2, "/*") == 0) || (markup && s.compare(i, 4, "<!--") == 0)) {
            const size_t end = s.find(close, i + 2);
            const size_t to = end == std::string::npos ? s.size() : end + close.size();
            state.comment = end == std::string::npos;
            add(i, to, Token::Comment);
            i = to;
            continue;
        }
        if (family == Family::Python && (s.compare(i, 3, "\"\"\"") == 0 || s.compare(i, 3, "'''") == 0)) {
            const size_t end = s.find(s.substr(i, 3), i + 3);
            const size_t to = end == std::string::npos ? s.size() : end + 3;
            if (end == std::string::npos) state.quote = c;
            add(i, to, Token::String);
            i = to;
            continue;
        }
        // Prose in markup has apostrophes, so quotes count only inside a tag there.
        const bool quote = c == '"' || (c == '`' && (family == Family::Script || family == Family::C)) ||
                           (c == '\'' && !(family == Family::C && i > 0 && word(s[i - 1])));
        if (quote && (!markup || inTag)) {
            size_t end = i + 1;
            while (end < s.size() && s[end] != c) end += s[end] == '\\' && end + 1 < s.size() ? 2 : 1;
            const bool open = end >= s.size();
            const size_t to = open ? s.size() : end + 1;
            if (open && c == '`') state.quote = '`';
            // A JSON name reads better apart from its value.
            const size_t next = s.find_first_not_of(' ', to);
            const bool name = family == Family::Data && next != std::string::npos && s[next] == ':';
            add(i, to, name ? Token::Function : Token::String);
            i = to;
            continue;
        }
        if (markup && (c == '<' || c == '>')) {
            size_t to = i + 1;
            if (c == '<') {
                if (to < s.size() && s[to] == '/') ++to;
                add(i, to, Token::Plain);
                size_t end = to;
                while (end < s.size() && (word(s[end]) || s[end] == '-' || s[end] == ':')) ++end;
                add(to, end, Token::Keyword);
                inTag = true;
                i = end;
                continue;
            }
            inTag = false;
            add(i, to, Token::Plain);
            i = to;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) && (i == 0 || !word(s[i - 1]))) {
            size_t end = i + 1;
            while (end < s.size() && (word(s[end]) || s[end] == '.')) ++end;
            add(i, end, Token::Number);
            i = end;
            continue;
        }
        if (word(c)) {
            size_t end = i + 1;
            while (end < s.size() && (word(s[end]) || (family == Family::Css && s[end] == '-'))) ++end;
            std::string name = s.substr(i, end - i);
            if (family == Family::Sql)
                for (char& l : name) l = static_cast<char>(std::tolower(static_cast<unsigned char>(l)));
            const size_t next = s.find_first_not_of(' ', end);
            const char after = next == std::string::npos ? '\0' : s[next];
            Token token = Token::Plain;
            if (keywords(family).contains(name)) token = Token::Keyword;
            else if (markup) token = inTag && after == '=' ? Token::Function : Token::Plain;
            else if (family == Family::Css) token = after == ':' ? Token::Function : Token::Plain;
            else if (after == '(') token = Token::Function;
            else if (std::isupper(static_cast<unsigned char>(c)) &&
                     std::any_of(name.begin(), name.end(), [](unsigned char l) { return std::islower(l); }))
                token = Token::Type;
            add(i, end, token);
            i = end;
            continue;
        }
        add(i, i + 1, Token::Plain);
        ++i;
    }
    return out;
}

}  // namespace ui
