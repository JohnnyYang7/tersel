def is_prime(n: int) -> bool:
    if n < 2:
        return False
    if n == 2:
        return True
    d = 2
    while d * d <= n:
        if n % d == 0:
            return False
        d += 1
    return True


def main() -> int:
    primes = [n for n in range(2, 1001) if is_prime(n)]
    print(f"Primes <= 1000 (count={len(primes)}):")
    print(", ".join(str(p) for p in primes))
    return len(primes)


if __name__ == "__main__":
    main()
