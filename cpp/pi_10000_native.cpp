#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

std::string pad4(int64_t n) {
    if (n < 10) return "000" + std::to_string(n);
    if (n < 100) return "00" + std::to_string(n);
    if (n < 1000) return "0" + std::to_string(n);
    return std::to_string(n);
}

std::string compute_pi(int64_t digits) {
    int64_t n = (digits / 4) * 14;
    std::vector<int64_t> r(static_cast<size_t>(n + 1), 2000);
    int64_t e = 0;
    int64_t c = n;
    std::string out;
    out.reserve(static_cast<size_t>(digits));
    while (c > 0) {
        int64_t d = 0;
        int64_t i = c;
        while (i > 0) {
            d += r[static_cast<size_t>(i)] * 10000;
            int64_t b = 2 * i - 1;
            r[static_cast<size_t>(i)] = d % b;
            d /= b;
            if (i > 1) {
                d *= (i - 1);
            }
            --i;
        }
        out += pad4(e + d / 10000);
        e = d % 10000;
        c -= 14;
    }
    return out;
}

int main() {
    std::string pi_str = compute_pi(10000);
    std::cout << "Pi (len=" << pi_str.size() << "): "
              << pi_str.substr(0, 20) << "..." << pi_str.substr(pi_str.size() - 20) << "\n";
    return 0;
}
