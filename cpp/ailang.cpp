// Tersel (formerly AILang) v0.4: CLI Entrypoint (check, test, run, build, fmt)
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

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "Usage:\n  tersel <check|test|run|fmt> <file>\n  tersel build <file> <output_exe>\n";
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
            std::string build_cmd = "g++ -O2 -std=c++17 -static" + specs_flag + " \"" + gen_cpp + "\" -o \"" + out_bin + "\"";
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
            ailang::Val res = vm.call_fn(entry, {});
            std::cout << "[RUN] " << entry << "() => " << ailang::val_repr(res) << "\n";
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
