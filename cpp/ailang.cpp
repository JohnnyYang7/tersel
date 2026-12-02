// Tersel (formerly AILang) v0.4-v0.7: CLI Entrypoint (check, test, run, build, fmt)
// Compatible with both g++ (MinGW-w64 / Linux) and MSVC (Visual Studio).

#include "ast.hpp"
#include "parser.hpp"
#include "typecheck.hpp"
#include "vm.hpp"
#include "codegen.hpp"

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

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage:\n  tersel <check|test|run|fmt> <file>\n"
                  << "  tersel build <file> <output_exe> [--link <file_or_lib>] [-l<lib>] [-L<dir>]\n"
                  << "  tersel patch <file> <fn_name> <patch_file_or_sexpr>\n";
        return 1;
    }
    std::string cmd = argv[1];
    std::string path = argv[2];
    try {
        std::ifstream ifs(path);
        if (!ifs) throw std::runtime_error("Cannot open file: " + path);
        std::ostringstream ss;
        ss << ifs.rdbuf();
        std::string src = ss.str();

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
            ailang::JsonValue patch_mod = ailang::SExprParser("(mod __patch " + patch_src + ")").parse_module();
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

        if (cmd == "fmt") {
            std::cout << ailang::format_canonical_module(prog);
            return 0;
        }

        std::cout << "[CHECK] OK: " << path << "\n";
        if (cmd == "check") return 0;

        if (cmd == "build") {
            if (argc < 4) throw std::runtime_error("Missing output path for build");
            std::string out_bin = argv[3];
            std::string gen_cpp = out_bin + ".gen.cpp";
            {
                std::ofstream ofs(gen_cpp);
                ofs << ailang::CppCodegen(prog).generate();
            }
            std::string specs_flag;
            if (std::filesystem::exists("cpp/winlibs.specs")) {
                specs_flag = " -specs=cpp/winlibs.specs";
            }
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
                std::string c_cmd = "g++ -x c -O2 -c \"" + c_srcs[ci].string() + "\" -o \"" + obj + "\"";
                if (std::system(c_cmd.c_str()) != 0)
                    throw std::runtime_error("C compile failed for link source: " + c_srcs[ci].string());
                src_args.push_back("\"" + obj + "\"");
            }
            std::string build_cmd = "g++ -O2 -std=c++17 -static" + specs_flag + " \"" + gen_cpp + "\"";
            for (const auto& a : src_args) build_cmd += " " + a;
            build_cmd += " -o \"" + out_bin + "\"";
            for (const auto& a : lib_args) build_cmd += " " + a;
            int rc = std::system(build_cmd.c_str());
            if (rc != 0) throw std::runtime_error("AOT g++ build failed");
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
        std::cerr << "[ERROR] " << e.what() << "\n";
        return 1;
    }
}
