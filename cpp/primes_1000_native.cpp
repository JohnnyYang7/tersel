// Pure native C++17 implementation of extracting primes <= 1000 (Sieve of Eratosthenes)
#include <iostream>
#include <string>
#include <vector>

int main() {
    constexpr int N = 1000;
    std::vector<bool> is_prime(N + 1, true);
    is_prime[0] = is_prime[1] = false;
    for (int p = 2; p * p <= N; ++p) {
        if (is_prime[p]) {
            for (int m = p * p; m <= N; m += p) {
                is_prime[m] = false;
            }
        }
    }

    int count = 0;
    std::string out;
    out.reserve(1024);
    for (int i = 2; i <= N; ++i) {
        if (is_prime[i]) {
            if (count > 0) out += ", ";
            out += std::to_string(i);
            ++count;
        }
    }

    std::cout << "Primes <= 1000 (count=" << count << "):\n";
    std::cout << out << "\n";
    return 0;
}
