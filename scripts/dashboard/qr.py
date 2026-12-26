"""Mã QR nhỏ cho một URL: byte mode, mức sửa lỗi L, phiên bản 1-5 (tối đa 106 byte, một khối Reed-Solomon)."""
SIZES = ((19, 7), (34, 10), (55, 15), (80, 20), (108, 26))    # (byte dữ liệu, byte sửa lỗi) của từng phiên bản
MASKS = (lambda r, c: (r + c) % 2, lambda r, c: r % 2, lambda r, c: c % 3, lambda r, c: (r + c) % 3,
         lambda r, c: (r // 2 + c // 3) % 2, lambda r, c: r * c % 2 + r * c % 3,
         lambda r, c: (r * c % 2 + r * c % 3) % 2, lambda r, c: ((r + c) % 2 + r * c % 3) % 2)


def multiply(a, b):
    out = 0
    while b:
        out ^= a if b & 1 else 0
        a = a << 1 ^ (0x11d if a & 128 else 0)
        b >>= 1
    return out


def correction(data, count):
    """Byte sửa lỗi: phần dư của data chia cho (x-1)(x-2)(x-4)... trên GF(256)."""
    generator, root = [1], 1
    for _ in range(count):
        generator = [a ^ multiply(b, root) for a, b in zip(generator + [0], [0] + generator)]
        root = multiply(root, 2)
    rest = list(data) + [0] * count
    for i in range(len(data)):
        lead = rest[i]
        for j, g in enumerate(generator):
            rest[i + j] ^= multiply(g, lead)
    return bytes(rest[-count:])


def penalty(grid):
    size, score = len(grid), 0
    for line in [*grid, *zip(*grid)]:
        text = ''.join('1' if x else '0' for x in line)
        score += sum(len(run) - 2 for run in text.replace('01', '0 1').replace('10', '1 0').split() if len(run) >= 5)
        score += 40 * sum(text.startswith(('10111010000', '00001011101'), i) for i in range(size))
    score += 3 * sum(grid[r][c] == grid[r][c + 1] == grid[r + 1][c] == grid[r + 1][c + 1]
                     for r in range(size - 1) for c in range(size - 1))
    return score + 10 * int(abs(sum(map(sum, grid)) * 20 / size ** 2 - 10))


def matrix(text, mask=None):
    """Ma trận True (đen)/False, chưa có viền trắng. mask=None thì chọn mặt nạ ít điểm phạt nhất."""
    raw = text.encode()
    version = next((v for v, (room, _) in enumerate(SIZES, 1) if len(raw) + 2 <= room), None)
    if version is None:
        raise ValueError('URL quá dài cho mã QR')
    room, count = SIZES[version - 1]
    size, n = 17 + 4 * version, len(raw)
    data = (4 << 8 * n + 12 | n << 8 * n + 4 | int.from_bytes(raw, 'big') << 4).to_bytes(n + 2, 'big')
    data += (b'\xec\x11' * room)[:room - len(data)]
    bits = ''.join(f'{x:08b}' for x in data + correction(data, count))
    grid = [[None] * size for _ in range(size)]
    for i in range(size):
        grid[6][i] = grid[i][6] = i % 2 == 0
    for top, left in ((0, 0), (0, size - 7), (size - 7, 0)):
        for r in range(max(top - 1, 0), min(top + 8, size)):
            for c in range(max(left - 1, 0), min(left + 8, size)):
                grid[r][c] = max(abs(r - top - 3), abs(c - left - 3)) not in (2, 4)
    if version > 1:
        for r in range(size - 9, size - 4):
            for c in range(size - 9, size - 4):
                grid[r][c] = max(abs(r - size + 7), abs(c - size + 7)) != 1
    # Hai bản của 15 bit định dạng, từ bit thấp; ô (size-8, 8) luôn đen.
    spots = [[(r, 8) for r in (0, 1, 2, 3, 4, 5, 7, 8)] + [(8, c) for c in (7, 5, 4, 3, 2, 1, 0)],
             [(8, size - 1 - i) for i in range(8)] + [(size - 7 + i, 8) for i in range(7)]]
    for r, c in spots[0] + spots[1] + [(size - 8, 8)]:
        grid[r][c] = True
    free = [(r, c) for k, right in enumerate([*range(size - 1, 6, -2), 5, 3, 1])
            for r in (range(size) if k % 2 else range(size - 1, -1, -1)) for c in (right, right - 1) if grid[r][c] is None]

    def masked(number):
        out = [row[:] for row in grid]
        for i, (r, c) in enumerate(free):
            out[r][c] = (bits[i:i + 1] == '1') != (MASKS[number](r, c) == 0)
        form = rest = 8 | number
        for _ in range(10):
            rest = rest << 1 ^ (rest >> 9) * 0x537
        form = (form << 10 | rest) ^ 0x5412
        for spot in spots:
            for i, (r, c) in enumerate(spot):
                out[r][c] = form >> i & 1 == 1
        return out

    return masked(mask) if mask is not None else min(map(masked, range(8)), key=penalty)


def svg_path(grid):
    """Thuộc tính d của <path>: mỗi ô đen là một hình vuông cạnh 1."""
    return ''.join(f'M{c} {r}h1v1h-1z' for r, row in enumerate(grid) for c, dark in enumerate(row) if dark)
