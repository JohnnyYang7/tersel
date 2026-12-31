// Tersel (formerly AILang) CLI Entrypoint (check, test, run, build, fmt, fix, patch, --version, --help)
// Compatible with both g++ (MinGW-w64 / Linux) and MSVC (Visual Studio).

#include "ast.hpp"
#include "parser.hpp"
#include "typecheck.hpp"
#include "vm.hpp"
#include "codegen.hpp"
#include "guide.hpp"
#include "indent_fix.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace {

// v0.7: link arguments are spliced into a shell command, so only allow a conservative character set.
bool is_safe_link_token(const std::string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '+' || c == '/' || c == '\\' ||
            c == ':' || c == '=' || c == ',')
            continue;
        return false;
    }
    return true;
}

std::string lower_ext(const std::filesystem::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// Translate one (link "...") / --link entry into g++ arguments.
//  - "-l..." / "-L..." etc.          -> passed through as-is (placed after inputs, for static linking order)
//  - existing file (relative to the source file's directory, then cwd):
//      .c                            -> collected in c_srcs; compiled separately as C (g++ -x c -c)
//      .cpp/.cc/.cxx/.o/.obj/.a/.lib -> passed as an input file
//  - otherwise a bare library name   -> -l<name>
void add_link_arg(const std::string& lk, const std::filesystem::path& base_dir,
                  std::vector<std::filesystem::path>& c_srcs,
                  std::vector<std::string>& src_args, std::vector<std::string>& lib_args) {
    if (!is_safe_link_token(lk)) throw std::runtime_error("Unsafe characters in link entry: " + lk);
    if (lk[0] == '-') {
        lib_args.push_back(lk);
        return;
    }
    const std::filesystem::path cand(lk);
    std::filesystem::path found;
    if (cand.is_absolute()) {
        if (std::filesystem::is_regular_file(cand)) found = cand;
    } else if (std::filesystem::is_regular_file(base_dir / cand)) {
        found = base_dir / cand;
    } else if (std::filesystem::is_regular_file(cand)) {
        found = cand;
    }
    const std::string ext = lower_ext(cand);
    const bool looks_like_file = ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx" ||
                                 ext == ".o" || ext == ".obj" || ext == ".a" || ext == ".lib";
    if (!found.empty()) {
        if (ext == ".c") c_srcs.push_back(found);
        else src_args.push_back("\"" + found.string() + "\"");
        return;
    }
    if (looks_like_file)
        throw std::runtime_error("link file not found: " + lk + " (searched " + base_dir.string() + " and cwd)");
    if (lk.find('/') != std::string::npos || lk.find('\\') != std::string::npos)
        throw std::runtime_error("link path not found: " + lk);
    lib_args.push_back("-l" + lk);
}

void print_usage(std::ostream& os) {
    os << ailang::tersel_version_string() << "\n"
       << "Usage:\n"
       << "  tersel <check|test|run|fmt|fix> <file>\n"
       << "  tersel build <file> <output_exe> [--link <file_or_lib>] [-l<lib>] [-L<dir>]\n"
       << "  tersel patch <file> <fn_name> <patch_file_or_sexpr>\n"
       << "  tersel guide\n"
       << "  tersel --version | --help\n"
       << "\n"
       << "Notes:\n"
       << "  guide prints a short language reference to give to an AI model that writes Tersel.\n"
       << "  fix repairs unbalanced ')' at line ends from the indentation, if the result passes check.\n"
       << "  check/test/run/fmt/fix/patch use the built-in VM and need no C++ compiler.\n"
       << "  build (AOT) needs a C++17 compiler: g++ by default, or set TERSEL_CXX\n"
       << "  (e.g. TERSEL_CXX=clang++ or a full path to g++).\n";
}

// v0.7.1: run a shell command. cmd.exe strips the first and last quote of a /c line that
// starts with a quote, so wrap the whole command once more on Windows.
int run_shell(const std::string& cmd) {
#ifdef _WIN32
    return std::system(("\"" + cmd + "\"").c_str());
#else
    return std::system(cmd.c_str());
#endif
}

// v0.7.1: C++ compiler used by `tersel build` (TERSEL_CXX or g++), quoted for the shell.
std::string resolve_cxx(bool& from_env) {
    const char* env = std::getenv("TERSEL_CXX");
    from_env = env != nullptr && *env != '\0';
    std::string cxx = from_env ? std::string(env) : std::string("g++");
    for (unsigned char c : cxx) {
        if (std::isalnum(c) || c == '_' || c == '-' || c == '.' || c == '+' || c == '/' || c == '\\' ||
            c == ':' || c == ' ' || c == '(' || c == ')')
            continue;
        throw std::runtime_error("Unsafe characters in TERSEL_CXX: " + cxx);
    }
    return "\"" + cxx + "\"";
}

// v0.7.1: fail fast with install guidance when the AOT compiler is missing.
void require_cxx(const std::string& cxx_q, bool from_env) {
#ifdef _WIN32
    const std::string probe = cxx_q + " --version > NUL 2>&1";
#else
    const std::string probe = cxx_q + " --version > /dev/null 2>&1";
#endif
    if (run_shell(probe) == 0) return;
    std::ostringstream m;
    m << "`tersel build` (AOT) requires a C++17 compiler, but " << cxx_q
      << (from_env ? " (from TERSEL_CXX)" : "") << " was not found or could not run.\n"
      << "  Windows: install MinGW-w64 g++ (e.g. WinLibs or MSYS2) and add its bin folder to PATH\n"
      << "  Linux:   sudo apt install g++   (or your distribution's equivalent)\n"
      << "  macOS:   xcode-select --install   (provides clang++, also invoked as g++)\n"
      << "  Or set TERSEL_CXX to the compiler to use (e.g. clang++, or a full path to g++).\n"
      << "  The VM commands (check/test/run/fmt) work without a C++ compiler.";
    throw std::runtime_error(m.str());
}

// `tersel fix`: the line-end ')' repair, kept only if the repaired module passes the full check.
bool find_paren_fix(const std::string& path, const std::string& src, ailang::IndentFix& fix) {
    fix = ailang::fix_line_end_parens(src);
    if (fix.edits.empty()) return false;
    try {
        ailang::TypeChecker(ailang::load_program_auto(path, fix.text)).validate();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::string describe_edit(const ailang::IndentFix::Edit& e) {
    return "line " + std::to_string(e.line) + ": " + (e.delta > 0 ? "added " : "removed ") +
           std::to_string(e.delta > 0 ? e.delta : -e.delta) + " ')'";
}

} // namespace

// MinGW g++ links default-manifest.o by a path it does not quote, so linking fails when the compiler
// is installed under a path with a space (such as a user profile). The manifest is optional: in that
// case write a specs file that leaves it out, and return the option that selects it.
static std::string mingw_space_specs(const std::string& cxx, const std::string& specs_path) {
#ifdef _WIN32
    std::string found;
    if (FILE* p = _popen((cxx + " -print-file-name=default-manifest.o 2>NUL").c_str(), "r")) {
        char buf[1024];
        while (fgets(buf, sizeof buf, p)) found += buf;
        _pclose(p);
    }
    while (!found.empty() && (found.back() == '\n' || found.back() == '\r')) found.pop_back();
    if (found.find(' ') == std::string::npos) return "";
    std::ofstream(specs_path) << "*endfile:\ncrtend.o%s\n\n";
    return " -specs=\"" + specs_path + "\"";
#else
    (void)cxx; (void)specs_path;
    return "";
#endif
}

static int tersel_main(int argc, char** argv) {
    if (argc >= 2) {
        const std::string a1 = argv[1];
        if (a1 == "--version" || a1 == "-V" || a1 == "version") {
            std::cout << ailang::tersel_version_string() << "\n";
            return 0;
        }
        if (a1 == "guide") {
            std::cout << ailang::guide_text;
            return 0;
        }
        if (a1 == "--help" || a1 == "-h" || a1 == "help") {
            print_usage(std::cout);
            return 0;
        }
    }
    if (argc < 3) {
        print_usage(std::cerr);
        return 1;
    }
    std::string cmd = argv[1];
    std::string path = argv[2];
    std::string raw;  // file bytes, so that `fix` keeps the line endings
    std::string src;  // the same with \r\n read as \n
    bool checked = false;  // errors after this point are not about the source text
    try {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) throw std::runtime_error("Cannot open file: " + path);
        std::ostringstream ss;
        ss << ifs.rdbuf();
        raw = ss.str();
        for (size_t i = 0; i < raw.size(); ++i)
            if (raw[i] != '\r' || i + 1 >= raw.size() || raw[i + 1] != '\n') src += raw[i];

        if (cmd == "patch") {
            if (argc < 5) throw std::runtime_error("Usage: tersel patch <file> <fn_name> <patch_file_or_sexpr>");
            std::string fn_name = argv[3];
            std::string patch_arg = argv[4];
            std::string patch_src = patch_arg;
            if (std::filesystem::exists(patch_arg)) {
                std::ifstream pifs(patch_arg);
                std::ostringstream pss; pss << pifs.rdbuf();
                patch_src = pss.str();
            }
            ailang::JsonValue raw_prog = ailang::parse_module_raw(path, src);
            std::set<std::string> sibling_fns;  // so the patch resolves names exactly as the file does
            for (const auto& kv : raw_prog.get("functions").as_object()) sibling_fns.insert(kv.first);
            for (const auto& n : ailang::imported_fns(path, src)) sibling_fns.insert(n);
            ailang::JsonValue patch_mod = ailang::SExprParser("(mod __patch " + patch_src + ")").parse_module(sibling_fns);
            const auto& pfns = patch_mod.get("functions").as_object();
            if (!pfns.count(fn_name)) throw std::runtime_error("Patch does not define function: " + fn_name);
            ailang::JsonObject obj = raw_prog.as_object();
            ailang::JsonObject fns = obj["functions"].as_object();
            fns[fn_name] = pfns.at(fn_name);
            obj["functions"] = ailang::JsonValue(std::move(fns));
            ailang::JsonValue patched_raw(obj);
            // Validate after resolving uses and monomorphizing
            ailang::JsonObject check_obj = obj;
            std::set<std::string> visited;
            if (!path.empty()) visited.insert(std::filesystem::weakly_canonical(path).string());
            std::filesystem::path base_dir = std::filesystem::path(path).parent_path();
            if (base_dir.empty()) base_dir = std::filesystem::current_path();
            ailang::resolve_uses_rec(check_obj, base_dir, visited, patched_raw);
            ailang::monomorphize_program(check_obj);
            ailang::TypeChecker(ailang::JsonValue(std::move(check_obj))).validate();
            std::ofstream ofs(path);
            ofs << ailang::format_canonical_module(patched_raw);
            std::cout << "[PATCH] OK: updated '" << fn_name << "' in " << path << "\n";
            return 0;
        }

        ailang::JsonValue prog = ailang::load_program_auto(path, src);
        ailang::TypeChecker(prog).validate();
        checked = true;

        if (cmd == "fix") {
            std::cout << "[FIX] nothing to fix: " << path << "\n";
            return 0;
        }
        if (cmd == "fmt") {
            // Format the module as written (before `use` resolution and
            // monomorphization), so imported definitions are not inlined and
            // generic declarations keep their type parameters. The resolved
            // program above is still type-checked first.
            std::cout << ailang::format_canonical_module(ailang::parse_module_raw(path, src));
            return 0;
        }

        std::cout << "[CHECK] OK: " << path << "\n";
        if (cmd == "check") return 0;

        if (cmd == "build") {
            if (argc < 4) throw std::runtime_error("Missing output path for build");
            bool cxx_from_env = false;
            const std::string cxx = resolve_cxx(cxx_from_env);
            require_cxx(cxx, cxx_from_env);
            std::string out_bin = argv[3];
            std::string gen_cpp = out_bin + ".gen.cpp";
            {
                std::ofstream ofs(gen_cpp);
                ofs << ailang::CppCodegen(prog).generate();
            }
            const std::string specs_flag = cxx_from_env ? "" : mingw_space_specs(cxx, out_bin + ".specs");
            // v0.7: (link ...) entries from the module (+ imported modules) and CLI --link/-l/-L options
            std::filesystem::path base_dir = std::filesystem::path(path).parent_path();
            if (base_dir.empty()) base_dir = std::filesystem::current_path();
            std::vector<std::filesystem::path> c_srcs;
            std::vector<std::string> src_args, lib_args;
            if (prog.has("links") && prog.get("links").is_array()) {
                for (const auto& lk : prog.get("links").as_array())
                    if (lk.is_string()) add_link_arg(lk.as_string(), base_dir, c_srcs, src_args, lib_args);
            }
            for (int i = 4; i < argc; ++i) {
                std::string a = argv[i];
                if (a == "--link") {
                    if (i + 1 >= argc) throw std::runtime_error("--link requires an argument");
                    add_link_arg(argv[++i], std::filesystem::current_path(), c_srcs, src_args, lib_args);
                } else if (a.rfind("-l", 0) == 0 || a.rfind("-L", 0) == 0) {
                    add_link_arg(a, std::filesystem::current_path(), c_srcs, src_args, lib_args);
                } else {
                    throw std::runtime_error("Unknown build option: " + a);
                }
            }
            // C sources are compiled separately so C++-only flags (-std=c++17) never reach cc1
            for (size_t ci = 0; ci < c_srcs.size(); ++ci) {
                std::string obj = out_bin + ".link" + std::to_string(ci) + ".o";
                std::string c_cmd = cxx + " -x c -O2 -c \"" + c_srcs[ci].string() + "\" -o \"" + obj + "\"";
                if (run_shell(c_cmd) != 0)
                    throw std::runtime_error("C compile failed for link source: " + c_srcs[ci].string() +
                                             " (see compiler output above)");
                src_args.push_back("\"" + obj + "\"");
            }
            // macOS has no static libc (crt0.o), so AOT binaries link dynamically there.
#ifdef __APPLE__
            const std::string static_flag = " -pthread";
#else
            const std::string static_flag = " -static -pthread";
#endif
            std::string build_cmd = cxx + " -O2 -std=c++17" + static_flag + specs_flag + " \"" + gen_cpp + "\"";
            for (const auto& a : src_args) build_cmd += " " + a;
            build_cmd += " -o \"" + out_bin + "\"";
            for (const auto& a : lib_args) build_cmd += " " + a;
            const bool built = run_shell(build_cmd) == 0;
            if (!specs_flag.empty()) std::filesystem::remove(out_bin + ".specs");
            if (!built)
                throw std::runtime_error("AOT C++ compile failed (see compiler output above; generated source: " +
                                         gen_cpp + ")");
            std::cout << "[BUILD] OK: " << out_bin << "\n";
            return 0;
        }

        ailang::BytecodeVM vm(prog);
        if (!vm.run_tests()) return 1;
        if (cmd == "test") return 0;

        if (prog.has("entry")) {
            std::string entry = prog.get("entry").as_string();
            std::string res_repr = vm.call_fn_repr(entry, {});
            std::cout << "[RUN] " << entry << "() => " << res_repr << "\n";
        }
        if (std::getenv("AILANG_MEM_STATS") != nullptr) {
            vm.print_mem_stats();
        }
        return 0;
    } catch (const std::exception& e) {
        ailang::IndentFix fix;
        if (!checked && cmd != "patch" && find_paren_fix(path, raw, fix)) {
            if (cmd == "fix") {
                std::ofstream ofs(path, std::ios::binary);
                if (ofs << fix.text && ofs.flush()) {
                    for (const auto& ed : fix.edits) std::cout << "[FIX] " << describe_edit(ed) << "\n";
                    std::cout << "[CHECK] OK: " << path << "\n";
                    return 0;
                }
                std::cerr << "[ERROR] Cannot write file: " << path << "\n";
                return 1;
            }
            std::cerr << "[ERROR] " << e.what() << "\n"
                      << "[HINT] `tersel fix " << path << "` repairs this from the indentation (";
            for (size_t i = 0; i < fix.edits.size(); ++i) std::cerr << (i ? ", " : "") << describe_edit(fix.edits[i]);
            std::cerr << ")\n";
            return 1;
        }
        std::cerr << "[ERROR] " << e.what() << "\n";
        return 1;
    }
}

int main(int argc, char** argv) { return run_on_big_stack(tersel_main, argc, argv); }
