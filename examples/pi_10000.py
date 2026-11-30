def pad4(n: int) -> str:
    if n < 10:
        return "000" + str(n)
    if n < 100:
        return "00" + str(n)
    if n < 1000:
        return "0" + str(n)
    return str(n)


def compute_pi(digits: int) -> str:
    n: int = (digits // 4) * 14
    r: list[int] = [2000] * (n + 1)
    e: int = 0
    c: int = n
    chunks: list[str] = []
    while c > 0:
        d: int = 0
        i: int = c
        while i > 0:
            d += r[i] * 10000
            b: int = 2 * i - 1
            r[i] = d % b
            d //= b
            if i > 1:
                d *= (i - 1)
            i -= 1
        chunks.append(pad4(e + d // 10000))
        e = d % 10000
        c -= 14
    return "".join(chunks)


def main() -> None:
    pi_str = compute_pi(10000)
    print(f"Pi (len={len(pi_str)}): {pi_str[:20]}...{pi_str[-20:]}")


if __name__ == "__main__":
    main()
